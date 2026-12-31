#!/bin/bash
# Builds the core: one static ARM64 program without a C library.
# norelro keeps variables and .bss in one segment. A .bss segment of its own that starts inside the page of .data makes kernels from 6.7 on
# clear that page: the unpacker of 0.2.0 lost its variables there and ended with "Could not start: 18446744073709551615".
set -euo pipefail
cd "$(dirname "$0")"; W=${NIX_WORK:-$HOME/nixbox-work}; U=${BIONIC_UAPI:-$HOME/droidbox-work/aosp/bionic/libc/kernel}
C=(clang-15 --target=aarch64-linux-gnu -O2 -march=armv8-a -mno-outline-atomics -ffreestanding -fno-stack-protector -fno-pic -fno-builtin-memcpy -fno-builtin-memset -Wall -Wno-misleading-indentation -Wno-bitwise-op-parentheses -Wno-unused-value \
  -fno-asynchronous-unwind-tables -nostdinc -isystem shim -isystem "$(clang-15 -print-resource-dir)/include" -isystem "$U/uapi" -isystem "$U/uapi/asm-arm64" -isystem "$U/android/uapi" \
  -nostdlib -static -fuse-ld=lld-15 -Wl,-T,link.ld -Wl,-z,max-page-size=4096 -Wl,-z,norelro -Wl,--build-id=none -s)
mkdir -p shim/sys; printf '#pragma once\n#include <linux/time.h>\n' > shim/sys/time.h
printf '#pragma once\n#include <stddef.h>\nvoid *memcpy(void *, const void *, size_t); void *memmove(void *, const void *, size_t); void *memset(void *, int, size_t); int memcmp(const void *, const void *, size_t); size_t strlen(const char *);\n' > shim/string.h
printf '#pragma once\n#include <stddef.h>\nstatic inline void *malloc(size_t n) { return 0; } static inline void *calloc(size_t n, size_t m) { return 0; } static inline void free(void *p) {}\n' > shim/stdlib.h
rm -f "$W"/out/lib{nixbox,unpack}.so      # so that a failed build is seen
"${C[@]}" -o "$W/out/libnixbox.so" loader.c trap.c sysv.c camera.c cgroup.c hardware.c guest.c ns.c &
"${C[@]}" -w -DZSTD_DISABLE_ASM -DZSTD="\"$W/dl/zstd/build/single_file_libs/zstddeclib.c\"" -o "$W/out/libunpack.so" unpack.c & wait
for f in nixbox unpack; do [ "$(llvm-readelf-15 -lW "$W/out/lib$f.so" | grep -cE "LOAD.* RW ")" = 1 ] || { echo "lib$f.so: variables and .bss have to be in one segment"; exit 1; }; done
ls -l "$W/out/libnixbox.so" "$W/out/libunpack.so"
