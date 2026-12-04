"""Run the real mouse decoder and GUI event pump with a fake VMware port."""
import pathlib
import re
import shutil
import unittest

from test_gui_framework import run_c

ROOT = pathlib.Path(__file__).resolve().parents[2]
MOUSE = (ROOT / 'kernel/drivers/mouse.c').read_text(encoding='utf-8')
MOUSE, replaced = re.subn(
    r'static inline uint32_t vmware_call\(.*?\n\}',
    'static inline uint32_t vmware_call(uint32_t cmd,uint32_t arg,uint32_t* out){return fake_vmware_call(cmd,arg,out);}',
    MOUSE, count=1, flags=re.S)
assert replaced == 1
MOUSE, replaced = re.subn(
    r'__asm__ volatile \("inl %%dx, %%eax\\n"\s*: "\+a"\(a\), "\+b"\(b\), "\+c"\(c\), "\+d"\(d\)\);',
    'fake_vmware_data(&a,&b,&c,&d);', MOUSE, count=1)
assert replaced == 1
EVENTS = (ROOT / 'user/event_queue.c').read_text(encoding='utf-8')

ADAPTER = r'''
#include <assert.h>
#include <stdint.h>
#define IO_H
static inline uint8_t inb(uint16_t port){(void)port;return 0x20;}
static inline void outb(uint16_t port,uint8_t value){(void)port;(void)value;}
static uint32_t fake_vmware_call(uint32_t cmd,uint32_t arg,uint32_t* out);
static void fake_vmware_data(uint32_t*a,uint32_t*b,uint32_t*c,uint32_t*d);
''' + MOUSE + '\n' + EVENTS + r'''
static uint32_t now=42;
uint32_t get_ticks(void){return now;}
int gfx_width(void){return 1920;}
int gfx_height(void){return 1080;}
int gfx_is_lfb(void){return 1;}
void kb_dispatch_byte(uint8_t b){(void)b;}
void irq_enable(uint8_t irq){(void)irq;}
void irq_register(uint8_t irq,void (*handler)(void)){(void)irq;(void)handler;}
static int next_key;
int kb_poll(void){int k=next_key;next_key=0;return k;}
int kb_mods(void){return 0;}
void kb_set_event_mods(int mods){assert(mods==0);}
static uint32_t hardware[128][4];static int hw_read,hw_write;
static uint32_t fake_vmware_call(uint32_t cmd,uint32_t arg,uint32_t*out){
    (void)arg;(void)out;assert(cmd==VMCMD_ABSP_STATUS);return (hw_write-hw_read)*4;
}
static void fake_vmware_data(uint32_t*a,uint32_t*b,uint32_t*c,uint32_t*d){
    assert(hw_read<hw_write);*a=hardware[hw_read][0];*b=hardware[hw_read][1];
    *c=hardware[hw_read][2];*d=hardware[hw_read][3];hw_read++;
}
static void hardware_packet(uint32_t button,uint32_t x,uint32_t y,uint32_t wheel){
    assert(hw_write<128);hardware[hw_write][0]=button;hardware[hw_write][1]=x;
    hardware[hw_write][2]=y;hardware[hw_write][3]=wheel;hw_write++;
}
static void ps2_packet(uint8_t flags,uint8_t dx,uint8_t dy){mouse_feed(flags);mouse_feed(dx);mouse_feed(dy);}
static int take_click(gui_event_t* out){
    while(event_queue_pop(out))if(out->type==EV_MOUSE_LEFT||out->type==EV_MOUSE_RIGHT)return 1;
    return 0;
}
'''


@unittest.skipUnless(shutil.which('gcc'), 'native GCC required')
class TestMousePressQueue(unittest.TestCase):
    def test_absolute_press_release_same_poll_keeps_both_positions(self):
        run_c(ADAPTER + r'''
int main(void){
    g_abs=1;event_queue_init();
    hardware_packet(VMM_BTN_LEFT,32768,32768,0xffff);
    hardware_packet(0,50000,50000,0);
    hardware_packet(VMM_BTN_RIGHT,65535,0,0);
    hardware_packet(0,0,65535,0);
    mouse_state_t state;mouse_get(&state);assert(!state.left&&!state.right&&state.wheel==1);
    assert(state.x==0&&state.y==1079);mouse_get(&state);assert(state.wheel==0);
    event_queue_poll_from_drivers();gui_event_t ev;
    assert(take_click(&ev)&&ev.type==EV_MOUSE_LEFT&&ev.x==959&&ev.y==539&&ev.timestamp==42);
    assert(take_click(&ev)&&ev.type==EV_MOUSE_RIGHT&&ev.x==1919&&ev.y==0);
    assert(!take_click(&ev));event_queue_poll_from_drivers();assert(!take_click(&ev));
    return 0;
}
''', [])

    def test_ps2_short_click_survives_two_state_reads_without_duplicates(self):
        run_c(ADAPTER + r'''
int main(void){
    g_x=100;g_y=50;event_queue_init();
    ps2_packet(0x09,10,0);ps2_packet(0x09,3,0);ps2_packet(0x08,20,0);
    mouse_state_t state;mouse_get(&state);mouse_get(&state);assert(!state.left&&state.x==133);
    event_queue_poll_from_drivers();gui_event_t ev;
    assert(take_click(&ev)&&ev.type==EV_MOUSE_LEFT&&ev.x==110&&ev.y==50);
    assert(!take_click(&ev));event_queue_poll_from_drivers();assert(!take_click(&ev));
    ps2_packet(0x09,0,0);ps2_packet(0x08,0,0);event_queue_poll_from_drivers();
    assert(take_click(&ev)&&ev.x==133);assert(!take_click(&ev));return 0;
}
''', [])

    def test_simultaneous_buttons_and_absolute_mode_ignore_ps2_noise(self):
        run_c(ADAPTER + r'''
int main(void){
    g_abs=1;event_queue_init();ps2_packet(0x09,10,0);assert(!g_btn);
    hardware_packet(VMM_BTN_LEFT|VMM_BTN_RIGHT,65535,65535,0);
    hardware_packet(0,65535,65535,0);event_queue_poll_from_drivers();gui_event_t ev;
    assert(take_click(&ev)&&ev.type==EV_MOUSE_LEFT&&ev.x==1919&&ev.y==1079);
    assert(take_click(&ev)&&ev.type==EV_MOUSE_RIGHT&&ev.x==1919&&ev.y==1079);
    assert(!take_click(&ev));return 0;
}
''', [])

    def test_held_drag_state_and_original_press_position_are_independent(self):
        run_c(ADAPTER + r'''
int main(void){
    event_queue_init();ps2_packet(0x09,10,0);ps2_packet(0x09,20,0);
    mouse_state_t state;mouse_get(&state);assert(state.left&&state.x==30&&state.dx==30);
    event_queue_poll_from_drivers();gui_event_t ev;
    assert(take_click(&ev)&&ev.x==10);assert(!take_click(&ev));
    ps2_packet(0x09,10,0);mouse_get(&state);assert(state.left&&state.x==40);
    event_queue_poll_from_drivers();assert(!take_click(&ev));
    ps2_packet(0x08,0,0);mouse_get(&state);assert(!state.left);
    event_queue_poll_from_drivers();assert(!take_click(&ev));return 0;
}
''', [])

    def test_sync_discards_only_earlier_presses_and_keyboard_still_arrives(self):
        run_c(ADAPTER + r'''
int main(void){
    g_abs=1;hardware_packet(VMM_BTN_LEFT,0,0,0);hardware_packet(0,0,0,0);
    event_queue_init();event_queue_poll_from_drivers();gui_event_t ev;assert(!take_click(&ev));
    hardware_packet(VMM_BTN_RIGHT,0,0,0);hardware_packet(0,0,0,0);event_queue_sync_mouse();
    hardware_packet(VMM_BTN_LEFT,65535,0,0);hardware_packet(0,65535,0,0);next_key='x';
    event_queue_poll_from_drivers();int clicks=0,keys=0;
    while(event_queue_pop(&ev)){
        if(ev.type==EV_MOUSE_LEFT){clicks++;assert(ev.x==1919);}
        if(ev.type==EV_MOUSE_RIGHT)assert(0);
        if(ev.type==EV_KEY){keys++;assert(ev.key=='x');}
    }
    assert(clicks==1&&keys==1);return 0;
}
''', [])

    def test_bounded_queue_preserves_unread_records_and_recovers_after_overflow(self):
        run_c(ADAPTER + r'''
int main(void){
    mouse_press_t press;
    for(int i=0;i<MOUSE_PRESS_CAPACITY+10;i++){g_x=i;mouse_buttons(1);mouse_buttons(0);}
    for(int i=0;i<MOUSE_PRESS_CAPACITY;i++){assert(mouse_take_press(&press));assert(press.x==i&&press.buttons==1);}
    assert(!mouse_take_press(&press));g_x=300;mouse_buttons(2);mouse_buttons(0);
    assert(mouse_take_press(&press)&&press.x==300&&press.buttons==2);assert(!mouse_take_press(&press));
    g_press_read=g_press_write=0xfffffff0u;
    for(int i=0;i<40;i++){g_x=i;mouse_buttons(1);mouse_buttons(0);}
    for(int i=0;i<40;i++){assert(mouse_take_press(&press)&&press.x==i);}
    assert(!mouse_take_press(&press));return 0;
}
''', [])
