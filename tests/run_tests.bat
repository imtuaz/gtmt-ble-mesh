@echo off
REM Build va chay unit test thu vien nen + ma hoa (can MinGW gcc trong PATH).
REM Chay tu PowerShell:  & .\run_tests.bat
cd /d "%~dp0"
gcc -O2 -Wall -Wextra -Wpedantic -std=c11 -I..\firmware\common ^
    test_common.c ..\firmware\common\gtmt_codec.c ..\firmware\common\gtmt_crypto.c ^
    -o test_common.exe -lbcrypt || exit /b 1
.\test_common.exe
