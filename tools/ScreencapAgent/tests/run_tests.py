#!/usr/bin/env python3
"""在本机 JVM 与已构建的 Debug MaaCore 上运行回归测试。"""

import argparse
import json
import os
from pathlib import Path
import re
import shlex
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir", type=Path, default=Path("build"))
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[3]
    build = (root / args.build_dir).resolve()
    agent = root / "tools/ScreencapAgent"
    output = agent / "build/tests"
    output.mkdir(parents=True, exist_ok=True)

    entries = json.loads((build / "compile_commands.json").read_text())
    entry = next(
        item
        for item in entries
        if item["file"].endswith("/ScreencapAgent.cpp") and "Debug" in item["command"]
    )
    command = shlex.split(entry["command"])
    flags = []
    index = 1
    while index < len(command):
        if command[index] in ("-o", "-MF", "-MT"):
            index += 2
            continue
        if command[index] not in ("-c", "-MD", entry["file"]):
            flags.append(command[index])
        index += 1

    # 复用真实目标的编译选项与链接依赖，不复制 MaaCore 的实现。
    binary = build / "bin/Debug"
    cache = (build / "CMakeCache.txt").read_text()
    triplet = re.search(r"^MAADEPS_TRIPLET:STRING=(.+)$", cache, re.MULTILINE).group(1)
    libraries = root / "src/MaaUtils/MaaDeps/vcpkg/installed" / triplet / "lib"
    host_test = output / "host_test"
    subprocess.run(
        [
            command[0],
            *flags,
            str(agent / "tests/host_test.cpp"),
            "-o",
            str(host_test),
            f"-L{binary}",
            f"-L{libraries}",
            "-lMaaCore",
            "-lopencv_world4",
            f"-Wl,-rpath,{binary}",
            f"-Wl,-rpath,{libraries}",
        ],
        cwd=entry["directory"],
        check=True,
        timeout=120,
    )
    sdk = Path(
        os.environ.get("ANDROID_HOME")
        or os.environ.get("ANDROID_SDK_ROOT")
        or Path.home() / "Library/Android/sdk"
    )
    jars = list(sdk.glob("platforms/android-*/android.jar"))
    jar = max(
        jars, key=lambda path: tuple(map(int, re.findall(r"\d+", path.parent.name)))
    )
    classpath = os.pathsep.join(map(str, (agent / "build/classes", jar)))
    subprocess.run(
        [
            "javac",
            "--release",
            "11",
            "-cp",
            classpath,
            "-d",
            str(output),
            str(agent / "tests/AgentAuthTest.java"),
        ],
        check=True,
        timeout=30,
    )
    test_classpath = str(output) + os.pathsep + classpath
    subprocess.run(
        ["java", "-cp", test_classpath, "AgentAuthTest"],
        check=True,
        timeout=30,
    )
    subprocess.run(
        [str(host_test), test_classpath, str(root / "resource")],
        cwd=output,
        check=True,
        timeout=60,
    )


if __name__ == "__main__":
    main()
