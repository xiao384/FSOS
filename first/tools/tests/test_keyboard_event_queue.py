"""Exercise the real keyboard decoder through the queued desktop dispatcher."""
import shutil
import unittest

from test_gui_framework import run_c


ADAPTER = r'''
#include <assert.h>
#include <stdint.h>
#define IO_H
static uint8_t inb(uint16_t p){(void)p;return 0;}
static void outb(uint16_t p,uint8_t v){(void)p;(void)v;}
#include "kernel/drivers/kb.c"
#include "user/event_queue.c"
static int pending_press;
uint64_t g_idle_ticks;
void ps2_drain_all(void){}
void irq_register(uint8_t irq,void (*handler)(void)){(void)irq;(void)handler;}
void irq_enable(uint8_t irq){(void)irq;}
uint32_t get_ticks(void){return 1;}
void mouse_get(mouse_state_t*m){*m=(mouse_state_t){0};}
void mouse_clear_presses(void){pending_press=0;}
int mouse_take_press(mouse_press_t*p){
    if(!pending_press)return 0;
    pending_press=0;*p=(mouse_press_t){0};p->buttons=3;return 1;
}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class KeyboardEventQueueTests(unittest.TestCase):
    def test_mixed_shortcuts_keep_their_own_modifiers_during_dispatch(self):
        run_c(ADAPTER + r'''
static int at;
static const int expected_keys[]={KEY_F4,'a',KEY_TAB,3,'a'};
static const int expected_mods[]={KB_MOD_ALT,0,KB_MOD_SHIFT,KB_MOD_CTRL,0};
static int handler(const gui_event_t*e){
    assert(e->type==EV_KEY&&at<5&&e->key==expected_keys[at]);
    assert(e->mods==expected_mods[at]&&kb_mods()==expected_mods[at]);
    at++;return 1;
}
int main(void){
    event_queue_init();event_queue_register_handler(PRIO_KEYBOARD,handler);
    kb_dispatch_byte(0x38);kb_dispatch_byte(0x3e);kb_dispatch_byte(0xb8);
    kb_dispatch_byte(0x1e);
    kb_dispatch_byte(0x2a);kb_dispatch_byte(0x0f);kb_dispatch_byte(0xaa);
    kb_dispatch_byte(0x1d);kb_dispatch_byte(0x2e);kb_dispatch_byte(0x9d);
    kb_dispatch_byte(0x1e);
    assert(event_queue_poll_from_drivers()==5&&kb_mods()==0);
    event_queue_dispatch();assert(at==5&&!event_queue_count());return 0;
}
''', [])

    def test_full_keyboard_burst_and_mouse_edges_are_delivered_without_loss(self):
        run_c(ADAPTER + r'''
int main(void){
    event_queue_init();pending_press=1;
    for(int i=0;i<KB_BUF_SIZE-1;i++)kb_dispatch_byte(0x1e);
    assert(event_queue_poll_from_drivers()==KB_BUF_SIZE+1);
    gui_event_t e;assert(event_queue_pop(&e)&&e.type==EV_MOUSE_LEFT);
    assert(event_queue_pop(&e)&&e.type==EV_MOUSE_RIGHT);
    for(int i=0;i<KB_BUF_SIZE-1;i++)assert(event_queue_pop(&e)&&e.type==EV_KEY&&e.key=='a');
    assert(!event_queue_pop(&e)&&!kb_poll());return 0;
}
''', [])

    def test_full_gui_queue_preserves_unread_driver_input_for_next_poll(self):
        run_c(ADAPTER + r'''
int main(void){
    event_queue_init();gui_event_t e={0};e.type=EV_KEY;e.key='x';
    for(int i=0;i<EVENT_QUEUE_SIZE;i++)event_queue_push(&e);
    pending_press=1;kb_dispatch_byte(0x1e);
    assert(!event_queue_poll_from_drivers()&&pending_press);
    for(int i=0;i<EVENT_QUEUE_SIZE;i++)assert(event_queue_pop(&e)&&e.type==EV_KEY&&e.key=='x');
    assert(!event_queue_count()&&event_queue_poll_from_drivers()==3);
    assert(event_queue_pop(&e)&&e.type==EV_MOUSE_LEFT);
    assert(event_queue_pop(&e)&&e.type==EV_MOUSE_RIGHT);
    assert(event_queue_pop(&e)&&e.type==EV_KEY&&e.key=='a');
    assert(!event_queue_pop(&e)&&!pending_press&&!kb_poll());return 0;
}
''', [])


if __name__ == "__main__":
    unittest.main()
