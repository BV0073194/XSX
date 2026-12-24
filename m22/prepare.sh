#!/bin/sh
# From the repository root under Ubuntu 26.04 WSL, without system installation.
set -eu
mkdir -p build/m22
cd build/m22
packages=$(mktemp -d)
here=$PWD
(
    cd "$packages"
    apt-get download ovmf-generic qemu-system-x86 qemu-system-data seabios libjpeg-turbo8 libfdt1 libslirp0
    dpkg-deb -x ovmf-generic_*.deb edk
    mkdir -p "$here/edk/usr/share/OVMF"
    cp edk/usr/share/ovmf/OVMF.fd "$here/edk/usr/share/OVMF/OVMF.fd"
    for package in qemu-*.deb seabios_*.deb lib*.deb; do
        dpkg-deb -x "$package" "$here/q"
    done
    cd "$here"
    python3 "$here/../../m22/tables.py"
    cp fw.bin "$here/fw.bin"
    mkdir -p "$here/../m23"
    python3 "$here/../../m22/tables.py" --smp8
    cp fw.bin "$here/../m23/fw.bin"
)
case "$packages" in /tmp/tmp.*) rm -rf -- "$packages" ;; esac
