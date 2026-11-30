// SPDX-License-Identifier: BSD-3-Clause
// Copyright Christian Brunschen (MAME ES5510 reference).
#include "es5510.h"

#include <string.h>

enum {
    N = 0x80, C = 0x40, V = 0x20, LT = 0x10, Z = 8, NOT = 4,
    FLAG_MASK = N | C | V | LT | Z,
    MASK24 = 0xffffff, SIGN24 = 0x800000, MAX24 = 0x7fffff,
    REG = 1, DOL = 2, BOTH = 3, READ = 0, WRITE = 1, DUMP = 2,
    CMP = 4, END = 15
};

static int32_t signed24(uint32_t value)
{
    return (int32_t)((value & MASK24) ^ SIGN24) - SIGN24;
}

static int64_t signed48(uint64_t value)
{
    const uint64_t sign = UINT64_C(1) << 47;
    return (int64_t)((value & (2 * sign - 1)) ^ sign) - (int64_t)sign;
}

void es5510_init(es5510_t *esp)
{
    esp->mem_shift = 24;
    esp->mem_increment = 1 << 24;
    esp->mul_shift = 2;
    esp->halt_pin = true;
}

static uint32_t reg_read_slow(const es5510_t *esp, unsigned reg)
{
    if (reg < 192)
        return esp->gpr[reg];
    if (reg >= 234 && reg <= 241)
        return ((uint32_t)(uint16_t)esp->serial[(reg - 234) ^ 1]) << 8;
    switch (reg) {
    case 242: return esp->mac_overflow ? (esp->machl < 0 ? 0 : MASK24) : esp->machl & MASK24;
    case 243: return esp->mac_overflow ? (esp->machl < 0 ? SIGN24 : MAX24) : (esp->machl >> 24) & MASK24;
    case 244: return (uint32_t)(uint16_t)esp->dil << 8;
    case 245: return esp->length;
    case 246: return esp->base_a;
    case 247: return esp->base_b;
    case 248: return esp->base_delay;
    case 249: return esp->signal;
    case 250: return esp->ccr << 16;
    case 251: return esp->cmr << 16;
    case 252: return MASK24;
    case 253: return SIGN24;
    case 254: return MAX24;
    default: return 0;
    }
}

static void reg_write_slow(es5510_t *esp, unsigned reg, uint32_t value)
{
    value &= MASK24;
    if (reg < 192) {
        esp->gpr[reg] = value;
        return;
    }
    if (reg >= 234 && reg <= 241) {
        esp->serial[(reg - 234) ^ 1] = (int16_t)(value >> 8);
        return;
    }
    switch (reg) {
    case 242: esp->machl = signed48(((uint64_t)esp->machl & ~UINT64_C(0xffffff)) | value); break;
    case 243:
        esp->machl = signed48(((uint64_t)value << 24) | ((uint64_t)esp->machl & MASK24));
        esp->mac_overflow = false;
        break;
    case 244:
        esp->mem_shift = 0;
        while (value & (1u << esp->mem_shift))
            esp->mem_shift++;
        esp->mem_increment = 1u << esp->mem_shift;
        esp->mem_mask = MASK24 & ~(esp->mem_increment - 1);
        esp->base_delay &= esp->mem_mask;
        break;
    case 245: esp->length = value; break;
    case 246: esp->base_a = value; break;
    case 247: esp->base_b = value; break;
    case 248: esp->base_delay = value; break;
    case 249: esp->signal = value; esp->mul_shift = value & (1u << 22) ? 1 : 2; break;
    case 250: esp->ccr = (value >> 16) & FLAG_MASK; break;
    case 251: esp->cmr = (value >> 16) & (FLAG_MASK | NOT); break;
    }
}

/* General-purpose registers are by far the common case (hundreds of accesses per sample): keep them inline. */
static inline __attribute__((always_inline)) uint32_t reg_read(const es5510_t *esp, unsigned reg)
{
    return reg < 192 ? esp->gpr[reg] : reg_read_slow(esp, reg);
}

static inline __attribute__((always_inline)) void reg_write(es5510_t *esp, unsigned reg, uint32_t value)
{
    if (reg < 192)
        esp->gpr[reg] = value & MASK24;
    else
        reg_write_slow(esp, reg, value);
}

uint8_t es5510_host_read(const es5510_t *esp, unsigned reg)
{
    if (reg < 3) return esp->gpr_latch >> (8 * (2 - reg));
    if (reg < 9) return esp->instruction_latch >> (8 * (8 - reg));
    if (reg < 12) return esp->dil_latch >> (8 * (11 - reg));
    if (reg < 14) return esp->dol_latch >> (8 * (14 - reg));
    if (reg == 14) return 0xff;
    if (reg < 18) return esp->address_latch >> (8 * (17 - reg));
    if (reg == 0x16) return 0x27;
    return 0;
}

static uint64_t latch_write(uint64_t value, uint8_t data, unsigned byte)
{
    unsigned shift = byte * 8;
    return (value & ~(UINT64_C(255) << shift)) | ((uint64_t)data << shift);
}

void es5510_host_write(es5510_t *esp, unsigned reg, uint8_t data)
{
    if (reg < 3) {
        esp->gpr_latch = latch_write(esp->gpr_latch, data, 2 - reg);
    } else if (reg < 9) {
        esp->instruction_latch = latch_write(esp->instruction_latch, data, 8 - reg);
    } else if (reg >= 12 && reg < 15) {
        esp->dol_latch = latch_write(esp->dol_latch, data, 14 - reg);
    } else if (reg >= 15 && reg < 18) {
        esp->address_latch = latch_write(esp->address_latch, data, 17 - reg);
        if (reg == 15) {
            unsigned address = ((esp->address_latch & esp->mem_mask) >> esp->mem_shift)
                               & (ES5510_DRAM_WORDS - 1);
            if (esp->ram_read)
                esp->dil_latch = (uint32_t)(uint16_t)esp->dram[address] << 8;
            else
                esp->dram[address] = (int16_t)(esp->dol_latch >> 8);
        }
    }
    switch (reg) {
    case 0x12: if ((data & 2) && esp->halted) memset(esp->dram, 0, sizeof esp->dram); break;
    case 0x14: esp->ram_read = (data & 0x80) != 0; break;
    case 0x18: esp->serial_control = data; break;
    case 0x1f: if (esp->halt_pin) esp->halted = true; break;
    case 0x80:
        if (data < 160) esp->instruction_latch = esp->program[data];
        if (data < 192 || data >= 234) esp->gpr_latch = reg_read(esp, data);
        break;
    case 0xc0:
    case 0xe0:
        if (data < 160) esp->program[data] = esp->instruction_latch;
        if (reg == 0xc0) break;
        /* fall through */
    case 0xa0: reg_write(esp, data, esp->gpr_latch); break;
    }
}

static uint8_t nz(uint32_t result)
{
    return (result & SIGN24 ? N : 0) | (result == 0 ? Z : 0);
}

static uint32_t add(uint32_t a, uint32_t b, uint8_t *flags, bool saturate)
{
    uint32_t sum = a + b;
    uint32_t result = sum & MASK24;
    bool overflow = (~(a ^ b) & (a ^ result) & SIGN24) != 0;
    bool negative = (result & SIGN24) != 0;
    *flags = nz(result) | (sum > MASK24 ? C : 0) |
             (overflow ? V : 0) | (overflow != negative ? LT : 0);
    if (saturate && overflow) {
        result = a & SIGN24 ? SIGN24 : MAX24;
        *flags = (*flags & ~(N | Z)) | nz(result);
    }
    return result;
}

static uint32_t shift_left(uint32_t value, unsigned shift, uint8_t *flags)
{
    int32_t wide = signed24(value) * (1 << shift);
    bool overflow = wide > MAX24 || wide < -SIGN24;
    uint32_t result = overflow ? (wide < 0 ? SIGN24 : MAX24) : (uint32_t)wide & MASK24;
    *flags = (*flags & LT) | nz(result) | (overflow ? V : 0) |
             (value & (1u << (24 - shift)) ? C : 0);
    return result;
}

static uint32_t alu_result(const es5510_alu_t *alu, uint8_t *flags)
{
    uint32_t a = alu->a;
    uint32_t b = alu->b;
    uint32_t result;
    switch (alu->opcode) {
    case 0: return add(a, b, flags, true);
    case 1: return add(a, -b & MASK24, flags, true);
    case 2: return add(a, b, flags, false);
    case 3:
    case CMP: return add(a, -b & MASK24, flags, false);
    case 5: result = a & b; break;
    case 6: result = a | b; break;
    case 7: result = a ^ b; break;
    case 8:
        result = b & SIGN24 ? b ^ MASK24 : b;
        *flags = (*flags & (V | LT)) | nz(result) | (b & SIGN24 ? C : 0);
        return result;
    case 9: return b;
    case 10: return shift_left(b, 2, flags);
    case 11: return shift_left(b, 8, flags);
    case 12:
        *flags = (*flags & ~(N | C)) | (b & SIGN24 ? C : 0);
        return (b << 15) & MAX24;
    case 13: return add(MAX24, -b & MASK24, flags, false);
    case 14:
        *flags = (*flags & ~(N | C)) | (b & SIGN24 ? N : 0) | (b & 1 ? C : 0);
        return (b >> 1) | (b & SIGN24);
    default: return 0;
    }
    *flags = (*flags & ~(N | Z)) | nz(result);
    return result;
}

static void write_result(es5510_t *esp, unsigned dest, unsigned reg, uint32_t value)
{
    if (dest & REG)
        reg_write(esp, reg, value);
    if (dest & DOL) {
        if (esp->dol_count == 2) {
            esp->dol[0] = esp->dol[1];
            esp->dol_count--;
        }
        esp->dol[esp->dol_count++] = (int16_t)(value >> 8);
    }
}

static void step(es5510_t *esp)
{
    /* Operand routes select a register or DIL input, and REG/DOL destinations. */
    static const struct { bool alu_delay, mac_delay; uint8_t alu_dest, mac_dest; } select[16] = {
        {0,0,REG,REG}, {0,0,REG,DOL}, {0,0,REG,BOTH}, {0,1,REG,REG},
        {0,1,REG,BOTH}, {0,0,DOL,REG}, {0,1,DOL,REG}, {0,0,BOTH,REG},
        {0,1,BOTH,REG}, {1,0,REG,REG}, {1,0,REG,DOL}, {1,0,REG,BOTH},
        {1,1,REG,REG}, {1,1,REG,BOTH}, {1,0,BOTH,REG}, {1,1,BOTH,REG}
    };
    static const unsigned ram_operations[8] = {READ, WRITE, READ, WRITE, READ, DUMP, READ, WRITE};
    unsigned pc = esp->pc++;
    uint64_t instruction = esp->program[pc];
    unsigned operands = (instruction >> 8) & 15;
    unsigned ram_mode = (instruction >> 3) & 7;
    bool conditional = (instruction & 0x80) != 0;
    bool condition = (esp->ccr & esp->cmr & FLAG_MASK) != 0;
    bool skip = conditional && (condition != ((esp->cmr & NOT) != 0));
    es5510_ram_cycle_t ram_p = esp->ram;
    es5510_ram_cycle_t ram_pp = esp->previous_ram;
    esp->previous_ram = ram_p;

    /* RAM reads reach DIL two instructions after issue. */
    if (ram_pp.operation != WRITE)
        esp->dil = ram_pp.io ? 0 : esp->dram[ram_pp.address];
    uint32_t dil = (uint32_t)(uint16_t)esp->dil << 8;
    unsigned offset = esp->gpr[pc];
    unsigned address = offset;
    switch (ram_mode) {
    case 0: case 1: case 5: {
        const unsigned sum = (unsigned)esp->base_delay + offset, modulus = esp->length + esp->mem_increment;
        address = sum < modulus ? sum : sum % modulus;     /* the delay pointer is normally already inside the line */
        break;
    }
    case 2: case 3: address += esp->base_a; break;
    case 4: address += esp->base_b; break;
    }
    esp->ram = (es5510_ram_cycle_t){
        ((address & esp->mem_mask) >> esp->mem_shift) & (ES5510_DRAM_WORDS - 1),
        ram_operations[ram_mode], ram_mode >= 6
    };

    /* Commit the previous MAC before latching the next operands. The ALU
       commits later in the same instruction, after those MAC operand reads. */
    if (esp->mac.write) {
        int64_t product = (int64_t)signed24(esp->mac.c) * signed24(esp->mac.d) * (1 << esp->mul_shift);
        esp->machl = product + (esp->mac.accumulate ? esp->machl : 0);
        esp->mac_overflow = esp->machl < -(INT64_C(1) << 47) || esp->machl >= (INT64_C(1) << 47);
        /* register 243 (MACH) read inline: the same value reg_read(esp, 243) returns */
        write_result(esp, esp->mac.destination, esp->mac.reg,
                     esp->mac_overflow ? (esp->machl < 0 ? SIGN24 : MAX24) : (uint32_t)(esp->machl >> 24) & MASK24);
    }
    esp->mac = (es5510_mac_t){ .reg = instruction >> 32, .destination = select[operands].mac_dest,
                              .write = !skip, .accumulate = (instruction & 0x40) != 0 };
    esp->mac.c = select[operands].mac_delay ? dil : reg_read(esp, esp->mac.reg);
    esp->mac.d = reg_read(esp, instruction >> 40);

    if (esp->alu.write) {
        uint8_t flags = esp->ccr;
        uint32_t result = alu_result(&esp->alu, &flags);
        if (esp->alu.opcode != CMP)
            write_result(esp, esp->alu.destination, esp->alu.reg, result);
        if (esp->alu.flags)
            esp->ccr = flags;
    }
    unsigned op = (instruction >> 12) & 15;
    esp->alu = (es5510_alu_t){ .reg = instruction >> 16, .opcode = op,
                              .destination = select[operands].alu_dest,
                              .write = !skip || op == CMP, .flags = !conditional || op == CMP };
    if (op == END) {
        esp->halted = true;
        esp->base_delay -= (int32_t)esp->mem_increment;
        if (esp->base_delay < 0)
            esp->base_delay = esp->length;
    } else {
        esp->alu.b = reg_read(esp, (instruction >> 24) & 255);
        if (op < 8)
            esp->alu.a = select[operands].alu_delay ? dil : reg_read(esp, esp->alu.reg);
        else if (select[operands].alu_delay)
            esp->alu.b = dil;
    }

    /* RAM writes and FIFO dumps consume DOL one instruction after issue. */
    if (ram_p.operation != READ) {
        if (ram_p.operation == WRITE && !ram_p.io)
            esp->dram[ram_p.address] = esp->dol[0];
        esp->dol[0] = esp->dol[1];
        if (esp->dol_count)
            esp->dol_count--;
    }
}

void es5510_run_frame(es5510_t *esp)
{
    if (esp->halt_pin)
        return;
    if (esp->halted)
        esp->pc = 0;
    esp->halted = false;
    while (!esp->halted && esp->pc < 160)
        step(esp);
    /* Bound execution if the host has yet to upload a complete program. */
    esp->halted = true;
}
