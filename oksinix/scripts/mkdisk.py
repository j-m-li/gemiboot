#!/usr/bin/env python3
# SPDX-License-Identifier: CC0-1.0
# Public Domain (CC0 1.0 Universal)
# Oksinix - Build bootable raw x86 disk image with MBR, kernel, and FAT32 partition

import struct
import sys


def make_dirent_83(name83, attr, cluster, size):
    assert len(name83) == 11
    entry = bytearray(32)
    entry[0:11] = name83
    entry[11] = attr
    struct.pack_into("<H", entry, 20, (cluster >> 16) & 0xFFFF)
    struct.pack_into("<H", entry, 26, cluster & 0xFFFF)
    struct.pack_into("<I", entry, 28, size)
    return entry


def lfn_checksum(name83):
    s = 0
    for b in name83:
        s = (((s & 1) << 7) + (s >> 1) + b) & 0xFF
    return s


def make_dirent_lfn(long_name, name83, attr, cluster, size):
    chk = lfn_checksum(name83)
    char_offs = (1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30)
    n_lfn = (len(long_name) + 12) // 13
    out = bytearray()
    for i in range(n_lfn):
        seq = n_lfn - i
        ent = bytearray(32)
        ent[0] = seq | (0x40 if i == 0 else 0x00)
        ent[11] = 0x0F
        ent[12] = 0x00
        ent[13] = chk
        chunk_start = (seq - 1) * 13
        for j, off in enumerate(char_offs):
            idx = chunk_start + j
            if idx < len(long_name):
                code = ord(long_name[idx])
            elif idx == len(long_name):
                code = 0x0000
            else:
                code = 0xFFFF
            struct.pack_into("<H", ent, off, code)
        out.extend(ent)
    out.extend(make_dirent_83(name83, attr, cluster, size))
    return out


def build_fat32_partition(part_sectors, linux_elf_bytes=b"", dyn_elf_bytes=b"",
                          shlib_so_bytes=b"", libc_so_bytes=b"", cc_elf_bytes=b"",
                          vi_elf_bytes=b"", telnet_elf_bytes=b"", sh_elf_bytes=b"",
                          as_elf_bytes=b"", ld_elf_bytes=b"", ccia_elf_bytes=b"",
                          libc_a_bytes=b"", ar_elf_bytes=b"", paint_elf_bytes=b""):
    part = bytearray(part_sectors * 512)

    bytes_per_sec = 512
    sec_per_clus = 1
    rsvd_sec_cnt = 32
    num_fats = 2
    fat_sz_32 = 16
    root_clus = 2
    fs_info_sec = 1

    # 1. FAT32 Volume Boot Record (VBR) at partition sector 0
    vbr = bytearray(512)
    vbr[0:3] = b"\xeb\x58\x90"
    vbr[3:11] = b"OKSINIX "
    struct.pack_into("<H", vbr, 0x0B, bytes_per_sec)
    vbr[0x0D] = sec_per_clus
    struct.pack_into("<H", vbr, 0x0E, rsvd_sec_cnt)
    vbr[0x10] = num_fats
    struct.pack_into("<H", vbr, 0x11, 0)       # root_ent_cnt = 0 for FAT32
    struct.pack_into("<H", vbr, 0x13, 0)       # tot_sec_16 = 0
    vbr[0x15] = 0xF8                           # media = fixed disk
    struct.pack_into("<H", vbr, 0x16, 0)       # fat_sz_16 = 0
    struct.pack_into("<H", vbr, 0x18, 63)      # sec_per_trk
    struct.pack_into("<H", vbr, 0x1A, 16)      # num_heads
    struct.pack_into("<I", vbr, 0x1C, 384)     # hidd_sec (partition LBA 384)
    struct.pack_into("<I", vbr, 0x20, part_sectors)
    struct.pack_into("<I", vbr, 0x24, fat_sz_32)
    struct.pack_into("<H", vbr, 0x28, 0)       # ext_flags
    struct.pack_into("<H", vbr, 0x2A, 0)       # fs_ver
    struct.pack_into("<I", vbr, 0x2C, root_clus)
    struct.pack_into("<H", vbr, 0x30, fs_info_sec)
    struct.pack_into("<H", vbr, 0x32, 6)       # bk_boot_sec
    vbr[0x40] = 0x80                           # drv_num
    vbr[0x42] = 0x29                           # boot_sig
    struct.pack_into("<I", vbr, 0x43, 0x20261031)
    vbr[0x47:0x52] = b"OKSINIXFAT "            # 11-byte volume label
    vbr[0x52:0x5A] = b"FAT32   "               # 8-byte fs_type signature
    vbr[510] = 0x55
    vbr[511] = 0xAA
    part[0:512] = vbr

    # 2. FSInfo sector at partition sector 1
    fsinfo = bytearray(512)
    struct.pack_into("<I", fsinfo, 0, 0x41615252)
    struct.pack_into("<I", fsinfo, 484, 0x61417272)
    struct.pack_into("<I", fsinfo, 488, 0xFFFFFFFF)
    struct.pack_into("<I", fsinfo, 492, 7)
    struct.pack_into("<I", fsinfo, 508, 0xAA550000)
    part[512:1024] = fsinfo

    # 3. FAT1 and FAT2 tables
    fat = bytearray(fat_sz_32 * 512)
    fat_entries = [
        0x0FFFFFF8,  # Cluster 0: media descriptor
        0x0FFFFFFF,  # Cluster 1: EOC
        0x00000003,  # Cluster 2: Root directory (sector 0 -> Cluster 3)
        0x0FFFFFFF,  # Cluster 3: Root directory (sector 1, EOC)
        0x0FFFFFFF,  # Cluster 4: README.TXT
        0x0FFFFFFF,  # Cluster 5: HELLO.C
        0x0FFFFFFF,  # Cluster 6: DOCS directory
        0x0FFFFFFF,  # Cluster 7: DOCS/NOTES.TXT
        0x0FFFFFFF,  # Cluster 8: DOCS/Long_Filename_Example.txt
        0x0FFFFFFF,  # Cluster 9: DOCS/HELLO.S
    ]
    def alloc_chain(blob):
        if not blob:
            return 0
        start_c = len(fat_entries)
        n_clus = (len(blob) + 511) // 512
        for i in range(n_clus):
            c = start_c + i
            nxt = (c + 1) if (i + 1 < n_clus) else 0x0FFFFFFF
            fat_entries.append(nxt)
        return start_c

    elf_start_clus = alloc_chain(linux_elf_bytes)
    dyn_start_clus = alloc_chain(dyn_elf_bytes)
    shlib_start_clus = alloc_chain(shlib_so_bytes)
    libc_start_clus = alloc_chain(libc_so_bytes)
    cc_start_clus = alloc_chain(cc_elf_bytes)
    vi_start_clus = alloc_chain(vi_elf_bytes)
    telnet_start_clus = alloc_chain(telnet_elf_bytes)
    sh_start_clus = alloc_chain(sh_elf_bytes)
    as_start_clus = alloc_chain(as_elf_bytes)
    ld_start_clus = alloc_chain(ld_elf_bytes)
    ccia_start_clus = alloc_chain(ccia_elf_bytes)
    libca_start_clus = alloc_chain(libc_a_bytes)
    ar_start_clus = alloc_chain(ar_elf_bytes)
    paint_start_clus = alloc_chain(paint_elf_bytes)

    max_data_clus = part_sectors - (rsvd_sec_cnt + num_fats * fat_sz_32) + 2
    if len(fat_entries) > max_data_clus:
        raise RuntimeError(
            f"FAT32 partition full: need {len(fat_entries)} clusters, only {max_data_clus} available"
        )

    struct.pack_into("<I", fsinfo, 492, len(fat_entries))
    part[512:1024] = fsinfo

    for idx, val in enumerate(fat_entries):
        struct.pack_into("<I", fat, idx * 4, val)

    fat1_off = rsvd_sec_cnt * 512
    fat2_off = (rsvd_sec_cnt + fat_sz_32) * 512
    part[fat1_off:fat1_off + len(fat)] = fat
    part[fat2_off:fat2_off + len(fat)] = fat

    # 4. Data Region (starts at sector rsvd_sec_cnt + 2 * fat_sz_32 = 64)
    data_sec_start = rsvd_sec_cnt + num_fats * fat_sz_32

    def clus_off(c):
        return (data_sec_start + (c - 2) * sec_per_clus) * 512

    readme_bytes = b"Oksinix FAT32 filesystem on USB Mass Storage (/dev/sda1 -> /mnt)\n"
    hello_bytes = b"int main() {return 0;}\n"
    notes_bytes = b"Subdirectory file inside FAT32 /mnt/DOCS/NOTES.TXT\n"
    lfn_doc_bytes = b"FAT32 Long File Name (VFAT LFN) read test passed!\n"
    hello_s_bytes = (
        b".section .data\n"
        b"msg: .ascii \"Hello from Oksinix as+ld!\\n\"\n"
        b".section .text\n"
        b".global _start\n"
        b"_start:\n"
        b"    movl $4, %eax\n"
        b"    movl $1, %ebx\n"
        b"    movl $msg, %ecx\n"
        b"    movl $26, %edx\n"
        b"    int $0x80\n"
        b"    movl $1, %eax\n"
        b"    xorl %ebx, %ebx\n"
        b"    int $0x80\n"
    )

    # Populate Clusters 2..3 (Root Directory, 32 entries)
    root_dir = bytearray(1024)
    root_dir[0:32] = make_dirent_83(b"OKSINIXFAT ", 0x08, 0, 0)
    root_dir[32:64] = make_dirent_83(b"README  TXT", 0x20, 4, len(readme_bytes))
    root_dir[64:96] = make_dirent_83(b"HELLO   C  ", 0x20, 5, len(hello_bytes))
    root_dir[96:128] = make_dirent_83(b"DOCS       ", 0x10, 6, 0)
    dir_pos = 128
    if linux_elf_bytes:
        root_dir[dir_pos:dir_pos + 32] = make_dirent_83(b"LINUX   ELF", 0x20, elf_start_clus, len(linux_elf_bytes))
        dir_pos += 32
    if dyn_elf_bytes:
        root_dir[dir_pos:dir_pos + 32] = make_dirent_83(b"DYN     ELF", 0x20, dyn_start_clus, len(dyn_elf_bytes))
        dir_pos += 32
    if shlib_so_bytes:
        root_dir[dir_pos:dir_pos + 32] = make_dirent_83(b"LIBTEST SO ", 0x20, shlib_start_clus, len(shlib_so_bytes))
        dir_pos += 32
    if libc_so_bytes:
        libc_ents = make_dirent_lfn("libc.so.6", b"LIBC_S~1SO ", 0x20, libc_start_clus, len(libc_so_bytes))
        root_dir[dir_pos:dir_pos + len(libc_ents)] = libc_ents
        dir_pos += len(libc_ents)
    if cc_elf_bytes:
        root_dir[dir_pos:dir_pos + 32] = make_dirent_83(b"CC      ELF", 0x20, cc_start_clus, len(cc_elf_bytes))
        dir_pos += 32
    if vi_elf_bytes:
        root_dir[dir_pos:dir_pos + 32] = make_dirent_83(b"VI      ELF", 0x20, vi_start_clus, len(vi_elf_bytes))
        dir_pos += 32
    if telnet_elf_bytes:
        root_dir[dir_pos:dir_pos + 32] = make_dirent_83(b"TELNET  ELF", 0x20, telnet_start_clus, len(telnet_elf_bytes))
        dir_pos += 32
    if sh_elf_bytes:
        root_dir[dir_pos:dir_pos + 32] = make_dirent_83(b"SH      ELF", 0x20, sh_start_clus, len(sh_elf_bytes))
        dir_pos += 32
    if as_elf_bytes:
        root_dir[dir_pos:dir_pos + 32] = make_dirent_83(b"AS      ELF", 0x20, as_start_clus, len(as_elf_bytes))
        dir_pos += 32
    if ld_elf_bytes:
        root_dir[dir_pos:dir_pos + 32] = make_dirent_83(b"LD      ELF", 0x20, ld_start_clus, len(ld_elf_bytes))
        dir_pos += 32
    if ccia_elf_bytes:
        root_dir[dir_pos:dir_pos + 32] = make_dirent_83(b"CCIA       ", 0x20, ccia_start_clus, len(ccia_elf_bytes))
        dir_pos += 32
    if libc_a_bytes:
        root_dir[dir_pos:dir_pos + 32] = make_dirent_83(b"LIBC    A  ", 0x20, libca_start_clus, len(libc_a_bytes))
        dir_pos += 32
    if ar_elf_bytes:
        root_dir[dir_pos:dir_pos + 32] = make_dirent_83(b"AR      ELF", 0x20, ar_start_clus, len(ar_elf_bytes))
        dir_pos += 32
    if paint_elf_bytes:
        root_dir[dir_pos:dir_pos + 32] = make_dirent_83(b"PAINT   ELF", 0x20, paint_start_clus, len(paint_elf_bytes))
        dir_pos += 32
    part[clus_off(2):clus_off(2) + 512] = root_dir[0:512]
    part[clus_off(3):clus_off(3) + 512] = root_dir[512:1024]

    # Populate Cluster 4 (README.TXT)
    part[clus_off(4):clus_off(4) + len(readme_bytes)] = readme_bytes

    # Populate Cluster 5 (HELLO.C)
    part[clus_off(5):clus_off(5) + len(hello_bytes)] = hello_bytes

    # Populate Cluster 6 (DOCS Directory)
    docs_dir = bytearray(512)
    docs_dir[0:32] = make_dirent_83(b".          ", 0x10, 6, 0)
    docs_dir[32:64] = make_dirent_83(b"..         ", 0x10, 0, 0)
    docs_dir[64:96] = make_dirent_83(b"NOTES   TXT", 0x20, 7, len(notes_bytes))
    lfn_ents = make_dirent_lfn("Long_Filename_Example.txt", b"LONG_F~1TXT", 0x20, 8, len(lfn_doc_bytes))
    docs_dir[96:96 + len(lfn_ents)] = lfn_ents
    hs_pos = 96 + len(lfn_ents)
    docs_dir[hs_pos:hs_pos + 32] = make_dirent_83(b"HELLO   S  ", 0x20, 9, len(hello_s_bytes))
    part[clus_off(6):clus_off(6) + 512] = docs_dir

    # Populate Cluster 7 (DOCS/NOTES.TXT)
    part[clus_off(7):clus_off(7) + len(notes_bytes)] = notes_bytes

    # Populate Cluster 8 (DOCS/Long_Filename_Example.txt)
    part[clus_off(8):clus_off(8) + len(lfn_doc_bytes)] = lfn_doc_bytes

    # Populate Cluster 9 (DOCS/HELLO.S)
    part[clus_off(9):clus_off(9) + len(hello_s_bytes)] = hello_s_bytes

    # Populate Clusters for userland ELF binaries & shared libraries
    if linux_elf_bytes:
        part[clus_off(elf_start_clus):clus_off(elf_start_clus) + len(linux_elf_bytes)] = linux_elf_bytes
    if dyn_elf_bytes:
        part[clus_off(dyn_start_clus):clus_off(dyn_start_clus) + len(dyn_elf_bytes)] = dyn_elf_bytes
    if shlib_so_bytes:
        part[clus_off(shlib_start_clus):clus_off(shlib_start_clus) + len(shlib_so_bytes)] = shlib_so_bytes
    if libc_so_bytes:
        part[clus_off(libc_start_clus):clus_off(libc_start_clus) + len(libc_so_bytes)] = libc_so_bytes
    if cc_elf_bytes:
        part[clus_off(cc_start_clus):clus_off(cc_start_clus) + len(cc_elf_bytes)] = cc_elf_bytes
    if vi_elf_bytes:
        part[clus_off(vi_start_clus):clus_off(vi_start_clus) + len(vi_elf_bytes)] = vi_elf_bytes
    if telnet_elf_bytes:
        part[clus_off(telnet_start_clus):clus_off(telnet_start_clus) + len(telnet_elf_bytes)] = telnet_elf_bytes
    if sh_elf_bytes:
        part[clus_off(sh_start_clus):clus_off(sh_start_clus) + len(sh_elf_bytes)] = sh_elf_bytes
    if as_elf_bytes:
        part[clus_off(as_start_clus):clus_off(as_start_clus) + len(as_elf_bytes)] = as_elf_bytes
    if ld_elf_bytes:
        part[clus_off(ld_start_clus):clus_off(ld_start_clus) + len(ld_elf_bytes)] = ld_elf_bytes
    if ccia_elf_bytes:
        part[clus_off(ccia_start_clus):clus_off(ccia_start_clus) + len(ccia_elf_bytes)] = ccia_elf_bytes
    if libc_a_bytes:
        part[clus_off(libca_start_clus):clus_off(libca_start_clus) + len(libc_a_bytes)] = libc_a_bytes
    if ar_elf_bytes:
        part[clus_off(ar_start_clus):clus_off(ar_start_clus) + len(ar_elf_bytes)] = ar_elf_bytes
    if paint_elf_bytes:
        part[clus_off(paint_start_clus):clus_off(paint_start_clus) + len(paint_elf_bytes)] = paint_elf_bytes

    return part


def main():
    if len(sys.argv) < 4:
        print(f"Usage: {sys.argv[0]} <mbr.bin> <kernel.bin> <out_disk.img>", file=sys.stderr)
        sys.exit(1)

    mbr_path = sys.argv[1]
    kernel_bin_path = sys.argv[2]
    out_path = sys.argv[3]

    total_sectors = 2048  # 1 MiB (2048 * 512B sectors)
    part_start_lba = 384
    part_sectors = total_sectors - part_start_lba  # 1664 sectors
    total_size = total_sectors * 512

    with open(mbr_path, "rb") as f:
        mbr_data = f.read()

    if len(mbr_data) != 512:
        raise RuntimeError(f"Expected 512-byte MBR image, got {len(mbr_data)} bytes")
    if mbr_data[510:512] != b"\x55\xaa":
        raise RuntimeError("Missing 0x55AA MBR boot signature in mbr.bin")

    with open(kernel_bin_path, "rb") as f:
        kernel_data = f.read()

    max_kernel_size = 352 * 512  # 176 KiB loaded by MBR (LBA 1..352)
    if len(kernel_data) > max_kernel_size:
        raise RuntimeError(
            f"Kernel binary ({len(kernel_data)} B) exceeds MBR loader limit ({max_kernel_size} B)"
        )

    linux_elf_bytes = b""
    dyn_elf_bytes = b""
    shlib_so_bytes = b""
    libc_so_bytes = b""
    cc_elf_bytes = b""
    vi_elf_bytes = b""
    telnet_elf_bytes = b""
    sh_elf_bytes = b""
    as_elf_bytes = b""
    ld_elf_bytes = b""
    ccia_elf_bytes = b""
    libc_a_bytes = b""
    ar_elf_bytes = b""
    paint_elf_bytes = b""
    pos_args = []
    idx = 1
    while idx < len(sys.argv):
        if sys.argv[idx] == "--ccia" and idx + 1 < len(sys.argv):
            with open(sys.argv[idx + 1], "rb") as f:
                ccia_elf_bytes = f.read()
            idx += 2
        elif sys.argv[idx] == "--libca" and idx + 1 < len(sys.argv):
            with open(sys.argv[idx + 1], "rb") as f:
                libc_a_bytes = f.read()
            idx += 2
        elif sys.argv[idx] == "--ar" and idx + 1 < len(sys.argv):
            with open(sys.argv[idx + 1], "rb") as f:
                ar_elf_bytes = f.read()
            idx += 2
        elif sys.argv[idx] == "--paint" and idx + 1 < len(sys.argv):
            with open(sys.argv[idx + 1], "rb") as f:
                paint_elf_bytes = f.read()
            idx += 2
        else:
            pos_args.append(sys.argv[idx])
            idx += 1

    if len(pos_args) >= 4:
        with open(pos_args[3], "rb") as f:
            linux_elf_bytes = f.read()
    if len(pos_args) >= 5:
        with open(pos_args[4], "rb") as f:
            dyn_elf_bytes = f.read()
    if len(pos_args) >= 6:
        with open(pos_args[5], "rb") as f:
            shlib_so_bytes = f.read()
    if len(pos_args) >= 7:
        with open(pos_args[6], "rb") as f:
            libc_so_bytes = f.read()
    if len(pos_args) >= 8:
        with open(pos_args[7], "rb") as f:
            cc_elf_bytes = f.read()
    if len(pos_args) >= 9:
        with open(pos_args[8], "rb") as f:
            vi_elf_bytes = f.read()
    if len(pos_args) >= 10:
        with open(pos_args[9], "rb") as f:
            telnet_elf_bytes = f.read()
    if len(pos_args) >= 11:
        with open(pos_args[10], "rb") as f:
            sh_elf_bytes = f.read()
    if len(pos_args) >= 12:
        with open(pos_args[11], "rb") as f:
            as_elf_bytes = f.read()
    if len(pos_args) >= 13:
        with open(pos_args[12], "rb") as f:
            ld_elf_bytes = f.read()
    if len(pos_args) >= 14 and not ccia_elf_bytes:
        with open(pos_args[13], "rb") as f:
            ccia_elf_bytes = f.read()

    fat32_part = build_fat32_partition(part_sectors, linux_elf_bytes, dyn_elf_bytes,
                                       shlib_so_bytes, libc_so_bytes, cc_elf_bytes,
                                       vi_elf_bytes, telnet_elf_bytes, sh_elf_bytes,
                                       as_elf_bytes, ld_elf_bytes, ccia_elf_bytes,
                                       libc_a_bytes, ar_elf_bytes, paint_elf_bytes)

    image = bytearray(total_size)
    image[0:512] = mbr_data
    image[512:512 + len(kernel_data)] = kernel_data
    image[part_start_lba * 512:] = fat32_part

    with open(out_path, "wb") as f:
        f.write(image)

    print(
        f"Created bootable + FAT32 disk image: {out_path} "
        f"({total_size} bytes, MBR=512B, kernel={len(kernel_data)}B, FAT32@LBA{part_start_lba}={len(fat32_part)}B)"
    )


if __name__ == "__main__":
    main()
