@echo off
rem ============================================================================
rem  start_workbuddy_bridge.bat - launch local WorkBuddy OpenAI-compatible bridge
rem  NOTE: intentionally ASCII-only for cmd.exe compatibility.
rem ============================================================================
setlocal EnableExtensions
cd /d "%~dp0\.."

where node >nul 2>&1
if errorlevel 1 (
    echo [workbuddy-bridge] ERROR: Node.js not found in PATH. Install Node.js 22+ or 24+.
    exit /b 1
)

echo [workbuddy-bridge] Starting local WorkBuddy bridge on 127.0.0.1 ...
node tools\workbuddy_bridge.mjs %*
endlocal & exit /b %ERRORLEVEL%
