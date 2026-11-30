#ifndef RD_EEPROM93C46_H
#define RD_EEPROM93C46_H
#include <stdint.h>
#define F3_EEP_CS  0x10u
#define F3_EEP_CLK 0x08u
#define F3_EEP_DI  0x04u
#define F3_EEP_WORDS 64u
enum { F3_EEP_IDLE, F3_EEP_START, F3_EEP_COMMAND, F3_EEP_READ, F3_EEP_DATA, F3_EEP_COMPLETE };
enum { F3_EEP_INVALID, F3_EEP_READ_WORD, F3_EEP_WRITE_WORD, F3_EEP_ERASE_WORD,
       F3_EEP_EWDS, F3_EEP_EWEN, F3_EEP_WRITE_ALL, F3_EEP_ERASE_ALL };
typedef struct {
    uint16_t words[F3_EEP_WORDS];
    uint8_t phase, pins, write_enabled, command, address;
    uint32_t bits, command_bits, shift, busy_ns;
} f3_eeprom_t;
void    f3_eeprom_init(f3_eeprom_t *e);                 /* blank (all 0xFFFF) */
void    rd_eeprom_advance(f3_eeprom_t *e, uint32_t ns);
uint8_t rd_eeprom_do(const f3_eeprom_t *e);
void    f3_eeprom_write_pins(f3_eeprom_t *e, uint8_t pins);
#endif
