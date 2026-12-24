@echo off
REM Build va chay unit test: nen + ma hoa, kiem tra cheo hai cam bien (can MinGW gcc trong PATH).
REM Chay tu PowerShell:  & .\run_tests.bat
cd /d "%~dp0"
gcc -O2 -Wall -Wextra -Wpedantic -std=c11 -I..\firmware\common ^
    test_common.c ..\firmware\common\gtmt_codec.c ..\firmware\common\gtmt_crypto.c ^
    -o test_common.exe -lbcrypt || exit /b 1
.\test_common.exe || exit /b 1

gcc -O2 -Wall -Wextra -Wpedantic -std=c11 -I..\firmware\sensor_basic ^
    test_crosscheck.c ..\firmware\sensor_basic\crosscheck.c -o test_crosscheck.exe || exit /b 1
.\test_crosscheck.exe
