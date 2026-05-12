@echo off
REM ── 如需修改第三方库路径，只需改下面这一行 ──
set LIB_DIR=E:/Libraries

echo Compiling 理财记账小助手...
gcc -O2 -c "%LIB_DIR%/sqlite/sqlite3.c" -o sqlite3.o -I"%LIB_DIR%/sqlite"
g++ -std=c++17 -O2 -I. -I"%LIB_DIR%/httplib" -I"%LIB_DIR%/json" -I"%LIB_DIR%/sqlite" -D_WIN32_WINNT=0x0A00 -c server.cpp -o server.o
g++ -std=c++17 -O2 -I. -I"%LIB_DIR%/httplib" -I"%LIB_DIR%/json" -I"%LIB_DIR%/sqlite" -D_WIN32_WINNT=0x0A00 -c db_sqlite.cpp -o db_sqlite.o
g++ -std=c++17 -O2 server.o db_sqlite.o sqlite3.o -o server.exe -lws2_32 -lpthread -lcrypt32 -static
if %errorlevel% equ 0 (
    echo Build successful! Run: server.exe
) else (
    echo Build failed!
)
pause
