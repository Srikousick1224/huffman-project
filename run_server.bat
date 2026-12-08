@echo off
REM Starts the web UI on http://localhost:8080 and opens it in the browser.
cd /d "%~dp0"
if not exist build\huffman_server.exe call build.bat || exit /b 1
start "" http://localhost:8080
build\huffman_server.exe --port 8080 %*
