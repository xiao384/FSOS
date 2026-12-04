"""Exercise the real filesystem and file-manager paste against a memory disk."""
import shutil
import unittest

from test_gui_framework import ROOT, run_c


ADAPTER = r'''
#include <assert.h>
#include <string.h>
#include <stdio.h>
#include "filesys.c"
static unsigned char disk[(LBA_FS_DATA + FS_DATA_SECS) * 512];
static uint32_t fail_read, fail_write, corrupt_write;
static int writes, reads;
int ata_read_sectors(uint32_t lba, uint8_t count, void* dst) {
    assert(count && (size_t)lba + count <= sizeof(disk) / 512);
    assert(++reads < 1000000);
    if (lba == fail_read) return -1;
    memcpy(dst, disk + (size_t)lba * 512, (size_t)count * 512);
    return 0;
}
int ata_write_sectors(uint32_t lba, uint8_t count, const void* src) {
    assert(count && (size_t)lba + count <= sizeof(disk) / 512);
    writes++;
    if (lba == fail_write) return -1;
    memcpy(disk + (size_t)lba * 512, src, (size_t)count * 512);
    if (lba == corrupt_write) disk[(size_t)lba * 512 + 40] ^= 0x40;
    return 0;
}
static void reset_disk(void) {
    memset(disk, 0, sizeof(disk));
    fail_read = fail_write = corrupt_write = UINT32_MAX;
    writes = reads = 0;
    fs_init();
}
static fs_entry_t* entries(uint32_t dir) {
    return (fs_entry_t*)(disk + (size_t)dir * 512);
}
static fs_entry_t* entry(uint32_t dir, const char* name) {
    return find_in(entries(dir), name);
}
static uint32_t subdir(uint32_t dir, const char* name) {
    assert(fs_mkdir(dir, name) == 0);
    uint32_t sub = fs_subdir_lba(dir, name);
    assert(sub);
    return sub;
}
static void same_raw(uint32_t dir1, const char* name1, uint32_t dir2, const char* name2) {
    fs_entry_t *a = entry(dir1, name1), *b = entry(dir2, name2);
    assert(a && b && a->lba != b->lba && a->nsec == b->nsec && a->type == b->type);
    int sectors = a->nsec ? a->nsec : 1;
    assert(!memcmp(disk + (size_t)a->lba * 512, disk + (size_t)b->lba * 512, sectors * 512));
}
'''


def run_files(body, filemanager=False):
    source = ADAPTER
    if filemanager:
        fm = (ROOT / "user/filemgr.c").read_text(encoding="utf-8")
        source += r'''
static uint32_t g_fm_clip_dir;
static char g_fm_clip_name[FS_NAME_SZ], g_fm_msg[128];
static int g_fm_clip_is_move, g_fm_clip_valid, refreshed;
static void set_msg(const char* msg) { strcpy(g_fm_msg, msg); }
static void fm_refresh(void) { refreshed++; }
'''
        source += fm[fm.index("static void fm_clip_set("):fm.index("// ==================== 模块 12")]
        source += fm[fm.index("static int fm_op_paste("):fm.index("// ==================== 模块 4:")]
    run_c(source + "\nint main(void) {\nreset_disk();\n" + body + "\nreturn 0;\n}\n", [])


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestFilesystemIntegrity(unittest.TestCase):
    def test_deep_directory_files_never_share_extents(self):
        run_files(r'''
uint32_t dir = LBA_FS_DIR;
for (int depth = 0; depth < 128; depth++) dir = subdir(dir, "nested");
assert(!fs_write_in(dir, "first", "FIRST"));
assert(!fs_write_in(dir, "second", "SECOND"));
assert(!fs_write("root", "ROOT"));
char data[32];
assert(fs_read_in(dir, "first", data, sizeof(data)) == 5 && !strcmp(data, "FIRST"));
assert(fs_read_in(dir, "second", data, sizeof(data)) == 6 && !strcmp(data, "SECOND"));
assert(entry(dir, "first")->lba + FS_FILE_SECS <= entry(dir, "second")->lba);
assert(entry(dir, "second")->lba + FS_FILE_SECS <= entry(LBA_FS_DIR, "root")->lba);
int count, sectors;
assert(fs_stats_total(&count, &sectors) == 131);
assert(count == 131 && sectors == 128 * FS_DIR_SECS + 3);
''')

    def test_cycle_and_shared_subdirectory_are_rejected_without_writes(self):
        run_files(r'''
uint32_t a = subdir(LBA_FS_DIR, "a"), b = subdir(a, "b");
entries(b)[0] = *entry(LBA_FS_DIR, "a");
int before = writes;
assert(fs_write("new", "X") == -2 && writes == before);
assert(fs_mkdir(LBA_FS_DIR, "new") == -2 && writes == before);
reset_disk(); a = subdir(LBA_FS_DIR, "a");
entries(LBA_FS_DIR)[1] = entries(LBA_FS_DIR)[0];
strcpy(entries(LBA_FS_DIR)[1].name, "alias");
before = writes;
assert(fs_write_bin("new", "x", 1) == -2 && writes == before);
''')

    def test_existing_file_overlap_is_rejected(self):
        run_files(r'''
assert(!fs_write("a", "A") && !fs_write("b", "B"));
entry(LBA_FS_DIR, "b")->lba = entry(LBA_FS_DIR, "a")->lba + 1;
int before = writes;
assert(fs_write("new", "X") == -2 && writes == before);
''')

    def test_bad_metadata_and_overflow_never_reach_io(self):
        run_files(r'''
for (int bad = 0; bad < 7; bad++) {
    reset_disk(); assert(!fs_write("a", "A"));
    fs_entry_t* a = entry(LBA_FS_DIR, "a");
    if (bad == 0) a->lba = UINT32_MAX - 1;
    if (bad == 1) a->lba = LBA_FS_DATA - 1;
    if (bad == 2) a->lba = LBA_FS_DATA + FS_DATA_SECS - FS_FILE_SECS + 1;
    if (bad == 3) a->type = 7;
    if (bad == 4) a->nsec = FS_FILE_SECS + 1;
    if (bad == 5) memset(a->name, 'z', sizeof(a->name));
    if (bad == 6) a->name[0] = 0;
    int before = writes;
    assert(fs_write("new", "X") == -2 && writes == before);
}
assert(fs_write_in(UINT32_MAX, "x", "x") == -2);
''')

    def test_last_extent_fits_and_one_sector_overflow_fails(self):
        run_files(r'''
assert(!fs_write("a", "A"));
entry(LBA_FS_DIR, "a")->lba = LBA_FS_DATA + FS_DATA_SECS - 2 * FS_FILE_SECS;
assert(!fs_write("last", "LAST"));
assert(entry(LBA_FS_DIR, "last")->lba + FS_FILE_SECS == LBA_FS_DATA + FS_DATA_SECS);
int before = writes;
assert(fs_write("full", "X") == -4 && writes == before);
''')

    def test_scan_read_failure_and_orphan_directory_fail_closed(self):
        run_files(r'''
uint32_t a = subdir(LBA_FS_DIR, "a"), b = subdir(a, "b");
fail_read = b;
int before = writes;
assert(fs_write("new", "X") == -2 && writes == before);
fail_read = LBA_FS_DIR;
assert(fs_write("new", "X") == -2 && writes == before);
fail_read = UINT32_MAX;
assert(fs_write_in(LBA_FS_DATA + 1000, "orphan", "X") == -2 && writes == before);
''')

    def test_directory_write_failures_propagate(self):
        run_files(r'''
assert(!fs_write("kept", "KEEP"));
fail_write = LBA_FS_DIR;
assert(fs_write("new", "X") == -2 && !entry(LBA_FS_DIR, "new"));
assert(fs_write_bin("newbin", "X", 1) == -2 && !entry(LBA_FS_DIR, "newbin"));
assert(fs_mkdir(LBA_FS_DIR, "newdir") == -2 && !entry(LBA_FS_DIR, "newdir"));
assert(fs_remove("kept") == -2 && entry(LBA_FS_DIR, "kept"));
assert(fs_rename("kept", "lost") == -2 && entry(LBA_FS_DIR, "kept"));
fail_write = UINT32_MAX;
uint32_t dir = subdir(LBA_FS_DIR, "empty"); (void)dir;
fail_write = LBA_FS_DIR;
assert(fs_rmdir(LBA_FS_DIR, "empty") == -2 && entry(LBA_FS_DIR, "empty"));
''')

    def test_binary_copy_preserves_nul_signed_prefix_and_exact_boundaries(self):
        run_files(r'''
uint32_t dest = subdir(LBA_FS_DIR, "dest");
static char data[FS_MAX_SIZE], readback[FS_MAX_SIZE];
int lengths[] = {0, 8, 128, 255, 508, 512, FS_MAX_SIZE - 4};
for (unsigned n = 0; n < sizeof(lengths)/sizeof(lengths[0]); n++) {
    int len = lengths[n];
    for (int i = 0; i < len; i++) data[i] = (char)(i * 37);
    assert(!fs_write_bin("source", data, len));
    assert(!fs_copy_in(LBA_FS_DIR, "source", dest, "copy"));
    same_raw(LBA_FS_DIR, "source", dest, "copy");
    assert(fs_size_in(dest, "copy") == len);
    assert(fs_read_bin_in(dest, "copy", readback, sizeof(readback)) == len);
    assert(!memcmp(data, readback, len));
    assert(!fs_remove_in(dest, "copy"));
}
assert(fs_write_bin("too-big", data, FS_MAX_SIZE - 3) == -1);
''')

    def test_copy_preserves_full_text_and_legacy_zero_sector_file(self):
        run_files(r'''
uint32_t dest = subdir(LBA_FS_DIR, "dest");
static char data[FS_MAX_SIZE + 1];
memset(data, 'T', FS_MAX_SIZE); data[FS_MAX_SIZE] = 0;
assert(!fs_write("text", data));
assert(!fs_copy_in(LBA_FS_DIR, "text", dest, "text"));
same_raw(LBA_FS_DIR, "text", dest, "text");
assert(fs_size_in(dest, "text") == FS_MAX_SIZE);
assert(!fs_write("legacy", "legacy")); entry(LBA_FS_DIR, "legacy")->nsec = 0;
assert(!fs_copy_in(LBA_FS_DIR, "legacy", dest, "legacy"));
same_raw(LBA_FS_DIR, "legacy", dest, "legacy");
''')

    def test_copy_rejects_existing_destination_and_directory(self):
        run_files(r'''
uint32_t dest = subdir(LBA_FS_DIR, "dest");
assert(!fs_write("source", "SOURCE"));
assert(!fs_write_in(dest, "source", "EXISTING"));
int before = writes;
assert(fs_copy_in(LBA_FS_DIR, "source", dest, "source") == -3 && writes == before);
assert(fs_copy_in(LBA_FS_DIR, "dest", dest, "directory") == -1 && writes == before);
char data[32];
assert(fs_read_in(dest, "source", data, sizeof(data)) == 8 && !strcmp(data, "EXISTING"));
''')

    def test_copy_read_write_and_verification_failures_keep_source(self):
        run_files(r'''
for (int fail = 0; fail < 6; fail++) {
    reset_disk();
    uint32_t dest = subdir(LBA_FS_DIR, "dest");
    assert(!fs_write_bin("source", "A\0BC\0D", 6));
    uint32_t source = entry(LBA_FS_DIR, "source")->lba;
    uint32_t target = source + FS_FILE_SECS;
    if (fail == 0) fail_read = source;
    if (fail == 1) fail_write = target;
    if (fail == 2) fail_read = target;
    if (fail == 3) corrupt_write = target;
    if (fail == 4) fail_write = dest;
    if (fail == 5) corrupt_write = dest;
    assert(fs_copy_in(LBA_FS_DIR, "source", dest, "copy") == -2);
    fail_read = UINT32_MAX;
    char data[16];
    assert(fs_read_bin("source", data, sizeof(data)) == 6 && !memcmp(data, "A\0BC\0D", 6));
    if (fail < 5) assert(!entry(dest, "copy"));
}
''')

    def test_filemanager_move_keeps_binary_content(self):
        run_files(r'''
uint32_t dest = subdir(LBA_FS_DIR, "dest");
const char data[] = {0x7f, 'E', 'L', 'F', 0, 1, 2, 3};
assert(!fs_write_bin("app.elf", data, sizeof(data)));
fm_clip_set(LBA_FS_DIR, "app.elf", 1);
assert(!fm_op_paste(dest) && !g_fm_clip_valid && refreshed == 1);
assert(!entry(LBA_FS_DIR, "app.elf"));
char result[32];
assert(fs_read_bin_in(dest, "app.elf", result, sizeof(result)) == sizeof(data));
assert(!memcmp(data, result, sizeof(data)) && !strcmp(g_fm_msg, "已移动"));
''', filemanager=True)

    def test_filemanager_failed_copy_or_delete_never_reports_moved(self):
        run_files(r'''
uint32_t dest = subdir(LBA_FS_DIR, "dest");
assert(!fs_write_bin("app.elf", "A\0B", 3));
fm_clip_set(LBA_FS_DIR, "app.elf", 1);
fail_write = dest;
assert(fm_op_paste(dest) < 0 && g_fm_clip_valid && entry(LBA_FS_DIR, "app.elf"));
assert(!entry(dest, "app.elf") && strcmp(g_fm_msg, "已移动"));
fail_write = LBA_FS_DIR;
assert(fm_op_paste(dest) < 0 && g_fm_clip_valid && entry(LBA_FS_DIR, "app.elf"));
same_raw(LBA_FS_DIR, "app.elf", dest, "app.elf");
assert(!strcmp(g_fm_msg, "已复制，但删除源文件失败"));
''', filemanager=True)


if __name__ == "__main__":
    unittest.main()
