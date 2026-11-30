/* Replacement for Taitof3Decomp src/common/f3mem.c: the decompiled routines read and write through
   the real machine bus (with journalling for rollback), not through a private memory image.

   The 93C46 is the board's device in every case, exactly as in the interpreter: the routines that
   carry a private f3_eeprom_t (Elevator Action Returns bit-bangs the chip inside 0x006354/0x006614)
   only reach their own copy when m->eeprom is NULL, and rd_native_fm() always supplies one, so every
   pin write and data-out read lands on the emulated board. */
#include "f3mem.h"
#include "native_bus.h"
#include <stdint.h>

/* The board's 93C46 model (src/machine/eeprom93c46.c). Its f3_eeprom_t is layout-identical to the
   one in the decomp's f3mem.h. */
uint8_t rd_eeprom_do(const f3_eeprom_t *e);
void rd_eeprom_advance(f3_eeprom_t *e, uint32_t ns);

uint8_t  rd8(const f3mem_t *m, uint32_t a)  { (void)m; return rd_nb_rd8(a); }
uint16_t rd16(const f3mem_t *m, uint32_t a) { (void)m; return rd_nb_rd16(a); }
uint32_t rd32(const f3mem_t *m, uint32_t a) { (void)m; return rd_nb_rd32(a); }
void wr8(const f3mem_t *m, uint32_t a, uint8_t v)   { (void)m; rd_nb_wr8(a, v); }
void wr16(const f3mem_t *m, uint32_t a, uint16_t v) { (void)m; rd_nb_wr16(a, v); }
void wr32(const f3mem_t *m, uint32_t a, uint32_t v) { (void)m; rd_nb_wr32(a, v); }
uint8_t *f3_ptr(const f3mem_t *m, uint32_t a)       { (void)m; return rd_nb_ptr(a); }

/* Timing goes to the board's device either way: its ready line is what the game polls. */
void f3_eeprom_advance(f3_eeprom_t *e, uint32_t ns) { (void)e; rd_nb_eeprom_advance(ns); }
uint8_t f3_eeprom_do(const f3_eeprom_t *e) { (void)e; return (uint8_t)(rd_nb_rd8(F3_EEP_IN) & 1u); }
void f3_set_mmio_ports(uint8_t *ports) { (void)ports; }

/* Some routines test m->dpram / m->eeprom for non-NULL to decide whether the hardware is present. */
static uint8_t dummy_dpram[F3_DPRAM_SIZE];
static f3_eeprom_t dummy_eep;
static f3mem_t fm;
const void *rd_native_fm(void) {
    fm.dpram = dummy_dpram;
    fm.eeprom = &dummy_eep;
    return &fm;
}
