@echo off
REM Build script for Windows (using gcc/MinGW)

set CC=gcc
set CFLAGS=-Wall -Wextra -O2 -g -std=c11 -D_GNU_SOURCE
set LDFLAGS=-lws2_32 -lpthread -lssl -lcrypto

if not exist build mkdir build
if not exist build\net mkdir build\net
if not exist build\util mkdir build\util
if not exist build\http mkdir build\http
if not exist build\lb mkdir build\lb
if not exist build\ratelimit mkdir build\ratelimit

echo Compiling...
%CC% %CFLAGS% -c src\util\log.c -o build\util\log.o
%CC% %CFLAGS% -c src\util\ring_buffer.c -o build\util\ring_buffer.o
%CC% %CFLAGS% -c src\util\slab.c -o build\util\slab.o
%CC% %CFLAGS% -c src\net\conn.c -o build\net\conn.o
%CC% %CFLAGS% -c src\net\listener.c -o build\net\listener.o
%CC% %CFLAGS% -c src\net\conn_pool.c -o build\net\conn_pool.o
%CC% %CFLAGS% -c src\net\tls.c -o build\net\tls.o
%CC% %CFLAGS% -c src\config.c -o build\config.o
%CC% %CFLAGS% -c src\http\parser.c -o build\http\parser.o
%CC% %CFLAGS% -c src\http\keepalive.c -o build\http\keepalive.o
%CC% %CFLAGS% -c src\http\http2.c -o build\http\http2.o
%CC% %CFLAGS% -c src\http\hpack.c -o build\http\hpack.o
%CC% %CFLAGS% -c src\lb\strategy.c -o build\lb\strategy.o
%CC% %CFLAGS% -c src\lb\healthcheck.c -o build\lb\healthcheck.o
%CC% %CFLAGS% -c src\ratelimit\token_bucket.c -o build\ratelimit\token_bucket.o
%CC% %CFLAGS% -c src\main.c -o build\main.o

echo Linking...
%CC% build\util\log.o build\util\ring_buffer.o build\util\slab.o build\net\conn.o build\net\listener.o build\net\conn_pool.o build\net\tls.o build\config.o build\http\parser.o build\http\keepalive.o build\http\http2.o build\http\hpack.o build\lb\strategy.o build\lb\healthcheck.o build\ratelimit\token_bucket.o build\main.o -o kizuma.exe %LDFLAGS%

if %ERRORLEVEL% EQU 0 (
    echo Build successful: kizuma.exe
) else (
    echo Build failed
)
