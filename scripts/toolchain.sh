#!/usr/bin/env bash
# =============================================================================
# scripts/toolchain.sh
# Builds the x86_64-elf cross-compiler (binutils + gcc) into ~/opt/cross.
#
# Run from WSL Ubuntu:
#   cd /mnt/e/PROJECTS\!/jarvis
#   bash scripts/toolchain.sh
#
# After completion, add to ~/.bashrc:
#   export PATH="$HOME/opt/cross/bin:$PATH"
# =============================================================================
set -e

TARGET="x86_64-elf"
PREFIX="$HOME/opt/cross"
BINUTILS_VER="2.42"
GCC_VER="14.2.0"
JOBS=$(nproc)

echo "==> Installing build dependencies..."
sudo apt-get update -qq
sudo apt-get install -y -qq \
    build-essential wget tar bzip2 \
    libgmp-dev libmpfr-dev libmpc-dev \
    texinfo nasm qemu-system-x86

export PATH="$PREFIX/bin:$PATH"
mkdir -p ~/src && cd ~/src

# ── binutils ──────────────────────────────────────────────────────────────────
if [ ! -f "$PREFIX/bin/$TARGET-ld" ]; then
    echo "==> Downloading binutils $BINUTILS_VER..."
    wget -nc -q "https://ftp.gnu.org/gnu/binutils/binutils-$BINUTILS_VER.tar.xz"
    tar xf "binutils-$BINUTILS_VER.tar.xz"

    echo "==> Building binutils..."
    mkdir -p build-binutils && cd build-binutils
    ../binutils-$BINUTILS_VER/configure \
        --target="$TARGET" \
        --prefix="$PREFIX" \
        --with-sysroot \
        --disable-nls \
        --disable-werror \
        --quiet
    make -j$JOBS --quiet
    make install --quiet
    cd ..
    echo "    binutils OK"
else
    echo "==> binutils already installed, skipping."
fi

# ── gcc ───────────────────────────────────────────────────────────────────────
if [ ! -f "$PREFIX/bin/$TARGET-gcc" ]; then
    echo "==> Downloading gcc $GCC_VER..."
    wget -nc -q "https://ftp.gnu.org/gnu/gcc/gcc-$GCC_VER/gcc-$GCC_VER.tar.xz"
    tar xf "gcc-$GCC_VER.tar.xz"

    echo "==> Building gcc (this takes ~20 min)..."
    mkdir -p build-gcc && cd build-gcc
    ../gcc-$GCC_VER/configure \
        --target="$TARGET" \
        --prefix="$PREFIX" \
        --disable-nls \
        --enable-languages=c \
        --without-headers \
        --quiet
    make -j$JOBS --quiet all-gcc
    make -j$JOBS --quiet all-target-libgcc
    make install-gcc --quiet
    make install-target-libgcc --quiet
    cd ..
    echo "    gcc OK"
else
    echo "==> gcc already installed, skipping."
fi

# ── PATH setup ────────────────────────────────────────────────────────────────
PROFILE_LINE="export PATH=\"\$HOME/opt/cross/bin:\$PATH\""
if ! grep -qF "opt/cross" ~/.bashrc; then
    echo "$PROFILE_LINE" >> ~/.bashrc
    echo "==> Added cross-compiler to ~/.bashrc"
fi

echo ""
echo "==> Toolchain ready!"
echo "    $TARGET-gcc: $(${PREFIX}/bin/${TARGET}-gcc --version | head -1)"
echo ""
echo "    Run builds with:"
echo "      cd /mnt/e/PROJECTS\!/jarvis && make run"
