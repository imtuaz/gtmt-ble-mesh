@echo off
REM Build app PC bang MinGW gcc.
REM Can 2 file sqlite3.c va sqlite3.h (ban "amalgamation" tai tu https://sqlite.org/download.html)
REM dat cung thu muc voi file nay.

if not exist sqlite3.c (
  echo [LOI] Thieu sqlite3.c / sqlite3.h. Tai "sqlite-amalgamation-xxxx.zip" tu sqlite.org,
  echo       giai nen va copy sqlite3.c + sqlite3.h vao thu muc nay.
  exit /b 1
)

if not exist sqlite3.o (
  echo Dang build SQLite lan dau ^(hoi lau^)...
  gcc -O2 -c sqlite3.c -o sqlite3.o -DSQLITE_THREADSAFE=1 || exit /b 1
)

gcc -O2 -Wall -Wextra -std=c11 main.c link.c db.c cloud.c util.c mesh.c gtmt_codec.c gtmt_crypto.c crosscheck.c filter.c sqlite3.o ^
    -o gtmt_pc.exe -lwinhttp || exit /b 1

echo Build xong: gtmt_pc.exe
