@echo off
rem Renode passes the receiver port, the sender port, and the address.
rem QUESTA_DIR, when set, is the directory that contains vsim.exe.
rem MTI_HOME is the Questa installation root when QUESTA_DIR is unset.
setlocal
cd /d "%~dp0build"
set "VSIM=vsim"
if defined QUESTA_DIR set "VSIM=%QUESTA_DIR%\vsim.exe"
if not defined QUESTA_DIR if defined MTI_HOME (
    if exist "%MTI_HOME%\vsim.exe" (
        set "VSIM=%MTI_HOME%\vsim.exe"
    ) else (
        set "VSIM=%MTI_HOME%\win64\vsim.exe"
    )
)
"%VSIM%" -c -work work sim -sv_lib renode_dpi -do "run -all" +RENODE_RECEIVER_PORT=%1 +RENODE_SENDER_PORT=%2 +RENODE_ADDRESS=%3
