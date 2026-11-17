#!/bin/bash
# Builds MultiPAFixup.kext with only clang (Command Line Tools) + Acidanthera MacKernelSDK + VoodooI2C headers.
# Usage: ./build.sh        -> produces build/MultiPAFixup.kext
set -e
cd "$(dirname "$0")"
mkdir -p build deps
[ -d deps/MacKernelSDK ] || git clone --depth 1 https://github.com/acidanthera/MacKernelSDK deps/MacKernelSDK
[ -d deps/VoodooI2C ]    || git clone --depth 1 --branch master --recursive https://github.com/VoodooI2C/VoodooI2C deps/VoodooI2C
SDK="$PWD/deps/MacKernelSDK"

# Every folder in VoodooI2C (and its submodules) that holds headers
VINC=$(find deps/VoodooI2C -name '*.hpp' -o -name '*.h' | xargs -n1 dirname | sort -u | sed 's/^/-I/' | tr '\n' ' ')

CXXFLAGS="-arch x86_64 -mmacosx-version-min=10.15 -std=c++17 -fno-rtti -fno-exceptions -fapple-kext -mkernel \
 -nostdinc -nostdlib -DKERNEL -DKERNEL_PRIVATE -DDRIVER_PRIVATE -DAPPLE -DNeXT -DKERNEL_USER=0 \
 -I$SDK/Headers -I$SDK/Headers/IOKit -I. -IMultiPAFixup $VINC"

clang++ $CXXFLAGS -c MultiPAFixup/MultiPAFixup.cpp -o build/MultiPAFixup.o
clang -arch x86_64 -mmacosx-version-min=10.15 -fapple-kext -mkernel -nostdinc -DKERNEL -DKERNEL_PRIVATE -DDRIVER_PRIVATE -DAPPLE -DNeXT \
 -I$SDK/Headers -c MultiPAFixup/kmod_info.c -o build/kmod_info.o

K=build/MultiPAFixup.kext/Contents
rm -rf build/MultiPAFixup.kext; mkdir -p $K/MacOS
LINK="clang++ -arch x86_64 -mmacosx-version-min=10.15 -nostdlib -Xlinker -kext -Xlinker -no_data_const \
  -L$SDK/Library/x86_64 build/MultiPAFixup.o build/kmod_info.o -lkmodc++ -lkmod -lcc_kext -o $K/MacOS/MultiPAFixup"
# Prefer Apple's classic linker: the new one emits chained fixups that OpenCore cannot inject.
if ! $LINK -Wl,-ld_classic; then
  echo "WARNING: classic linker not available, using default linker"
  $LINK
fi
cp MultiPAFixup/Info.plist $K/Info.plist
echo "Built: build/MultiPAFixup.kext"
