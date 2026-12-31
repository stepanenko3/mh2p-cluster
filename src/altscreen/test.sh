#!/bin/sh
# Host test of altscreen.c (test/test_main.c), compiled natively. Needs Docker;
# any image with gcc will do, IMAGE= names another one than the toolchain's (its
# own PATH puts the QNX assembler first, hence the plain PATH).
set -e
cd "$(dirname "$0")"
docker run --rm --network none -v "$PWD":/src:ro -w /tmp ${IMAGE:---platform linux/amd64 qnx65-armv7-toolchain:4.9} sh -c '
  PATH=/usr/local/bin:/usr/bin:/bin; export PATH
  mkdir -p /mnt/ota/modkit/Logs
  gcc -std=gnu99 -O1 -g -Wall -Wextra -Wno-unused-function -rdynamic -o t /src/test/test_main.c -ldl -lpthread -lrt && ./t'
