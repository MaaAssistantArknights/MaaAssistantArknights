@echo off
chcp 65001
setlocal enabledelayedexpansion

echo ============================================
echo   环境检查脚本
echo ============================================
echo.

REM ============================================
REM 第一步：检查 Python 3.8 及以上版本
REM ============================================
echo [1/2] 正在检查 Python 版本...

REM 优先尝试 python 命令，失败则尝试 py -3
set "PY_CMD="
python --version >nul 2>&1
if %errorlevel%==0 (
    set "PY_CMD=python"
) else (
    py -3 --version >nul 2>&1
    if !errorlevel!==0 (
        set "PY_CMD=py -3"
    )
)

if "%PY_CMD%"=="" (
    echo.
    echo [未通过] 未检测到 Python。
    echo 建议：请安装最新版 Python（3.8 及以上）。
    echo 下载地址：https://www.python.org/downloads/
    echo 安装时请勾选 "Add Python to PATH"。
    goto :fail
)

REM 获取 Python 版本号
for /f "tokens=2" %%v in ('%PY_CMD% --version 2^>^&1') do set "PY_VER=%%v"

REM 解析主版本和次版本
for /f "tokens=1,2 delims=." %%a in ("%PY_VER%") do (
    set "PY_MAJOR=%%a"
    set "PY_MINOR=%%b"
)

REM 判断是否 >= 3.8
if %PY_MAJOR% LSS 3 (
    goto :py_fail
)
if %PY_MAJOR% EQU 3 if %PY_MINOR% LSS 8 (
    goto :py_fail
)

echo [通过] Python 版本满足要求。
goto :check_opencv

:py_fail
echo.
echo [未通过] Python 版本过低，需要 3.8 及以上。
echo 建议：请安装最新版 Python。
echo 下载地址：https://www.python.org/downloads/
echo 安装时请勾选 "Add Python to PATH"。
goto :fail

REM ============================================
REM 第二步：检查 opencv-python 4.5.3 及以上版本
REM ============================================
:check_opencv
echo.
echo [2/2] 正在检查 opencv-python 版本...

REM 检查是否已安装 opencv-python
%PY_CMD% -c "import cv2" >nul 2>&1
if %errorlevel% NEQ 0 (
    echo.
    echo [未通过] 未检测到 opencv-python。
    echo 建议：请安装最新版 opencv-python。
    echo 安装命令：%PY_CMD% -m pip install --upgrade opencv-python
    goto :fail
)

REM 获取 cv2 版本号
for /f "delims=" %%v in ('%PY_CMD% -c "import cv2; print(cv2.__version__)" 2^>^&1') do set "CV_VER=%%v"

REM 解析版本号（格式如 4.5.3 或 4.5.3.56）
for /f "tokens=1,2,3 delims=." %%a in ("%CV_VER%") do (
    set "CV_MAJOR=%%a"
    set "CV_MINOR=%%b"
    set "CV_PATCH=%%c"
)

REM 判断是否 >= 4.5.3
set "CV_OK=0"
if %CV_MAJOR% GTR 4 set "CV_OK=1"
if %CV_MAJOR% EQU 4 (
    if %CV_MINOR% GTR 5 set "CV_OK=1"
    if %CV_MINOR% EQU 5 (
        if %CV_PATCH% GEQ 3 set "CV_OK=1"
    )
)

if "%CV_OK%"=="0" (
    echo.
    echo [未通过] opencv-python 版本过低，需要 4.5.3 及以上。
    echo 建议：请安装最新版 opencv-python。
    echo 安装命令：%PY_CMD% -m pip install --upgrade opencv-python
    goto :fail
)

echo [通过] opencv-python 版本满足要求。
echo.
echo ============================================
echo   所有检查通过，环境满足要求。
echo ============================================
endlocal
pause
exit /b 0

:fail
echo.
echo ============================================
echo   检查未通过，请按上述建议安装后重试。
echo ============================================
endlocal
pause
exit /b 1