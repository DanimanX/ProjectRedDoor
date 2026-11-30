// SPDX-License-Identifier: BSD-3-Clause
// Copyright Christian Brunschen (MAME ES5510 reference).
#ifndef RD_ES5510_H
#define RD_ES5510_H

#include <stdbool.h>
#include <stdint.h>

enum { ES5510_DRAM_WORDS = 1 << 20 };

typedef struct {
    uint8_t reg, destination, opcode;
    bool write, flags;
    uint32_t a, b;
} es5510_alu_t;

typedef struct {
    uint8_t reg, destination;
    bool write, accumulate;
    uint32_t c, d;
} es5510_mac_t;

typedef struct {
    unsigned address, operation;
    bool io;
} es5510_ram_cycle_t;

typedef struct {
    uint32_t gpr[192];
    uint64_t program[160];
    int16_t dram[ES5510_DRAM_WORDS];
    int16_t serial[8], dil, dol[2];
    unsigned dol_count;
    uint32_t gpr_latch, dil_latch, dol_latch, address_latch;
    uint64_t instruction_latch;
    bool ram_read, halt_pin, halted;
    uint8_t serial_control;
    uint32_t mem_mask, mem_increment;
    unsigned mem_shift, mul_shift;
    uint32_t length, base_a, base_b, signal;
    int32_t base_delay;
    uint8_t ccr, cmr;
    int64_t machl;
    bool mac_overflow;
    unsigned pc;
    es5510_alu_t alu;
    es5510_mac_t mac;
    es5510_ram_cycle_t ram, previous_ram;
} es5510_t;

void es5510_init(es5510_t *esp);
uint8_t es5510_host_read(const es5510_t *esp, unsigned reg);
void es5510_host_write(es5510_t *esp, unsigned reg, uint8_t data);
void es5510_run_frame(es5510_t *esp);

#endif
