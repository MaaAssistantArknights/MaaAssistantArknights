#!/usr/bin/env python3
"""仅连接并截图的设备烟测，不运行任务或发送点击。"""

import argparse
import ctypes
import json
import os
from pathlib import Path
import re
import struct
import sys
import tempfile
import threading
import time


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--adb", required=True)
    parser.add_argument("--address", required=True)
    parser.add_argument("--mode", choices=("native", "adblite"), required=True)
    parser.add_argument("--count", type=int, default=100)
    parser.add_argument("--build-dir", type=Path, default=Path("build"))
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[3]
    build = (root / args.build_dir).resolve()
    cache = (build / "CMakeCache.txt").read_text()
    triplet = re.search(r"^MAADEPS_TRIPLET:STRING=(.+)$", cache, re.MULTILINE).group(1)
    libraries = root / "src/MaaUtils/MaaDeps/vcpkg/installed" / triplet / "lib"
    loader_path = os.pathsep.join(map(str, (build / "bin/Debug", libraries)))
    if os.environ.get("DYLD_LIBRARY_PATH") != loader_path:
        # dyld 在进程启动时读取路径；为当前 Debug 产物及其 MaaDeps 依赖重启测试进程。
        os.execve(
            sys.executable,
            [sys.executable, str(Path(__file__).resolve()), *sys.argv[1:]],
            dict(os.environ, DYLD_LIBRARY_PATH=loader_path),
        )
    output = Path(tempfile.mkdtemp(prefix=f"screencap-{args.mode}-", dir=build))
    core = ctypes.CDLL(str(build / "bin/Debug/libMaaCore.dylib"))
    callback_type = ctypes.CFUNCTYPE(
        None, ctypes.c_int32, ctypes.c_char_p, ctypes.c_void_p
    )
    signatures = {
        "AsstSetUserDir": ([ctypes.c_char_p], ctypes.c_uint8),
        "AsstLoadResource": ([ctypes.c_char_p], ctypes.c_uint8),
        "AsstCreateEx": ([callback_type, ctypes.c_void_p], ctypes.c_void_p),
        "AsstDestroy": ([ctypes.c_void_p], None),
        "AsstSetInstanceOption": (
            [ctypes.c_void_p, ctypes.c_int32, ctypes.c_char_p],
            ctypes.c_uint8,
        ),
        "AsstAsyncConnect": (
            [
                ctypes.c_void_p,
                ctypes.c_char_p,
                ctypes.c_char_p,
                ctypes.c_char_p,
                ctypes.c_uint8,
            ],
            ctypes.c_int32,
        ),
        "AsstAsyncScreencap": ([ctypes.c_void_p, ctypes.c_uint8], ctypes.c_int32),
        "AsstConnected": ([ctypes.c_void_p], ctypes.c_uint8),
        "AsstGetImage": (
            [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_uint64],
            ctypes.c_uint64,
        ),
    }
    for name, (arguments, result) in signatures.items():
        function = getattr(core, name)
        function.argtypes = arguments
        function.restype = result
    condition = threading.Condition()
    events = []

    @callback_type
    def callback(message, details, _):
        with condition:
            events.append((message, json.loads(details)))
            condition.notify_all()

    def checked_call(function, *arguments):
        call_id = function(*arguments)
        if call_id <= 0:
            raise AssertionError("async call was not queued")
        with condition:

            def completed():
                return next(
                    (
                        details
                        for message, details in events
                        if message == 4 and details.get("async_call_id") == call_id
                    ),
                    None,
                )

            if not condition.wait_for(completed, timeout=90):
                raise AssertionError(f"async call {call_id} did not complete")
            result = completed()
            if not result.get("details", {}).get("ret"):
                raise AssertionError(f"async call failed: {result}")

    assert core.AsstSetUserDir(str(output).encode())
    assert core.AsstLoadResource(str(root).encode())
    handle = core.AsstCreateEx(callback, None)
    assert handle, "instance creation failed"
    try:
        assert core.AsstSetInstanceOption(handle, 2, b"adb")
        assert core.AsstSetInstanceOption(
            handle, 4, b"1" if args.mode == "adblite" else b"0"
        )
        assert core.AsstSetInstanceOption(handle, 7, b"1")
        checked_call(
            core.AsstAsyncConnect,
            handle,
            args.adb.encode(),
            args.address.encode(),
            b"General",
            0,
        )
        assert core.AsstConnected(handle)
        buffer = ctypes.create_string_buffer(32 * 1024 * 1024)
        started = time.monotonic()
        sizes = set()
        for _ in range(args.count):
            checked_call(core.AsstAsyncScreencap, handle, 0)
            length = core.AsstGetImage(handle, buffer, len(buffer))
            assert 24 <= length <= len(buffer), f"invalid PNG size: {length}"
            assert buffer.raw[:8] == b"\x89PNG\r\n\x1a\n", "invalid PNG signature"
            sizes.add(struct.unpack(">II", buffer.raw[16:24]))
        elapsed = time.monotonic() - started
        fastest = [
            event[1]["details"]
            for event in events
            if event[0] == 2 and event[1].get("what") == "FastestWayToScreencap"
        ]
        assert fastest and fastest[-1].get("method") == "ScreencapAgent", fastest
        result = {
            "mode": args.mode,
            "captures": args.count,
            "elapsed_seconds": round(elapsed, 3),
            "png_sizes": sorted(sizes),
            "fastest": fastest[-1],
            "logs": str(output),
        }
        (output / "result.json").write_text(
            json.dumps(result, ensure_ascii=False, indent=2) + "\n"
        )
        print(json.dumps(result, ensure_ascii=False), flush=True)
    finally:
        core.AsstDestroy(handle)


if __name__ == "__main__":
    main()
