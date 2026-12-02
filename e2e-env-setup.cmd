@echo off
setlocal

set "VENV_DIR=.venv"
set "VENV_PY=.venv\Scripts\python.exe"
set "REQUIREMENTS=requirements-dev.txt"
set "REQUIREMENTS_STAMP=.venv\.requirements-dev.stamp"

if not exist "%REQUIREMENTS%" (
  echo Missing %REQUIREMENTS%
  exit /b 1
)

if exist "%VENV_PY%" (
  "%VENV_PY%" --version >nul 2>nul
  if not errorlevel 1 goto :install_requirements
)

if exist "%VENV_DIR%" (
  echo Removing broken %VENV_DIR%...
  rmdir /s /q "%VENV_DIR%"
  if exist "%VENV_DIR%" goto :error
)

call :find_python
if not defined BASE_PY (
  echo Python not found. Set PYTHON to a python.exe path, install the py launcher, or add python to PATH.
  exit /b 1
)

echo Creating %VENV_DIR% with %BASE_PY%...
%BASE_PY% -m venv "%VENV_DIR%"
if errorlevel 1 goto :error

:install_requirements
echo Installing e2e requirements from %REQUIREMENTS%...
"%VENV_PY%" -m pip install -r "%REQUIREMENTS%"
if errorlevel 1 goto :error

copy /y "%REQUIREMENTS%" "%REQUIREMENTS_STAMP%" >nul
if errorlevel 1 goto :error

echo E2E environment ready: %VENV_DIR%
exit /b 0

:find_python
if defined PYTHON if exist "%PYTHON%" (
  "%PYTHON%" --version >nul 2>nul
  if not errorlevel 1 (
    set "BASE_PY="%PYTHON%""
    exit /b 0
  )
)

if defined PYTHON (
  %PYTHON% --version >nul 2>nul
  if not errorlevel 1 (
    set "BASE_PY=%PYTHON%"
    exit /b 0
  )
)

py -3 --version >nul 2>nul
if not errorlevel 1 (
  set "BASE_PY=py -3"
  exit /b 0
)

python --version >nul 2>nul
if not errorlevel 1 (
  set "BASE_PY=python"
  exit /b 0
)

exit /b 0

:error
echo E2E environment setup failed.
exit /b 1