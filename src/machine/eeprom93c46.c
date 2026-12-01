/* 93C46 (16-bit) serial EEPROM as wired on the F3 board. Logic derived from Taitof3Decomp (MIT). */
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "eeprom93c46.h"
uint8_t rd_eeprom_do(const f3_eeprom_t *e)
{
    if (e->phase == F3_EEP_START) return e->busy_ns == 0;
    if (e->phase == F3_EEP_READ) return (uint8_t)(e->shift >> 31);
    return 1; /* pull-up while DO is high impedance */
}

static void eeprom_program(f3_eeprom_t *e)
{
    if (!e->write_enabled) {
        e->phase = F3_EEP_IDLE;
        return;
    }
    /* MAME changes the cells immediately and times the ready/busy line. */
    switch (e->command) {
    case F3_EEP_WRITE_WORD:
        e->words[e->address] = (uint16_t)e->shift;
        e->busy_ns = 1750000;
        break;
    case F3_EEP_ERASE_WORD:
        e->words[e->address] = UINT16_MAX;
        e->busy_ns = 1000000;
        break;
    case F3_EEP_WRITE_ALL:
        for (unsigned i = 0; i < F3_EEP_WORDS; ++i)
            e->words[i] &= (uint16_t)e->shift;
        e->busy_ns = 8000000;
        break;
    case F3_EEP_ERASE_ALL:
        for (unsigned i = 0; i < F3_EEP_WORDS; ++i)
            e->words[i] = UINT16_MAX;
        e->busy_ns = 8000000;
        break;
    }
    e->phase = F3_EEP_COMPLETE;
}

static void eeprom_decode(f3_eeprom_t *e)
{
    static const uint8_t commands[] = { F3_EEP_INVALID, F3_EEP_WRITE_WORD,
        F3_EEP_READ_WORD, F3_EEP_ERASE_WORD };
    static const uint8_t special[] = { F3_EEP_EWDS, F3_EEP_WRITE_ALL,
        F3_EEP_ERASE_ALL, F3_EEP_EWEN };
    e->address = e->command_bits & (F3_EEP_WORDS - 1);
    e->command = commands[e->command_bits >> 6];
    if (e->command == F3_EEP_INVALID) {
        e->command = special[e->address >> 4];
        e->address = 0;
    }
    e->bits = 0;
    switch (e->command) {
    case F3_EEP_READ_WORD:
        e->shift = 0; /* dummy zero before the first data clock */
        e->phase = F3_EEP_READ;
        break;
    case F3_EEP_WRITE_WORD:
    case F3_EEP_WRITE_ALL:
        e->shift = 0;
        e->phase = F3_EEP_DATA;
        break;
    case F3_EEP_EWDS:
    case F3_EEP_EWEN:
        e->write_enabled = e->command == F3_EEP_EWEN;
        e->phase = F3_EEP_IDLE;
        break;
    default:
        eeprom_program(e);
        break;
    }
}

static int eep_trace(void) { static int t = -1; if (t < 0) t = getenv("RD_EEP_TRACE") != NULL; return t; }

void f3_eeprom_write_pins(f3_eeprom_t *e, uint8_t pins)
{
    if (eep_trace()) fprintf(stderr, "EE pin=%02X phase=%d busy=%u addr=%u cmd=%u\n", pins, e->phase, e->busy_ns, e->address, e->command);
    uint8_t changed = pins ^ e->pins;
    e->pins = pins & (F3_EEP_CS | F3_EEP_CLK | F3_EEP_DI);
    if (changed & F3_EEP_CS) {
        e->phase = (pins & F3_EEP_CS) ? F3_EEP_START : F3_EEP_IDLE;
        return;
    }
    if (!(changed & pins & F3_EEP_CLK)) return;

    unsigned di = (pins & F3_EEP_DI) != 0;
    switch (e->phase) {
    case F3_EEP_START:
        if (di && !e->busy_ns) {
            e->bits = e->command_bits = 0;
            e->phase = F3_EEP_COMMAND;
        }
        break;
    case F3_EEP_COMMAND:
        e->command_bits = (e->command_bits << 1) | di;
        if (++e->bits == 8) eeprom_decode(e);
        break;
    case F3_EEP_READ:
        /* F3 uses the non-streaming part, MSB first on rising CLK. */
        if (e->bits++ == 0)
            e->shift = (uint32_t)e->words[e->address] << 16;
        else
            e->shift = (e->shift << 1) | 1u;
        break;
    case F3_EEP_DATA:
        e->shift = (e->shift << 1) | di;
        if (++e->bits == 16) eeprom_program(e);
        break;
    }
}
void f3_eeprom_init(f3_eeprom_t *e) { memset(e, 0, sizeof *e); memset(e->words, 0xFF, sizeof e->words); }
void rd_eeprom_advance(f3_eeprom_t *e, uint32_t ns) { e->busy_ns = e->busy_ns > ns ? e->busy_ns - ns : 0; }
