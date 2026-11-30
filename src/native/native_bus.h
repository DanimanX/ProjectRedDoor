#ifndef RD_NATIVE_BUS_H
#define RD_NATIVE_BUS_H
/* Narrow bus API between the decompiled code's memory shim (f3mem_shim.c, which only sees the
   decomp's headers) and the machine (f3_native.c, which only sees ours). */
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
uint8_t  rd_nb_rd8(uint32_t a);
uint16_t rd_nb_rd16(uint32_t a);
uint32_t rd_nb_rd32(uint32_t a);
void     rd_nb_wr8(uint32_t a, uint8_t v);
void     rd_nb_wr16(uint32_t a, uint16_t v);
void     rd_nb_wr32(uint32_t a, uint32_t v);
uint8_t *rd_nb_ptr(uint32_t a);              /* host pointer for RAM regions, scratch elsewhere */
void     rd_nb_eeprom_advance(uint32_t ns);  /* native EEPROM polling loops advance emulated time */
#ifdef __cplusplus
}
#endif
#endif
