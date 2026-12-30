@echo off
rem Installs the game on Windows using the bundled game data. Run it again to update.
setlocal
if /i "%~1"=="--no-open" set "KKH_NO_OPEN=1"
rem Catch an incomplete checkout before downloading anything.
if not exist "%~dp0game\game.kkh" goto missing
for %%I in ("%~dp0game\game.kkh") do if %%~zI LSS 1024 goto missing
set "PYDIR=%~dp0build\python"
set "PYZIP=%~dp0build\python.zip"
set "PYURL=https://www.python.org/ftp/python/3.14.11/python-3.14.11-embeddable-amd64.zip"
set "PYSHA=516a66eb4ac3e0ae7d3ec16ae637f7857b4e7e50bfd7655a66a3c483cfbc8c47"
if exist "%PYDIR%\ready" if exist "%PYDIR%\python.exe" goto run
rem Reuse an existing compatible Python instead of downloading a second copy.
where py.exe >nul 2>nul && py -3 -c "import sys; sys.exit(sys.version_info < (3, 11))" >nul 2>nul && goto launcher
where python.exe >nul 2>nul && python -c "import sys; sys.exit(sys.version_info < (3, 11))" >nul 2>nul && goto systempython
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
goto result
:launcher
py -3 "%~dp0tools\install_windows.py"
goto result
:systempython
python "%~dp0tools\install_windows.py"
:result
if errorlevel 1 goto failed
exit /b 0
:missing
echo The game data is missing or has not finished downloading: game\game.kkh
echo Wait for the checkout to finish, then run install.cmd again.
goto failed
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
