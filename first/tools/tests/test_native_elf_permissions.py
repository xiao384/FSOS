"""Execute the native ELF loader with real copied bytes and recorded page access."""
import pathlib
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]

SOURCE = r'''
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "paging.h"
int puts(const char*);
static void fail(const char* expression) { puts(expression); exit(1); }
#undef assert
#define assert(expression) ((expression) ? (void)0 : fail(#expression))
static uint8_t user_memory[128*4096] __attribute__((aligned(4096)));
#undef USER_SPACE_START
#undef USER_SPACE_END
#define USER_SPACE_START ((uint64_t)(uintptr_t)user_memory)
#define USER_SPACE_END (USER_SPACE_START + sizeof user_memory)
#define paging_is_user test_is_user
static int test_is_user(uint64_t v) { return v>=USER_SPACE_START && v<USER_SPACE_END; }
static uint64_t mapped_pa[128], mapped_flags[128];
static unsigned allocations, frees, map_calls, protect_calls;
static int map_budget=-1, protect_budget=-1;
static unsigned page_index(uint64_t v) {
    assert(test_is_user(v) && !(v&4095));
    return (unsigned)((v-USER_SPACE_START)/4096);
}
uint64_t pmm_alloc_frame(void) { return (uint64_t)(++allocations)*4096; }
void pmm_free_frame(uint64_t pa) { assert(pa && pa<=allocations*4096ULL); frees++; }
int paging_map_4k(uint64_t v,uint64_t p,uint64_t f) {
    map_calls++;
    if (!map_budget) return -1;
    if (map_budget>0) map_budget--;
    unsigned index=page_index(v);
    assert((f&(PG_USER|PG_RW|PG_NX|PG_OWNED))==(PG_USER|PG_RW|PG_NX|PG_OWNED));
    if (mapped_pa[index]) pmm_free_frame(mapped_pa[index]);
    mapped_pa[index]=p; mapped_flags[index]=f|PG_PRESENT;
    memset((void*)(uintptr_t)v,0,4096); // PMM's fresh frame is zeroed.
    return 0;
}
int paging_set_4k_flags(uint64_t v,uint64_t f) {
    protect_calls++;
    if (!protect_budget) return -13;
    if (protect_budget>0) protect_budget--;
    unsigned index=page_index(v);
    assert(mapped_pa[index] && (f&PG_PRESENT) && (f&PG_USER));
    assert(!(f&PG_RW) || (f&PG_NX));
    mapped_flags[index]=f|(mapped_flags[index]&PG_OWNED);
    return 0;
}
#include "elf.c"
static uint8_t image[2*1024*1024];
static elf64_ehdr_t* eh;
static elf64_phdr_t* ph;
static void prepare(unsigned segments) {
    memset(image,0,sizeof image);
    memset(user_memory,0xCC,sizeof user_memory);
    eh=(elf64_ehdr_t*)image;
    eh->e_ident[0]=0x7F; eh->e_ident[1]='E'; eh->e_ident[2]='L'; eh->e_ident[3]='F';
    eh->e_ident[4]=2; eh->e_ident[5]=1; eh->e_ident[6]=1;
    eh->e_type=ET_EXEC; eh->e_machine=EM_X86_64; eh->e_version=1;
    eh->e_phoff=sizeof(*eh); eh->e_phentsize=sizeof(*ph); eh->e_phnum=segments;
    eh->e_entry=USER_SPACE_START;
    ph=(elf64_phdr_t*)(image+eh->e_phoff);
}
static void segment(unsigned i,uint64_t at,uint64_t filesz,uint64_t memsz,uint32_t flags,uint8_t value) {
    ph[i].p_type=PT_LOAD; ph[i].p_flags=flags; ph[i].p_offset=0x1000+i*0x10000;
    ph[i].p_vaddr=USER_SPACE_START+at; ph[i].p_filesz=filesz; ph[i].p_memsz=memsz;
    ph[i].p_align=1;
    assert(ph[i].p_offset+filesz<=sizeof image);
    memset(image+ph[i].p_offset,value,(size_t)filesz);
}
static void access_is(unsigned index,int writable,int executable) {
    assert(mapped_pa[index]);
    assert((mapped_flags[index]&(PG_PRESENT|PG_USER|PG_OWNED))==(PG_PRESENT|PG_USER|PG_OWNED));
    assert(!!(mapped_flags[index]&PG_RW)==writable);
    assert(!(mapped_flags[index]&PG_NX)==executable);
}
static void long_text(void) {
    prepare(1); segment(0,0,24*4096-9,24*4096,5,0x5A);
    assert(elf_load(image,sizeof image)==eh->e_entry);
    assert(allocations==24 && protect_calls==24);
    for (unsigned i=0;i<24;i++) access_is(i,0,1);
    for (unsigned i=0;i<24*4096-9;i++) assert(user_memory[i]==0x5A);
    for (unsigned i=24*4096-9;i<24*4096;i++) assert(user_memory[i]==0);
}
static void many_segments(void) {
    prepare(20);
    for (unsigned i=0;i<20;i++) segment(i,i*4096,128,4096,i?4:5,(uint8_t)(i+1));
    assert(elf_load(image,sizeof image)==eh->e_entry);
    assert(allocations==20 && protect_calls==20);
    for (unsigned i=0;i<20;i++) {
        access_is(i,0,i==0);
        assert(user_memory[i*4096]==i+1);
        assert(user_memory[i*4096+128]==0);
    }
}
static void separate_permissions(void) {
    prepare(3);
    segment(0,0,33,4096,5,0x11);
    segment(1,4096,33,4096,4,0x22);
    segment(2,8192,33,4096,6,0x33);
    assert(elf_load(image,sizeof image)==eh->e_entry);
    access_is(0,0,1); access_is(1,0,0); access_is(2,1,0);
}
static void unordered_shared_pages(void) {
    prepare(5);
    // The two halves of page 2 are separated by unrelated headers, in reverse order.
    segment(0,8192+2048,100,500,6,0x55);
    segment(1,4096,100,400,4,0x44);
    segment(2,100,200,500,5,0x33);
    segment(3,8192+100,100,500,4,0x22);
    segment(4,900,200,400,4,0x11);
    eh->e_entry=USER_SPACE_START+100;
    assert(elf_load(image,sizeof image)==eh->e_entry);
    assert(allocations==3 && frees==0 && map_calls==3 && protect_calls==3);
    access_is(0,0,1); access_is(1,0,0); access_is(2,1,0);
    for (unsigned i=0;i<5;i++) {
        unsigned at=(unsigned)(ph[i].p_vaddr-USER_SPACE_START);
        for (unsigned j=0;j<ph[i].p_filesz;j++)
            assert(user_memory[at+j]==image[ph[i].p_offset+j]);
        for (unsigned j=(unsigned)ph[i].p_filesz;j<ph[i].p_memsz;j++)
            assert(user_memory[at+j]==0);
    }
    assert(user_memory[0]==0 && user_memory[800]==0 && user_memory[8192+1800]==0);
}
static void invalid_image(const char* kind) {
    prepare(2);
    segment(0,0,100,400,5,0xAA);
    segment(1,8192,100,400,6,0xBB);
    if (!strcmp(kind,"rwx")) ph[0].p_flags=7;
    else if (!strcmp(kind,"page-conflict")) ph[1].p_vaddr=USER_SPACE_START+900;
    else if (!strcmp(kind,"overlap")) { ph[1].p_vaddr=USER_SPACE_START+200; ph[1].p_flags=4; }
    else if (!strcmp(kind,"late-invalid")) ph[1].p_filesz=ph[1].p_memsz+1;
    else if (!strcmp(kind,"bad-entry")) eh->e_entry=ph[1].p_vaddr;
    else assert(0);
    assert(elf_validate(image,sizeof image)==-1);
    assert(elf_load(image,sizeof image)==0);
    assert(allocations==0 && map_calls==0 && protect_calls==0);
    for (unsigned i=0;i<sizeof user_memory;i++) assert(user_memory[i]==0xCC);
}
static void protect_failure(void) {
    prepare(1); segment(0,0,17,8192,5,0x11);
    protect_budget=1;
    assert(elf_load(image,sizeof image)==0);
    assert(protect_calls==2);
    // Caller discards the temporary address space; failure must not report an entry.
}
static void map_failure(void) {
    prepare(1); segment(0,0,17,4096,5,0x11);
    map_budget=0;
    assert(elf_load(image,sizeof image)==0);
    assert(allocations==1 && frees==1 && protect_calls==0);
}
static void empty_segment(void) {
    prepare(2); segment(0,0,17,4096,5,0x11);
    segment(1,0x5001,0,0,7,0);
    assert(elf_load(image,sizeof image)==eh->e_entry);
    assert(allocations==1 && protect_calls==1);
    assert(user_memory[0x5001]==0xCC);
}
int main(int argc,char** argv) {
    assert(argc==2);
    if (!strcmp(argv[1],"long")) long_text();
    else if (!strcmp(argv[1],"many")) many_segments();
    else if (!strcmp(argv[1],"permissions")) separate_permissions();
    else if (!strcmp(argv[1],"shared")) unordered_shared_pages();
    else if (!strcmp(argv[1],"protect-fail")) protect_failure();
    else if (!strcmp(argv[1],"map-fail")) map_failure();
    else if (!strcmp(argv[1],"empty")) empty_segment();
    else invalid_image(argv[1]);
    return 0;
}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class NativeElfPermissionTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory(prefix="fsos-native-elf-")
        cls.addClassCleanup(cls.temp.cleanup)
        path = pathlib.Path(cls.temp.name)
        (path / "test.c").write_text(SOURCE, encoding="utf-8")
        cls.executable = path / "test.exe"
        result = subprocess.run(
            [shutil.which("gcc"), "-std=c11", "-O2", "-Wall", "-Wextra",
             "-I", str(ROOT / "kernel/core"), str(path / "test.c"),
             "-o", str(cls.executable)], capture_output=True, text=True)
        if result.returncode:
            raise AssertionError(result.stderr)

    def run_case(self, name):
        result = subprocess.run([str(self.executable), name], capture_output=True,
                                text=True, timeout=10)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_all_24_text_pages_become_readonly_executable(self):
        self.run_case("long")

    def test_more_than_16_segments_have_final_permissions(self):
        self.run_case("many")

    def test_text_rodata_and_data_follow_elf_flags(self):
        self.run_case("permissions")

    def test_unsorted_nonadjacent_shared_pages_preserve_bytes_and_merge_access(self):
        self.run_case("shared")

    def test_rwx_segment_is_rejected_before_mapping(self):
        self.run_case("rwx")

    def test_page_level_write_execute_conflict_is_rejected_before_mapping(self):
        self.run_case("page-conflict")

    def test_overlapping_segment_bytes_are_rejected_before_mapping(self):
        self.run_case("overlap")

    def test_invalid_later_segment_does_not_modify_first_segment(self):
        self.run_case("late-invalid")

    def test_entry_must_be_inside_an_executable_segment(self):
        self.run_case("bad-entry")

    def test_permission_failure_cannot_return_successful_entry(self):
        self.run_case("protect-fail")

    def test_failed_mapping_releases_unpublished_frame(self):
        self.run_case("map-fail")

    def test_empty_unaligned_segment_does_not_allocate_a_page(self):
        self.run_case("empty")


if __name__ == "__main__":
    unittest.main()
