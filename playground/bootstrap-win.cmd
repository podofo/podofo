@echo off

for /f "tokens=3" %%a in ('reg query "HKLM\SYSTEM\CurrentControlSet\Control\Session Manager\Environment" /v PROCESSOR_ARCHITECTURE') do set "OS_ARCH=%%a"
if /i "%OS_ARCH%"=="ARM64" (
	set "CMAKE_ARCH=ARM64"
) else if /i "%OS_ARCH%"=="AMD64" (
	set "CMAKE_ARCH=x64"
) else (
	echo Unsupported architecture: %OS_ARCH%
	pause
	exit /b 1
)

cmake -B build-win-Debug -A %CMAKE_ARCH% -DCMAKE_BUILD_TYPE=Debug
cmake -B build-win-Release -A %CMAKE_ARCH% -DCMAKE_BUILD_TYPE=Release

pause
