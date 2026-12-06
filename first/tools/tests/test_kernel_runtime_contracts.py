"""Execute native C regressions against the real driver and ELF validator."""
import pathlib
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]


class TestKernelRuntimeContracts(unittest.TestCase):
    @unittest.skipUnless(shutil.which("gcc"), "native GCC is required")
    def test_ata_polling_capacity_serial_timeout_and_elf_bounds(self):
        with tempfile.TemporaryDirectory() as td:
            path = pathlib.Path(td)
            (path / "io.h").write_text(r'''
#ifndef TEST_IO_H
#define TEST_IO_H
#include <stdint.h>
static unsigned polls, writes;
static uint8_t status;
static unsigned disk_mode, pending, bad_command, sector_writes;
static uint8_t inb(uint16_t port) {
    ++polls;
    if (disk_mode && (port==0x1F7 || port==0x3F6)) {
        if (pending && --pending == 0) status=0x50;
        return status;
    }
    if (port == 0x3FD) return status;
    return status == 0x40 && polls > 3 ? 0x48 : status;
}
static void outb(uint16_t p, uint8_t v) {
    ++writes;
    if (disk_mode && p==0x1F7) {
        if (pending) ++bad_command;
        if (v==0x30) status=0x48;
        if (v==0xE7) { status=0x80; pending=10; }
    }
}
static void ins_words(uint16_t p, void* d, uint32_t n) {(void)p;(void)d;(void)n;}
static void outs_words(uint16_t p, const void* d, uint32_t n) {
    (void)p;(void)d;(void)n;
    if (disk_mode) { ++sector_writes; pending=10; status=0x80; }
}
#endif
''', encoding="utf-8")
            source = r'''
#include <assert.h>
#include <string.h>
#include "ata.c"
#include "serial.h"
#include "elf.c"
#include "hello_elf.h"
uint64_t pmm_alloc_frame(void) { return 0; }
void pmm_free_frame(uint64_t p) { (void)p; }
int paging_map_4k(uint64_t v, uint64_t p, uint64_t f) {(void)v;(void)p;(void)f;return -1;}
int paging_set_4k_flags(uint64_t v, uint64_t f) {(void)v;(void)f;return -1;}
int main(void) {
    status=0x40; polls=0;
    assert(ata_wait(ATA_SR_DRQ, ATA_SR_DRQ)==0 && polls==4);
    status=0x41; polls=0;
    assert(ata_wait(ATA_SR_BSY, 0)==-1);
    status=0; polls=0; writes=0;
    serial_debug_putc('x');
    assert(polls==0x2000 && writes==0);
    status=0x20; polls=0;
    serial_debug_putc('x');
    assert(polls==1 && writes==1);
    g_ata_ok=1;
    g_ata_id[83]=1<<2; g_ata_id[60]=123;
    assert(ata_total_sectors()==123);
    g_ata_id[83]=1<<10; g_ata_id[100]=456;
    assert(ata_total_sectors()==456);
    g_ata_id[103]=1;
    assert(ata_total_sectors()==0x10000000ULL);
    unsigned char sectors[1024]={0};
    disk_mode=1; status=0x50;
    assert(ata_write_sectors(7060,2,sectors)==0);
    assert(sector_writes==2 && bad_command==0 && pending==0);
    disk_mode=0;
    assert(elf_validate(hello_elf, sizeof(hello_elf))==0);
    unsigned char copy[sizeof(hello_elf)];
    memcpy(copy,hello_elf,sizeof(copy));
    elf64_ehdr_t* h=(elf64_ehdr_t*)copy;
    h->e_phoff=UINT64_MAX-1;
    assert(elf_validate(copy,sizeof(copy))==-1);
    memcpy(copy,hello_elf,sizeof(copy));
    elf64_phdr_t* p=(elf64_phdr_t*)(copy+h->e_phoff);
    p->p_filesz=p->p_memsz+1;
    assert(elf_validate(copy,sizeof(copy))==-1);
    memcpy(copy,hello_elf,sizeof(copy));
    p->p_vaddr=0x100000;
    assert(elf_validate(copy,sizeof(copy))==-1);
    memcpy(copy,hello_elf,sizeof(copy));
    p->p_offset=UINT64_MAX;
    assert(elf_validate(copy,sizeof(copy))==-1);
    assert(elf_validate(copy,63)==-1);
    return 0;
}
'''
            (path / "test.c").write_text(source, encoding="utf-8")
            exe = path / "test.exe"
            subprocess.run([shutil.which("gcc"), "-std=c11", "-Wall", "-Wextra",
                            "-I", str(path), "-I", str(ROOT / "kernel/drivers"),
                            "-I", str(ROOT / "kernel/core"), str(path / "test.c"),
                            "-o", str(exe)], check=True, capture_output=True)
            subprocess.run([str(exe)], check=True, capture_output=True, timeout=10)
