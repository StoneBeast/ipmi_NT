#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <fcntl.h>
#include <unistd.h>
#include "regDrv.h"

 /* 映射物理地址到用户空间 */
void *map_physical_memory(off_t phys_addr, size_t size)
{
    int fd;
    void *mem;

    fd = open("/dev/mem", O_RDWR | O_SYNC);
    if(fd < 0)
    {
        printf("[ERROR] Open \"/dev/mem\" failed!\n");
        return NULL;
    }

    /* 映射物理地址到用户空间 */
    mem = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, phys_addr);
    close(fd);

    if(mem == MAP_FAILED)
    {
        printf("[ERROR] mmap failed!\n");
        return NULL;
    }

    return mem;
}

/* 8位寄存器取位 */
int reg_get_bit_u8(off_t phys_addr, int bit, int *data)
{
    int ret = 0;
    uint8_t reg_data;

    if(bit < 0 || bit > 7)
        return -1;
    
    ret = reg_read_u8(phys_addr, &reg_data);
    if(ret < 0)
        return -2;

    *data = (reg_data >> bit) & 0x01;
    
    return 0;
}

/* 8位寄存器设置位 */
int reg_set_bit_u8(off_t phys_addr, int bit, int data)
{
    int ret = 0;
    uint8_t reg_data;

    if(bit < 0 || bit > 7)
        return -1;
    
    ret = reg_read_u8(phys_addr, &reg_data);
    if(ret < 0)
        return -2;

    if(data)
        reg_data = reg_data | (0x01 << bit);
    else
        reg_data = reg_data & (~(0x01 << bit));
    
    ret = reg_write_u8(phys_addr, reg_data);
    if(ret < 0)
        return -3;

    return 0;
}

/* 32位寄存器取位 */
int reg_get_bit_u32(off_t phys_addr, int bit, int *data)
{
    int ret = 0;
    uint32_t reg_data;

    if(bit < 0 || bit > 31)
        return -1;
    
    ret = reg_read_u32(phys_addr, &reg_data);
    if(ret < 0)
        return -2;

    *data = (reg_data >> bit) & 0x01;
    
    return 0;
}

/* 32位寄存器设置位 */
int reg_set_bit_u32(off_t phys_addr, int bit, int data)
{
    int ret = 0;
    uint32_t reg_data;

    if(bit < 0 || bit > 31)
        return -1;
    
    ret = reg_read_u32(phys_addr, &reg_data);
    if(ret < 0)
        return -2;

    if(data)
        reg_data = reg_data | (0x01 << bit);
    else
        reg_data = reg_data & (~(0x01 << bit));
    
    ret = reg_write_u32(phys_addr, reg_data);
    if(ret < 0)
        return -3;

    return 0;
}

/* 读取物理地址数据8位 */
int reg_read_u8(off_t phys_addr, uint8_t *data)
{
    void *addr;

    addr = map_physical_memory(phys_addr & ~MAP_MASK, MAP_SIZE);
    if(!addr)
        return -1;
    
    *data = *(volatile uint8_t*)(addr + (phys_addr & MAP_MASK));

    munmap(addr, MAP_SIZE);

    return 0;
}

/* 写入物理地址数据8位 */
int reg_write_u8(off_t phys_addr, uint8_t data)
{
    void *addr;

    addr = map_physical_memory(phys_addr & ~MAP_MASK, MAP_SIZE);
    if(!addr)
        return -1;

    *(volatile uint8_t*)(addr + (phys_addr & MAP_MASK)) = data;

    munmap(addr, MAP_SIZE);

    return 0;
}

/* 读取物理地址数据32位 */
int reg_read_u32(off_t phys_addr, uint32_t *data)
{
    void *addr;

    addr = map_physical_memory(phys_addr & ~MAP_MASK, MAP_SIZE);
    if(!addr)
        return -1;
    
    *data = *(volatile uint32_t*)(addr + (phys_addr & MAP_MASK));

    munmap(addr, MAP_SIZE);

    return 0;
}

/* 写入物理地址数据32位 */
int reg_write_u32(off_t phys_addr, uint32_t data)
{
    void *addr;

    addr = map_physical_memory(phys_addr & ~MAP_MASK, MAP_SIZE);
    if(!addr)
        return -1;

    *(volatile uint32_t*)(addr + (phys_addr & MAP_MASK)) = data;

    munmap(addr, MAP_SIZE);

    return 0;
}
