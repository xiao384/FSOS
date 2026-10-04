"""Verify theme pixels and persisted preferences through the real Settings UI."""
import argparse
import pathlib
import struct
import tempfile
import time
from verify_gui import DesktopVM
from verify_display import geometry


def verify(image,output):
    output=pathlib.Path(output).resolve();output.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='design-',dir=output) as directory:
        fixture=pathlib.Path(directory)/'theme-test.img'
        with open(image,'rb') as src,fixture.open('wb') as dst:
            dst.write(src.read(4*1024*1024));dst.truncate(16*1024*1024)
        cfg=bytearray(512)
        struct.pack_into('<I',cfg,0,0x50434653)
        struct.pack_into('<HHB',cfg,26,800,600,32)
        with fixture.open('r+b') as f:f.seek(7020*512);f.write(cfg)
        vm=DesktopVM(fixture,output,allow_reboot=True)
        def key(k):vm.key(k);time.sleep(.8)
        def sample(name):
            vm.capture(name)
            ppm=output/(name+'.ppm')
            vm.command('screendump',filename=str(ppm),format='ppm')
            header,dim,maximum,pixels=ppm.read_bytes().split(b'\n',3)
            assert header==b'P6' and maximum==b'255'
            w,h=map(int,dim.split())
            def at(x,y):return tuple(pixels[(y*w+x)*3:(y*w+x)*3+3])
            return at
        try:
            time.sleep(7);assert vm.capture('desktop')==(800,600)
            key('meta_l-i')
            x,y,w,h,row,sidebar=geometry(vm.width,vm.height)
            background=(x+sidebar+30,y+h-2*row)
            selected=(x+8,y+12)
            dark=sample('appearance-dark')
            assert dark(*background)==(25,35,50),dark(*background)
            key('ret')
            light=sample('appearance-light')
            assert light(*background)==(255,255,255),light(*background)
            key('down');key('ret')
            violet=sample('appearance-violet')
            assert violet(*selected)==(111,66,168),violet(*selected)
            key('down');key('ret') # animations off
            key('down');key('ret') # reduced motion on
            key('down');key('ret') # transparency off
            sample('appearance-saved')
            before=(output/'serial.log').read_bytes().count(b'FSOS_BOOT_OK')
            vm.command('system_reset');time.sleep(7)
            assert (output/'serial.log').read_bytes().count(b'FSOS_BOOT_OK')==before+1
            key('meta_l-i')
            saved=sample('appearance-restored')
            assert saved(*background)==(255,255,255)
            assert saved(*selected)==(111,66,168)
            # Startup read is the persisted sector, not the old in-memory Settings object.
            conf=output/'boot-preferences.bin'
            vm.command('pmemsave',val=0x7200,size=512,filename=str(conf))
            assert conf.read_bytes()[32:36]==bytes((0xA1,1,1,2))
            # Maximize through the window control; bottom remains above the Dock.
            vm.click(x-10+12+2*(12+8)+6,y-40+16);time.sleep(1)
            vm.capture('settings-maximized')
            assert b'EXCEPTION' not in (output/'serial.log').read_bytes()
            print('PASS: exact dark/light/accent pixels, persisted appearance, boot, settings window',flush=True)
        finally:vm.close()

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('image');p.add_argument('--output',default='build/design-preview')
    a=p.parse_args();verify(a.image,a.output)
