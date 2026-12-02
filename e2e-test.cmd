@echo off
setlocal

set "VENV_PY=.venv\Scripts\python.exe"
set "REQUIREMENTS=requirements-dev.txt"
set "REQUIREMENTS_STAMP=.venv\.requirements-dev.stamp"

if not exist "%VENV_PY%" set "NEED_E2E_SETUP=1"
if not defined NEED_E2E_SETUP (
  "%VENV_PY%" --version >nul 2>nul
  if errorlevel 1 set "NEED_E2E_SETUP=1"
)
if not defined NEED_E2E_SETUP if not exist "%REQUIREMENTS_STAMP%" set "NEED_E2E_SETUP=1"
if not defined NEED_E2E_SETUP (
  fc /b "%REQUIREMENTS%" "%REQUIREMENTS_STAMP%" >nul 2>nul
  if errorlevel 1 set "NEED_E2E_SETUP=1"
)
if not defined NEED_E2E_SETUP (
  "%VENV_PY%" -m pytest --version >nul 2>nul
  if errorlevel 1 set "NEED_E2E_SETUP=1"
)

if defined NEED_E2E_SETUP (
  call .\e2e-env-setup.cmd
  if errorlevel 1 exit /b 1
)

if /i not "%~1"=="--exe" if not exist "build\adf2dms.exe" (
  powershell -NoProfile -ExecutionPolicy Bypass -File build.ps1 -BuildType dev -Compiler clang -Toolchain msvc
  if errorlevel 1 exit /b 1
)

"%VENV_PY%" -m pytest -q tests_e2e %*
exit /b %errorlevel%
