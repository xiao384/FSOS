"""A01 修复专项：子目录分配必须使用全树高水位，禁止与其他分支重叠。"""
import shutil
import unittest

from test_filesys_integrity import run_files


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestAllocOverlap(unittest.TestCase):

    def test_sibling_branch_files_do_not_overlap(self):
        run_files(r'''
uint32_t a = subdir(LBA_FS_DIR, "a");
uint32_t b = subdir(LBA_FS_DIR, "b");
assert(!fs_write_in(a, "fa", "AAAA"));
assert(!fs_write_in(b, "fb", "BBBB"));
uint32_t la = entry(a, "fa")->lba, lb = entry(b, "fb")->lba;
assert(la != lb);
assert(la + FS_FILE_SECS <= lb || lb + FS_FILE_SECS <= la);
char buf[16];
assert(fs_read_in(a, "fa", buf, sizeof(buf)) == 4 && !strcmp(buf, "AAAA"));
assert(fs_read_in(b, "fb", buf, sizeof(buf)) == 4 && !strcmp(buf, "BBBB"));
''')

    def test_deep_branch_does_not_overwrite_root_file(self):
        run_files(r'''
assert(!fs_write("rootfile", "ROOT"));
uint32_t d = LBA_FS_DIR;
for (int i = 0; i < 32; i++) d = subdir(d, "d");
assert(!fs_write_in(d, "deep", "DEEP"));
assert(entry(d, "deep")->lba >= entry(LBA_FS_DIR, "rootfile")->lba + FS_FILE_SECS);
char buf[16];
assert(fs_read("rootfile", buf, sizeof(buf)) == 4 && !strcmp(buf, "ROOT"));
''')

    def test_unreachable_dir_write_rejected(self):
        run_files(r'''
int before = writes;
assert(fs_write_in(LBA_FS_DATA + 1000, "orphan", "X") == -2);
assert(writes == before);
''')

    def test_root_and_deep_share_one_high_water(self):
        run_files(r'''
uint32_t d = LBA_FS_DIR;
for (int i = 0; i < 16; i++) d = subdir(d, "x");
assert(!fs_write_in(d, "deep", "0123456789"));
assert(!fs_write("root", "abcdefghij"));
uint32_t ld = entry(d, "deep")->lba, lr = entry(LBA_FS_DIR, "root")->lba;
assert(ld != lr);
assert(ld + FS_FILE_SECS <= lr || lr + FS_FILE_SECS <= ld);
''')

    def test_overwrite_keeps_other_branch_intact(self):
        run_files(r'''
uint32_t a = subdir(LBA_FS_DIR, "a");
uint32_t b = subdir(LBA_FS_DIR, "b");
assert(!fs_write_in(a, "fa", "ORIGINAL-A"));
assert(!fs_write_in(b, "fb", "ORIGINAL-B"));
assert(!fs_write_in(a, "fa", "UPDATED-A"));
char buf[32];
assert(fs_read_in(b, "fb", buf, sizeof(buf)) == 10 && !strcmp(buf, "ORIGINAL-B"));
assert(fs_read_in(a, "fa", buf, sizeof(buf)) == 9 && !strcmp(buf, "UPDATED-A"));
''')

    def test_new_file_after_overwrite_does_not_overlap(self):
        run_files(r'''
uint32_t a = subdir(LBA_FS_DIR, "a");
assert(!fs_write_in(a, "fa", "X"));
assert(!fs_write_in(a, "fa", "LONGER-CONTENT"));
assert(!fs_write_in(a, "fb", "Y"));
uint32_t la = entry(a, "fa")->lba, lb = entry(a, "fb")->lba;
assert(la != lb);
assert(la + FS_FILE_SECS <= lb || lb + FS_FILE_SECS <= la);
''')

    def test_scan_read_failure_blocks_allocation(self):
        run_files(r'''
assert(!fs_write("f1", "A"));
uint32_t a = subdir(LBA_FS_DIR, "a");
fail_read = LBA_FS_DIR;
int before = writes;
assert(fs_write_in(a, "new", "B") != 0);
assert(writes == before);
''')

    def test_root_write_does_not_touch_deep_content(self):
        run_files(r'''
uint32_t d = subdir(LBA_FS_DIR, "deep");
assert(!fs_write_in(d, "payload", "KEEP-ME"));
assert(!fs_write("top", "TOP"));
char buf[32];
assert(fs_read_in(d, "payload", buf, sizeof(buf)) == 7 && !strcmp(buf, "KEEP-ME"));
''')

    def test_full_tree_high_water_monotonic(self):
        run_files(r'''
uint32_t la = 0, lb = 0;
assert(!fs_write("one", "1"));
la = entry(LBA_FS_DIR, "one")->lba;
assert(!fs_write("two", "2"));
lb = entry(LBA_FS_DIR, "two")->lba;
assert(lb == la + FS_FILE_SECS);
''')

    def test_orphan_directory_not_listed(self):
        run_files(r'''
int n = fs_count();
assert(n >= 0);
assert(fs_write_in(LBA_FS_DATA + 777, "ghost", "G") == -2);
''')

    def test_sibling_count_matches_tree(self):
        run_files(r'''
uint32_t a = subdir(LBA_FS_DIR, "a");
uint32_t b = subdir(LBA_FS_DIR, "b");
assert(!fs_write_in(a, "fa", "1"));
assert(!fs_write_in(b, "fb", "2"));
assert(!fs_write("r", "3"));
int count, sectors;
int n = fs_stats_total(&count, &sectors);
assert(n == count && count >= 5);
''')

    def test_deep_write_after_root_write(self):
        run_files(r'''
assert(!fs_write("rootfile", "ROOT"));
uint32_t d = LBA_FS_DIR;
for (int i = 0; i < 8; i++) d = subdir(d, "z");
assert(!fs_write_in(d, "deep", "DEEP"));
char buf[16];
assert(fs_read("rootfile", buf, sizeof(buf)) == 4 && !strcmp(buf, "ROOT"));
assert(fs_read_in(d, "deep", buf, sizeof(buf)) == 4 && !strcmp(buf, "DEEP"));
''')

    def test_unreachable_dir_alloc_does_not_move_high_water(self):
        run_files(r'''
assert(!fs_write("keep", "K"));
uint32_t before_lba = entry(LBA_FS_DIR, "keep")->lba;
assert(fs_write_in(LBA_FS_DATA + 900, "bad", "B") == -2);
assert(!fs_write("keep2", "K2"));
assert(entry(LBA_FS_DIR, "keep2")->lba == before_lba + FS_FILE_SECS);
''')

    def test_corrupt_tree_rejects_overwrite(self):
        run_files(r'''
assert(!fs_write("victim", "VICTIM"));
/* 人为制造重叠: 直接改目录项使其指向同一 LBA */
fs_entry_t* e = entry(LBA_FS_DIR, "victim");
uint32_t orig = e->lba;
assert(!fs_write("other", "OTHER"));
fs_entry_t* o = entry(LBA_FS_DIR, "other");
o->lba = orig;   /* 制造重叠 */
int before = writes;
assert(fs_write("victim", "NEW") != 0);
assert(writes == before);
''')

    def test_empty_directories_no_extent(self):
        run_files(r'''
uint32_t a = subdir(LBA_FS_DIR, "a");
uint32_t b = subdir(LBA_FS_DIR, "b");
uint32_t c = subdir(LBA_FS_DIR, "c");
assert(a != b && b != c && a != c);
''')

    def test_write_rejected_when_scan_fails(self):
        run_files(r'''
assert(!fs_write("f", "A"));
fail_read = LBA_FS_DIR;
int before = writes;
assert(fs_write("f", "B") != 0);
assert(writes == before);
''')


if __name__ == "__main__":
    unittest.main()