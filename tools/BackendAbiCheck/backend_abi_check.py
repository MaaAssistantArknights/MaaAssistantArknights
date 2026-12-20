#!/usr/bin/env python3
"""Validate a MAA generic inference backend against the v1 protocol.

This checker is intentionally read-only with respect to the extension: it
loads the manifest and library, calls the identity, init, device and optional
probe exports, and shuts the backend down. It does not create or run inference
sessions.
"""

from __future__ import annotations

import argparse
import ctypes
import json
import os
import platform
import re
import shutil
import sys
import tempfile
from pathlib import Path

ABI_VERSION = 1
DEVICE_ID_CAP = 64
DEVICE_NAME_CAP = 128
MAX_DEVICES = 16
CAPABILITY_NAMES = {
    "onnx": 1 << 0,
    "ocr_det": 1 << 1,
    "ocr_rec": 1 << 2,
    "dynamic_batch": 1 << 3,
    "device_info": 1 << 4,
    "exclusive_lock": 1 << 5,
    "model_introspection": 1 << 6,
}
REQUIRED_EXPORTS = (
    "maa_backend_abi_version",
    "maa_backend_id",
    "maa_backend_capabilities",
    "maa_backend_init",
    "maa_backend_shutdown",
    "maa_backend_devices",
    "maa_backend_probe",
    "maa_backend_device_info",
    "maa_backend_device_unavailable",
    "maa_backend_mark_device_unavailable",
    "maa_backend_lock_acquire",
    "maa_backend_lock_release",
    "maa_backend_session_create",
    "maa_backend_session_infer",
    "maa_backend_session_release",
    "maa_backend_output_free",
)
INTROSPECTION_EXPORTS = (
    "maa_backend_session_input_shape",
    "maa_backend_session_metadata",
)

STATUS_OK = 0
BACKEND_ID_RE = re.compile(r"^[A-Za-z0-9_-]{1,64}$")


class DeviceInfo(ctypes.Structure):
    _fields_ = [
        ("name", ctypes.c_char * DEVICE_NAME_CAP),
        ("driver_version", ctypes.c_uint32),
        ("available", ctypes.c_int32),
        ("reserved", ctypes.c_int32),
    ]


class DeviceList(ctypes.Structure):
    _fields_ = [
        ("device_ids", (ctypes.c_char * DEVICE_ID_CAP) * MAX_DEVICES),
        ("count", ctypes.c_size_t),
    ]


def fail(message: str) -> None:
    raise CheckError(message)


class CheckError(RuntimeError):
    pass


def decode_error(buf: ctypes.Array[ctypes.c_char]) -> str:
    return bytes(buf).split(b"\0", 1)[0].decode("utf-8", errors="replace")


def safe_filename(value: str) -> bool:
    return (
        bool(value)
        and "\x00" not in value
        and value not in {".", ".."}
        and not any(ch in value for ch in "/\\:")
    )


def host_arch() -> str:
    machine = platform.machine().lower()
    if machine in {"amd64", "x86_64", "x64"}:
        return "x64"
    if machine in {"arm64", "aarch64"}:
        return "arm64"
    return machine


def load_manifest(extension_dir: Path) -> dict:
    manifest_path = extension_dir / "manifest.json"
    if not manifest_path.is_file():
        fail(f"manifest not found: {manifest_path}")
    try:
        data = json.loads(manifest_path.read_text(encoding="utf-8"))
    except (OSError, ValueError) as exc:
        fail(f"manifest is not readable JSON: {exc}")
    if not isinstance(data, dict):
        fail("manifest root must be an object")
    return data


def validate_manifest(
    manifest: dict, extension_dir: Path
) -> tuple[Path, list[Path], int]:
    backend_id = manifest.get("backend_id")
    if not isinstance(backend_id, str) or not BACKEND_ID_RE.fullmatch(backend_id):
        fail("backend_id must match [A-Za-z0-9_-]{1,64}")

    library = manifest.get("library")
    if not isinstance(library, str) or not safe_filename(library):
        fail("library must be a bare filename without path separators")
    if platform.system() == "Windows" and not library.lower().endswith(".dll"):
        fail("library must end with .dll on Windows")
    if platform.system() != "Windows" and not library.endswith(".so"):
        fail("library must end with .so on this platform")
    library_path = (extension_dir / library).resolve()
    if library_path.parent != extension_dir.resolve():
        fail("library resolves outside the extension directory")
    if not library_path.is_file():
        fail(f"library not found: {library_path}")

    if "schema_version" in manifest:
        schema_ver = manifest["schema_version"]
        if (
            not isinstance(schema_ver, int)
            or isinstance(schema_ver, bool)
            or schema_ver != 1
        ):
            fail("schema_version must be 1 when present")

    abi = manifest.get("backend_abi_version")
    if type(abi) is not int or abi != ABI_VERSION:
        fail(f"backend_abi_version must be {ABI_VERSION}")

    if "arch" in manifest:
        arch = manifest["arch"]
        if not isinstance(arch, str) or arch not in {"x64", "arm64"}:
            fail("arch must be x64 or arm64 when present")
        if arch != host_arch():
            fail(f"manifest arch {arch} does not match host {host_arch()}")

    capabilities = manifest.get("capabilities")
    if not isinstance(capabilities, list):
        fail("capabilities must be an array")
    bits = 0
    seen: set[str] = set()
    for item in capabilities:
        if not isinstance(item, str) or item not in CAPABILITY_NAMES:
            fail(f"unknown capability: {item!r}")
        if item in seen:
            fail(f"duplicate capability: {item}")
        seen.add(item)
        bits |= CAPABILITY_NAMES[item]
    if not bits:
        fail("capabilities must contain at least one known capability")

    preloads: list[Path] = []
    raw_preloads = manifest.get("preload", [])
    if not isinstance(raw_preloads, list):
        fail("preload must be an array when present")
    for item in raw_preloads:
        if not isinstance(item, str) or not safe_filename(item):
            fail(f"preload entry is not a bare filename: {item!r}")
        preload_path = (extension_dir / item).resolve()
        if preload_path.parent != extension_dir.resolve():
            fail(f"preload resolves outside the extension directory: {item}")
        preloads.append(preload_path)

    runtime_version = manifest.get("runtime_version")
    if "runtime_version" in manifest and not isinstance(runtime_version, str):
        fail("runtime_version must be a string when present")

    if "abi_version" in manifest:
        fail("legacy abi_version is not supported")

    return library_path, preloads, bits


def load_library(path: Path):
    if platform.system() == "Windows":
        return ctypes.WinDLL(str(path))
    return ctypes.CDLL(str(path))


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Validate a MAA generic inference backend"
    )
    parser.add_argument("--extension-dir", required=True, type=Path)
    parser.add_argument(
        "--device",
        default=None,
        help="device id to probe; defaults to the first device",
    )
    parser.add_argument(
        "--model",
        default=None,
        type=Path,
        help="ONNX model used for probe; defaults to resource/onnx/deploy_direction_cls.onnx",
    )
    parser.add_argument(
        "--no-probe", action="store_true", help="skip the optional probe call"
    )
    args = parser.parse_args()

    extension_dir = args.extension_dir.resolve()
    if not extension_dir.is_dir():
        print(f"FAIL: extension directory not found: {extension_dir}", file=sys.stderr)
        return 2

    try:
        manifest = load_manifest(extension_dir)
        library_path, preloads, manifest_caps = validate_manifest(
            manifest, extension_dir
        )
    except CheckError as exc:
        print(f"FAIL: {exc}", file=sys.stderr)
        return 1

    if platform.system() == "Windows":
        dll_directory = os.add_dll_directory(
            str(extension_dir)
        )  # Keep the handle alive while probing.
    preload_handles = []
    for preload in preloads:
        if not preload.is_file():
            print(f"WARN: preload not found: {preload}")
            continue
        try:
            preload_handles.append(load_library(preload))
        except OSError as exc:
            print(f"WARN: preload failed: {preload}: {exc}")

    try:
        dll = load_library(library_path)
    except OSError as exc:
        print(f"FAIL: cannot load {library_path}: {exc}", file=sys.stderr)
        return 1

    missing = [name for name in REQUIRED_EXPORTS if not hasattr(dll, name)]
    if missing:
        print(f"FAIL: missing required exports: {', '.join(missing)}", file=sys.stderr)
        return 1

    dll.maa_backend_abi_version.argtypes = []
    dll.maa_backend_abi_version.restype = ctypes.c_uint32
    dll.maa_backend_id.argtypes = []
    dll.maa_backend_id.restype = ctypes.c_char_p
    dll.maa_backend_capabilities.argtypes = []
    dll.maa_backend_capabilities.restype = ctypes.c_uint64
    dll.maa_backend_init.argtypes = [
        ctypes.c_char_p,
        ctypes.c_char_p,
        ctypes.c_char_p,
        ctypes.c_size_t,
    ]
    dll.maa_backend_init.restype = ctypes.c_int32
    dll.maa_backend_shutdown.argtypes = []
    dll.maa_backend_shutdown.restype = None
    dll.maa_backend_devices.argtypes = [
        ctypes.POINTER(DeviceList),
        ctypes.c_char_p,
        ctypes.c_size_t,
    ]
    dll.maa_backend_devices.restype = ctypes.c_int32
    dll.maa_backend_probe.argtypes = [
        ctypes.c_char_p,
        ctypes.c_char_p,
        ctypes.c_char_p,
        ctypes.c_size_t,
    ]
    dll.maa_backend_probe.restype = ctypes.c_int32
    dll.maa_backend_device_info.argtypes = [
        ctypes.c_char_p,
        ctypes.POINTER(DeviceInfo),
        ctypes.c_char_p,
        ctypes.c_size_t,
    ]
    dll.maa_backend_device_info.restype = ctypes.c_int32

    abi = dll.maa_backend_abi_version()
    if abi != ABI_VERSION:
        print(f"FAIL: runtime ABI {abi} != {ABI_VERSION}", file=sys.stderr)
        return 1

    runtime_id = dll.maa_backend_id()
    runtime_id_text = runtime_id.decode("utf-8", errors="replace") if runtime_id else ""
    if runtime_id_text != manifest["backend_id"]:
        print(
            f"FAIL: runtime id {runtime_id_text!r} != manifest {manifest['backend_id']!r}",
            file=sys.stderr,
        )
        return 1

    runtime_caps = dll.maa_backend_capabilities()
    if runtime_caps != manifest_caps:
        print(
            f"FAIL: runtime capabilities 0x{runtime_caps:x} != manifest 0x{manifest_caps:x}",
            file=sys.stderr,
        )
        return 1

    if runtime_caps & CAPABILITY_NAMES["model_introspection"]:
        missing_introspection = [
            name for name in INTROSPECTION_EXPORTS if not hasattr(dll, name)
        ]
        if missing_introspection:
            print(
                f"FAIL: model_introspection enabled without exports: {', '.join(missing_introspection)}",
                file=sys.stderr,
            )
            return 1

    cache_dir = Path(tempfile.mkdtemp(prefix="maa-backend-check-"))
    initialized = False
    try:
        config_path = extension_dir / "plugins.xml"
        config = str(config_path).encode("utf-8") if config_path.is_file() else None
        err = ctypes.create_string_buffer(1024)
        status = dll.maa_backend_init(
            str(cache_dir).encode("utf-8"), config, err, len(err)
        )
        if status != STATUS_OK:
            print(f"FAIL: init status {status}: {decode_error(err)}", file=sys.stderr)
            return 1
        initialized = True

        devices = DeviceList()
        err = ctypes.create_string_buffer(1024)
        status = dll.maa_backend_devices(ctypes.byref(devices), err, len(err))
        if status != STATUS_OK:
            print(
                f"FAIL: devices status {status}: {decode_error(err)}", file=sys.stderr
            )
            return 1
        if devices.count == 0 or devices.count > MAX_DEVICES:
            print(f"FAIL: invalid device count {devices.count}", file=sys.stderr)
            return 1

        device_ids = []
        for index in range(devices.count):
            raw = bytes(devices.device_ids[index])
            device_id = raw.split(b"\0", 1)[0].decode("utf-8", errors="replace")
            if not device_id:
                print(f"FAIL: empty device id at index {index}", file=sys.stderr)
                return 1
            device_ids.append(device_id)

        selected = args.device or device_ids[0]
        if selected not in device_ids:
            print(
                f"FAIL: requested device {selected!r} not in {device_ids}",
                file=sys.stderr,
            )
            return 1

        if runtime_caps & CAPABILITY_NAMES["device_info"]:
            info = DeviceInfo()
            err = ctypes.create_string_buffer(1024)
            status = dll.maa_backend_device_info(
                selected.encode("utf-8"), ctypes.byref(info), err, len(err)
            )
            if status != STATUS_OK:
                print(
                    f"FAIL: device_info status {status}: {decode_error(err)}",
                    file=sys.stderr,
                )
                return 1

        model_path = args.model
        if model_path is None:
            model_path = (
                Path(__file__).resolve().parents[2]
                / "resource"
                / "onnx"
                / "deploy_direction_cls.onnx"
            )
        if args.no_probe:
            print("SKIP: probe disabled")
        elif not model_path.is_file():
            if args.model is not None:
                print(f"FAIL: probe model not found: {model_path}", file=sys.stderr)
                return 1
            print(f"SKIP: probe model not found: {model_path}")
        else:
            err = ctypes.create_string_buffer(1024)
            status = dll.maa_backend_probe(
                selected.encode("utf-8"),
                str(model_path.resolve()).encode("utf-8"),
                err,
                len(err),
            )
            if status != STATUS_OK:
                print(
                    f"FAIL: probe status {status}: {decode_error(err)}", file=sys.stderr
                )
                return 1

        print(
            f"BACKEND_ABI_OK id={runtime_id_text} abi={abi} capabilities=0x{runtime_caps:x} "
            f"devices={','.join(device_ids)} selected={selected}"
        )
        return 0
    finally:
        if initialized:
            dll.maa_backend_shutdown()
        shutil.rmtree(cache_dir, ignore_errors=True)


if __name__ == "__main__":
    raise SystemExit(main())
