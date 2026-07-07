@echo off
REM Build script for Windows (using gcc/MinGW)

set CC=gcc
set CFLAGS=-Wall -Wextra -O2 -g -std=c11 -D_GNU_SOURCE
set LDFLAGS=-lws2_32 -lpthread

if not exist build mkdir build
if not exist build\net mkdir build\net
if not exist build\util mkdir build\util

echo Compiling...
%CC% %CFLAGS% -c src\util\log.c -o build\util\log.o
%CC% %CFLAGS% -c src\util\ring_buffer.c -o build\util\ring_buffer.o
%CC% %CFLAGS% -c src\net\conn.c -o build\net\conn.o
%CC% %CFLAGS% -c src\net\listener.c -o build\net\listener.o
%CC% %CFLAGS% -c src\config.c -o build\config.o
%CC% %CFLAGS% -c src\main.c -o build\main.o

echo Linking...
%CC% build\util\log.o build\util\ring_buffer.o build\net\conn.o build\net\listener.o build\config.o build\main.o -o kizuma.exe %LDFLAGS%

if %ERRORLEVEL% EQU 0 (
    echo Build successful: kizuma.exe
) else (
    echo Build failed
)
