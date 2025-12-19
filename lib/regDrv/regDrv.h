#ifndef REG_DRV_H
#define REG_DRV_H

#include <stdint.h>
#include <sys/types.h>

/* 映射大小 */
#define MAP_SIZE    0x1000

/* 映射掩码 */
#define MAP_MASK    (MAP_SIZE - 1)

/* 8位寄存器取位 */
int reg_get_bit_u8(off_t phys_addr, int bit, int *data);

/* 8位寄存器设置位 */
int reg_set_bit_u8(off_t phys_addr, int bit, int data);

/* 32位寄存器取位 */
int reg_get_bit_u32(off_t phys_addr, int bit, int *data);

/* 32位寄存器设置位 */
int reg_set_bit_u32(off_t phys_addr, int bit, int data);

/* 读取物理地址数据8位 */
int reg_read_u8(off_t phys_addr, uint8_t *data);

/* 写入物理地址数据8位 */
int reg_write_u8(off_t phys_addr, uint8_t data);

/* 读取物理地址数据32位 */
int reg_read_u32(off_t phys_addr, uint32_t *data);

/* 写入物理地址数据32位 */
int reg_write_u32(off_t phys_addr, uint32_t data);

#endif