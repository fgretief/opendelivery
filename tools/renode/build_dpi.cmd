@echo off
rem %1 build directory, %2 Renode IntegrationLibrary, %3 vcvars64.bat
setlocal
cd /d "%~1"
call "%~3" >nul
if errorlevel 1 exit /b 1
cl /nologo /LD /O2 /std:c++17 /EHsc /D_CRT_SECURE_NO_WARNINGS ^
  /I "%~2\src" ^
  /I "%~2\src\communication" ^
  /I "%~2\libs\socket-cpp\Socket" ^
  /Fe:"%~1\renode_dpi.dll" ^
  "%~2\src\renode_dpi.cpp" ^
  "%~2\src\communication\socket_channel.cpp" ^
  "%~2\libs\socket-cpp\Socket\Socket.cpp" ^
  "%~2\libs\socket-cpp\Socket\TCPClient.cpp" ^
  /link /DEF:"%~dp0renode_dpi.def" ws2_32.lib
exit /b %ERRORLEVEL%
