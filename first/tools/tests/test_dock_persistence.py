"""Dock persistence preserves existing sector fields and rolls back on failure."""
import shutil
import unittest
from test_gui_framework import run_c


@unittest.skipUnless(shutil.which('gcc'), 'native GCC required')
class DockPersistenceTests(unittest.TestCase):
    def test_order_validation_failed_write_and_restart(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "sysconf.c"
static uint8_t disk[512];static int fail,writes;
int ata_read_sectors(uint32_t l,uint8_t n,void*p){assert(l==LBA_SYSCONF&&n==1);memcpy(p,disk,512);return 0;}
int ata_write_sectors(uint32_t l,uint8_t n,const void*p){assert(l==LBA_SYSCONF&&n==1);writes++;if(fail)return -1;memcpy(disk,p,512);return 0;}
int main(void){
    sysconf_load();assert(sizeof(g_cfg)==512);
    assert(sysconf_save_disp(1920,1080,32)==0);assert(sysconf_save_ui(1,2,7)==0);
    uint8_t order[]={6,10,8,5};assert(sysconf_save_dock(order,4)==0);
    assert(disk[36]==0xD1&&disk[37]==4&&!memcmp(disk+38,order,4));
    uint8_t before[512];memcpy(before,disk,512);
    fail=1;assert(sysconf_save_dock(order+1,3)<0);assert(!memcmp(&g_cfg,before,512));
    fail=0;int w=writes;uint8_t duplicate[]={1,1},invalid[]={16};
    assert(sysconf_save_dock(duplicate,2)<0&&sysconf_save_dock(invalid,1)<0);
    assert(sysconf_save_dock(0,1)<0&&sysconf_save_dock(order,17)<0&&writes==w);
    memset(&g_cfg,0,sizeof(g_cfg));g_loaded=0;sysconf_load();
    assert(g_cfg.dock_count==4&&!memcmp(g_cfg.dock_apps,order,4));
    assert(g_cfg.disp_w==1920&&g_cfg.disp_h==1080&&g_cfg.ui_mode==1&&g_cfg.ui_accent==2);
    assert(sysconf_save_dock(0,0)==0&&g_cfg.dock_count==0&&g_cfg.dock_version==0xD1);
    return 0;
}
''', [])


if __name__ == '__main__':
    unittest.main()
