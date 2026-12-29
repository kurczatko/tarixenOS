#!/usr/bin/env python3

import os
import re
import subprocess
import sys

KERNEL_LOAD_BASE = 0x00100000
FRAME_ALLOC_START = 0x00200000
BSS_MIN_ADDR = 0x01000000
KERNEL_MAPPED_END = 0x02800000


def run_readelf(args):
    res = subprocess.run(
        ["readelf"] + args,
        capture_output=True,
        text=True,
        check=True,
    )
    return res.stdout


def parse_sections(elf_path):
    out = run_readelf(["-S", "-W", elf_path])
    sections = []
    pat = re.compile(
        r"^\s*\[\s*\d+\]\s+(\S+)\s+(\S+)\s+([0-9a-fA-F]+)\s+([0-9a-fA-F]+)\s+([0-9a-fA-F]+)\s+[0-9a-fA-F]+\s+(\S*)"
    )
    for line in out.splitlines():
        m = pat.match(line)
        if not m:
            continue
        name, stype, addr_s, off_s, size_s, flags = m.groups()
        if "A" not in flags:
            continue
        addr = int(addr_s, 16)
        off = int(off_s, 16)
        size = int(size_s, 16)
        sections.append({
            "name": name,
            "type": stype,
            "addr": addr,
            "end": addr + size,
            "off": off,
            "size": size,
            "flags": flags,
        })
    return sections


def parse_segments(elf_path):
    out = run_readelf(["-l", "-W", elf_path])
    segments = []
    pat = re.compile(
        r"^\s*(LOAD)\s+0x([0-9a-fA-F]+)\s+0x([0-9a-fA-F]+)\s+0x([0-9a-fA-F]+)\s+0x([0-9a-fA-F]+)\s+0x([0-9a-fA-F]+)"
    )
    for line in out.splitlines():
        m = pat.match(line)
        if not m:
            continue
        _, off_s, vaddr_s, paddr_s, filesz_s, memsz_s = m.groups()
        vaddr = int(vaddr_s, 16)
        paddr = int(paddr_s, 16)
        filesz = int(filesz_s, 16)
        memsz = int(memsz_s, 16)
        segments.append({
            "vaddr": vaddr,
            "vend": vaddr + memsz,
            "paddr": paddr,
            "pend": paddr + memsz,
            "filesz": filesz,
            "memsz": memsz,
        })
    return segments


def check_overlaps(items, start_key, end_key, label_fn):
    errors = []
    sorted_items = sorted(items, key=lambda x: (x[start_key], x[end_key]))
    for i in range(len(sorted_items)):
        a = sorted_items[i]
        if a[end_key] <= a[start_key]:
            continue
        for j in range(i + 1, len(sorted_items)):
            b = sorted_items[j]
            if b[end_key] <= b[start_key]:
                continue
            if b[start_key] < a[end_key]:
                errors.append(
                    f"Nakladanie sie {label_fn(a)} [0x{a[start_key]:08x}..0x{a[end_key]:08x}) "
                    f"oraz {label_fn(b)} [0x{b[start_key]:08x}..0x{b[end_key]:08x})"
                )
    return errors


def main():
    if len(sys.argv) != 4:
        print(f"Uzycie: {sys.argv[0]} <kernel.elf> <kernel.bin> <max_sectors>", file=sys.stderr)
        return 2

    elf_path, bin_path, max_sectors_s = sys.argv[1], sys.argv[2], sys.argv[3]
    max_bin_bytes = int(max_sectors_s) * 512

    errors = []
    sections = parse_sections(elf_path)
    segments = parse_segments(elf_path)

    if not sections:
        errors.append("Brak sekcji SHF_ALLOC w pliku ELF jadra")

    # 1. Zadne dwie sekcje ALLOC (w tym .bss / NOBITS) nie moga na siebie nachodzic.
    errors.extend(
        check_overlaps(
            sections,
            "addr",
            "end",
            lambda s: f"sekcji {s['name']} ({s['type']})",
        )
    )

    # 2. Sprawdzenie granic dla sekcji ladowanych oraz sekcji .bss / NOBITS.
    bss_sections = []
    for s in sections:
        if s["type"] == "NOBITS" or "bss" in s["name"]:
            bss_sections.append(s)
            if s["addr"] < BSS_MIN_ADDR:
                errors.append(
                    f"Sekcja {s['name']} (0x{s['addr']:08x}..0x{s['end']:08x}) "
                    f"wchodzi ponizej 0x{BSS_MIN_ADDR:08x} i nadpisze stos/alokator ramek"
                )
            if s["end"] > KERNEL_MAPPED_END:
                errors.append(
                    f"Sekcja {s['name']} (0x{s['addr']:08x}..0x{s['end']:08x}) "
                    f"przekracza zmapowana pamiec jadra 0x{KERNEL_MAPPED_END:08x}"
                )
        else:
            if s["addr"] < KERNEL_LOAD_BASE:
                errors.append(
                    f"Sekcja {s['name']} (0x{s['addr']:08x}) lezy ponizej adresu bazowego 0x{KERNEL_LOAD_BASE:08x}"
                )
            if s["end"] > FRAME_ALLOC_START:
                errors.append(
                    f"Sekcja {s['name']} (0x{s['addr']:08x}..0x{s['end']:08x}) "
                    f"nachodzi na obszar alokatora ramek (>= 0x{FRAME_ALLOC_START:08x})"
                )

    if not bss_sections:
        errors.append("Nie znaleziono sekcji .bss w pliku ELF jadra")

    # 3. Segmenty PT_LOAD nie moga na siebie nachodzic.
    errors.extend(
        check_overlaps(
            segments,
            "vaddr",
            "vend",
            lambda g: "segmentu PT_LOAD (VMA)",
        )
    )
    errors.extend(
        check_overlaps(
            segments,
            "paddr",
            "pend",
            lambda g: "segmentu PT_LOAD (LMA)",
        )
    )
    for idx, seg in enumerate(segments):
        if seg["filesz"] > seg["memsz"]:
            errors.append(
                f"Segment PT_LOAD #{idx} ma FileSiz (0x{seg['filesz']:x}) > MemSiz (0x{seg['memsz']:x})"
            )

    # 4. Rozmiar binarnego obrazu jadra musi zmiescic sie w sektorach bootloadera.
    if not os.path.isfile(bin_path):
        errors.append(f"Brak pliku binarnego jadra: {bin_path}")
    else:
        bin_size = os.path.getsize(bin_path)
        if bin_size > max_bin_bytes:
            errors.append(
                f"Obraz jadra {bin_path} ({bin_size} B) przekracza limit {max_bin_bytes} B ({max_sectors_s} sektorow)"
            )
        if KERNEL_LOAD_BASE + bin_size > FRAME_ALLOC_START:
            errors.append(
                f"Obraz jadra konczy sie na 0x{KERNEL_LOAD_BASE + bin_size:08x} "
                f"i nadpisze alokator ramek (>= 0x{FRAME_ALLOC_START:08x})"
            )

    if errors:
        print("BLAD WERYFIKACJI PAMIECI JADRA (przerwano budowanie obrazu):", file=sys.stderr)
        for err in errors:
            print(f"  - {err}", file=sys.stderr)
        return 1

    print(f"Weryfikacja pamieci jadra OK ({len(sections)} sekcji ALLOC, {len(segments)} segmenty PT_LOAD)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
