@echo off
rem Installs the game on Windows using the bundled game data. Run it again to update.
setlocal
set "PYDIR=%~dp0build\python"
set "PYZIP=%~dp0build\python.zip"
set "PYURL=https://www.python.org/ftp/python/3.14.11/python-3.14.11-embeddable-amd64.zip"
set "PYSHA=516a66eb4ac3e0ae7d3ec16ae637f7857b4e7e50bfd7655a66a3c483cfbc8c47"
if exist "%PYDIR%\ready" goto run
where curl.exe >nul 2>nul || goto old
where tar.exe >nul 2>nul || goto old
if not exist "%~dp0build" mkdir "%~dp0build"
echo Downloading a small copy of Python (12 MB). It stays inside this folder.
curl.exe -fL --retry 3 -o "%PYZIP%" "%PYURL%" || goto net
certutil -hashfile "%PYZIP%" SHA256 | findstr /i /c:"%PYSHA%" >nul || goto bad
if exist "%PYDIR%" rmdir /s /q "%PYDIR%"
mkdir "%PYDIR%"
tar.exe -xf "%PYZIP%" -C "%PYDIR%" || goto bad
del "%PYZIP%"
echo ok> "%PYDIR%\ready"
:run
"%PYDIR%\python.exe" "%~dp0tools\install_windows.py"
if errorlevel 1 goto failed
exit /b 0
:old
echo This needs Windows 10 (version 1803) or newer.
goto failed
:net
echo The download failed. Check the internet connection and run this again.
goto failed
:bad
echo The downloaded file isn't the expected one. Run this again.
if exist "%PYZIP%" del "%PYZIP%"
:failed
echo.
if not defined KKH_NO_OPEN pause
exit /b 1
