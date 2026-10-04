"""Exercise display preferences through Settings in a disposable QEMU snapshot."""
import argparse
import struct
import time
from verify_gui import DesktopVM


def geometry(width,height):
    large=height>=900
    taskbar=76 if large else 66  # Dock + bottom margin + work-area gap
    title=44 if large else 32
    topbar=28 if large else 24
    avail=height-taskbar
    w=min(width*90//100,880,width-40)
    h=min(avail*90//100,640,avail-48)
    x=(width-w)//2
    y=max((avail-h)//2,topbar+8)
    x,y,w,h=x+10,y+title+8,w-20,h-title-16
    row=32 if large else 28
    sidebar=min(w//3,160)
    return x,y,w,h,row,sidebar


def verify(image,output):
    vm=DesktopVM(image,output,allow_reboot=True)
    def key(k):
        vm.key(k)
        time.sleep(2)
    def click(x,y):
        # Let pointer invalidation finish before sampling the button edge in TCG.
        vm.move(x,y);time.sleep(.6)
        vm.button(True);time.sleep(.6)
        vm.button(False);time.sleep(.6)
    def reboot(expected,name):
        serial=vm.output/'serial.log'
        start=serial.stat().st_size
        vm.command('system_reset')
        deadline=time.monotonic()+25
        while time.monotonic()<deadline:
            time.sleep(.5)
            if b'FSOS_BOOT_OK' in serial.read_bytes()[start:]:
                time.sleep(2)
                actual=vm.capture(name)
                assert actual==expected,(name,expected,actual)
                print(name,actual,flush=True)
                return
        raise AssertionError('Desktop did not return after reboot')
    try:
        time.sleep(8)
        vm.capture('initial')
        table=vm.output/'modes.bin'
        vm.command('pmemsave',val=0x6500,size=258,filename=str(table))
        data=table.read_bytes()
        count=struct.unpack_from('<H',data,256)[0]
        assert 0<count<=32
        modes=sorted({struct.unpack_from('<HHHBB',data,i*8)[1:3] for i in range(count)})
        for target in ((800,600),(1024,768),(1280,720),(1920,1080)):
            assert target in modes,('Missing expected standard VGA mode',target)
            key('meta_l-i');key('tab');key('home')
            for _ in range(modes.index(target)):key('down')
            key('ret')
            vm.capture('saved-%dx%d'%target)
            reboot(target,'desktop-%dx%d'%target)
        # Reopening must retain the saved choice; mouse-only recovery button.
        key('meta_l-i');key('tab')
        vm.capture('display-1920x1080')
        x,y,w,h,row,sidebar=geometry(vm.width,vm.height)
        cx=x+sidebar+4;cw=w-sidebar-8
        click(cx+cw*3//4,y+h-2*row+6);time.sleep(2)
        vm.capture('safe-resolution-saved')
        reboot((640,480),'desktop-640x480')
        key('meta_l-i');key('tab')
        vm.capture('display-640x480')
        # Small-screen pagination via real mouse hit testing; then restore again.
        x,y,w,h,row,sidebar=geometry(vm.width,vm.height)
        cx=x+sidebar+4;cw=w-sidebar-8
        click(cx+cw*3//4,y+h-3*row+6);time.sleep(2)
        vm.capture('display-next-page')
        click(cx+cw*3//4,y+h-2*row+6);time.sleep(2)
        # System page requires a second explicit click to reboot.
        click(x+20,y+8+6*row+4);time.sleep(2)
        click(cx+40,y+3*row+6);time.sleep(2)
        vm.capture('restart-confirmation')
        before=(vm.output/'serial.log').read_bytes().count(b'FSOS_BOOT_OK')
        click(cx+40,y+3*row+6);time.sleep(8)
        assert (vm.output/'serial.log').read_bytes().count(b'FSOS_BOOT_OK')==before+1
        assert vm.capture('system-restarted')==(640,480)
        assert b'EXCEPTION' not in (vm.output/'serial.log').read_bytes()
        print('PASS: persisted sizes, Settings keyboard/mouse, recovery and system restart',flush=True)
    finally:
        vm.close()

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('image');p.add_argument('--output',default='build/display-verification')
    a=p.parse_args();verify(a.image,a.output)
