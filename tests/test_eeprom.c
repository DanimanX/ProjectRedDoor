/* 93C46 protocol test: EWEN, WRITE word, READ word back, EWDS blocks writes. */
#include "eeprom93c46.h"
#include <stdio.h>

static void clk(f3_eeprom_t *e, int di) {
    f3_eeprom_write_pins(e, (uint8_t)(F3_EEP_CS | (di ? F3_EEP_DI : 0)));
    f3_eeprom_write_pins(e, (uint8_t)(F3_EEP_CS | F3_EEP_CLK | (di ? F3_EEP_DI : 0)));
    f3_eeprom_write_pins(e, (uint8_t)(F3_EEP_CS | (di ? F3_EEP_DI : 0)));
}
static void cmd(f3_eeprom_t *e, unsigned op, unsigned addr) {   /* start bit + 2 opcode + 6 address */
    f3_eeprom_write_pins(e, 0);
    f3_eeprom_write_pins(e, F3_EEP_CS);
    clk(e, 1);
    for (int i = 1; i >= 0; i--) clk(e, (op >> i) & 1);
    for (int i = 5; i >= 0; i--) clk(e, (addr >> i) & 1);
}
int main(void) {
    f3_eeprom_t e; f3_eeprom_init(&e);
    int fail = 0;
    cmd(&e, 0, 0x30);                                   /* EWEN */
    cmd(&e, 1, 5);                                      /* WRITE 5 */
    for (int i = 15; i >= 0; i--) clk(&e, (0xBEEF >> i) & 1);
    f3_eeprom_write_pins(&e, 0);
    if (e.words[5] != 0xBEEF) { printf("FAIL write: %04x\n", e.words[5]); fail = 1; }
    rd_eeprom_advance(&e, 10000000);                    /* ready again */
    cmd(&e, 2, 5);                                      /* READ 5 */
    unsigned v = 0;
    for (int i = 0; i < 16; i++) {                      /* DO shows the MSB after the first clock */
        clk(&e, 0);
        v = (v << 1) | rd_eeprom_do(&e);
    }
    if (v != 0xBEEF) { printf("FAIL read back: %04x\n", v); fail = 1; }
    f3_eeprom_write_pins(&e, 0);
    rd_eeprom_advance(&e, 10000000);
    cmd(&e, 0, 0x00);                                   /* EWDS */
    cmd(&e, 1, 6);
    for (int i = 15; i >= 0; i--) clk(&e, (0x1234 >> i) & 1);
    f3_eeprom_write_pins(&e, 0);
    if (e.words[6] != 0xFFFF) { printf("FAIL write while protected: %04x\n", e.words[6]); fail = 1; }
    if (!fail) printf("eeprom ok\n");
    return fail;
}
