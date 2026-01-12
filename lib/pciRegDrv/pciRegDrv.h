#ifndef PCI_REG_DRV_H
#define PCI_REG_DRV_H

#include <stdint.h>

/* PCI板数量 */
#define MAX_PCI_BOARD   (3)

/* PCI 信息 */
typedef struct pci_info_s
{
    uint16_t vendor_id;
    uint16_t device_id; 
}pci_info_t;

/* PCI寄存器读写结构 */
struct pci_mem_rw
{
    uint16_t vendor_id;
    uint16_t device_id;
    uint32_t off;
    uint32_t mem;
};

/* 寄存器读写初始化 */
int pci_reg_rw_init();

/* 寄存器读写释放 */
int pci_reg_rw_free();

/* 8位寄存器取位 */
int pci_reg_read_u8_bit(int index, uint32_t offset, int bit);

/* 8位寄存器写位 */
int pci_reg_write_u8_bit(int index, uint32_t offset, int bit, int level);

/* 32位寄存器取位 */
int pci_reg_read_u32_bit(int index, uint32_t offset, int bit);

/* 32位寄存器写位 */
int pci_reg_write_u32_bit(int index, uint32_t offset, int bit, int level);

/* 8位寄存器读 */
int pci_reg_read_u8(int index, uint32_t offset, uint8_t *data);

/* 8位寄存器写 */
int pci_reg_write_u8(int index, uint32_t offset, uint8_t data);

/* 32位寄存器读 */
int pci_reg_read_u32(int index, uint32_t offset, uint32_t *data);

/* 32位寄存器写 */
int pci_reg_write_u32(int index, uint32_t offset, uint32_t data);

#endif