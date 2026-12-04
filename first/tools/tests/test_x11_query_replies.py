"""Wire-level regression tests for previously unanswered core X11 queries."""
import unittest
from test_gui_framework import run_c
from test_x11_server_decode import SYSLOG_STUB


HARNESS = r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
''' + SYSLOG_STUB + r'''
#include "x11_resource.c"
#include "x11_server.c"
static void query(uint8_t opcode, uint32_t id) {
    uint8_t req[8] = {0}; req[0] = opcode; req[2] = 2;
    x11_wr32(req + 4, id);
    assert(x11_server_on_data(0, req, sizeof(req)) == sizeof(req));
}
static void assert_error(uint8_t code, uint8_t opcode, uint32_t value, unsigned seq) {
    uint8_t response[128];
    assert(x11_server_poll_event(response, sizeof(response)) == 32);
    assert(response[0] == 0 && response[1] == code);
    assert(rd16(response + 2) == seq);
    assert(rd32(response + 4) == value);
    assert(rd16(response + 8) == 0 && response[10] == opcode);
}
'''


class X11QueryReplyTests(unittest.TestCase):
    def test_unknown_extensions_are_reported_absent(self):
        run_c(HARNESS + r'''
int main(void) {
    x11_server_reset();
    const char* names[] = { "BIG-REQUESTS", "RANDR", "RENDER", "MIT-SHM", "" };
    for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        uint8_t req[64] = {0}, reply[64];
        unsigned n = (unsigned)strlen(names[i]);
        unsigned bytes = 8 + ((n + 3) & ~3U);
        req[0] = 98; x11_wr16(req + 2, bytes / 4); x11_wr16(req + 4, n);
        memcpy(req + 8, names[i], n);
        assert(x11_server_on_data(0, req, bytes) == bytes);
        assert(x11_server_poll_event(reply, sizeof(reply)) == 32);
        assert(reply[0] == 1 && rd16(reply + 2) == i + 1);
        assert(rd32(reply + 4) == 0);
        assert(reply[8] == 0 && reply[9] == 0 && reply[10] == 0 && reply[11] == 0);
    }
    return 0;
}
''', [], stub_gfx=True)

    def test_bad_query_lengths_produce_protocol_errors(self):
        run_c(HARNESS + r'''
int main(void) {
    x11_server_reset();
    uint8_t req[12] = {98, 0, 1, 0};
    assert(x11_server_on_data(0, req, 4) == 4);
    assert_error(16, 98, 0, 1);
    req[2] = 2; req[4] = 1; /* name absent despite nonzero length */
    assert(x11_server_on_data(0, req, 8) == 8);
    assert_error(16, 98, 0, 2);
    req[2] = 3; req[4] = 0; /* extra padding is not a valid request */
    assert(x11_server_on_data(0, req, 12) == 12);
    assert_error(16, 98, 0, 3);
    req[0] = 17; req[2] = 1;
    assert(x11_server_on_data(0, req, 4) == 4);
    assert_error(16, 17, 0, 4);
    req[0] = 3; req[2] = 3;
    assert(x11_server_on_data(0, req, 12) == 12);
    assert_error(16, 3, 0, 5);
    return 0;
}
''', [], stub_gfx=True)

    def test_get_atom_name_round_trip_padding_and_predefined_atoms(self):
        run_c(HARNESS + r'''
int main(void) {
    x11_server_reset();
    uint32_t id = x11_server_intern_atom("HELLO");
    assert(id != 0);
    uint8_t reply[128];
    query(17, id);
    assert(x11_server_poll_event(reply, sizeof(reply)) == 40);
    assert(reply[0] == 1 && rd16(reply + 2) == 1);
    assert(rd32(reply + 4) == 2 && rd16(reply + 8) == 5);
    assert(memcmp(reply + 32, "HELLO", 5) == 0);
    assert(reply[37] == 0 && reply[38] == 0 && reply[39] == 0);
    assert(x11_server_intern_atom("PRIMARY") == 1);
    assert(x11_server_intern_atom("WM_NAME") == 39);
    assert(x11_server_intern_atom("WM_TRANSIENT_FOR") == 68);
    query(17, 39);
    assert(x11_server_poll_event(reply, sizeof(reply)) == 40);
    assert(rd16(reply + 8) == 7 && memcmp(reply + 32, "WM_NAME", 7) == 0);
    query(17, 0); assert_error(5, 17, 0, 3);
    query(17, 69); assert_error(5, 17, 69, 4);
    x11_server_reset();
    query(17, id); assert_error(5, 17, id, 1);
    return 0;
}
''', [], stub_gfx=True)

    def test_window_queries_do_not_invent_unimplemented_attributes(self):
        run_c(HARNESS + r'''
int main(void) {
    x11_server_reset();
    query(3, 0xABCDEF12); assert_error(3, 3, 0xABCDEF12, 1);
    uint8_t req[32] = {1, 0, 8, 0};
    x11_wr32(req + 4, 0x40000001);
    x11_wr16(req + 16, 200); x11_wr16(req + 18, 100);
    assert(x11_server_on_data(0, req, sizeof(req)) == sizeof(req));
    query(3, 0x40000001); assert_error(17, 3, 0, 3);
    g_clients[0].sequence = 65535;
    query(3, 0xABCDEF12); assert_error(3, 3, 0xABCDEF12, 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_predefined_intern_wire_reply_uses_standard_id(self):
        run_c(HARNESS + r'''
int main(void) {
    x11_server_reset();
    uint8_t req[16] = {16, 0, 4, 0, 7, 0, 0, 0};
    memcpy(req + 8, "WM_NAME", 7);
    assert(x11_server_on_data(0, req, sizeof(req)) == sizeof(req));
    uint8_t reply[32];
    assert(x11_server_poll_event(reply, sizeof(reply)) == 32);
    assert(reply[0] == 1 && rd32(reply + 8) == 39);
    return 0;
}
''', [], stub_gfx=True)


if __name__ == "__main__":
    unittest.main()
