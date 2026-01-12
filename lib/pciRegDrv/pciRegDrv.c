#include <stdio.h>
#include <stdlib.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include "pciRegDrv.h"

/* iomeme设备名 */
#define IO_MEM_DEV_NAME "/dev/senbo_iomem"

/* ioctl功能码 */
#define IOCTL_PCIE_READ_MEM 0x80ff
#define IOCTL_PCIE_WRITE_MEM 0x80fe

/* PCI板信息表 */
static pci_info_t pci_info_list[MAX_PCI_BOARD] = {
/*  vendor_id    device_id */
    { 0x10ee,   0x5130 },
    { 0x10ee,   0x5132 },
    { 0x10ee,   0x5133 }
};

/* iomem句柄 */
static int iomem_fd = 0;

/* 寄存器读写初始化 */
int pci_reg_rw_init()
{
    if(iomem_fd == 0)
    {
        iomem_fd = open(IO_MEM_DEV_NAME, O_RDWR | O_SYNC);
        if(iomem_fd < 0)
            return -1;
    }
    
    return 0;
}

/* 寄存器读写释放 */
int pci_reg_rw_free()
{
    if(iomem_fd != 0)
    {
        close(iomem_fd);
        iomem_fd = 0;
    }

    return 0;
}

/* 8位寄存器取位 */
int pci_reg_read_u8_bit(int index, uint32_t offset, int bit)
{
    int ret = 0;
    int data;
    struct pci_mem_rw *pci_mem;
    
    if(iomem_fd  == 0 || iomem_fd < 0)
        return -1;

    if(index < 0 || index > MAX_PCI_BOARD - 1)
        return -2;

    if(bit < 0 || bit > 7)
        return -3;

    pci_mem = malloc(sizeof(struct pci_mem_rw));
    if(pci_mem == NULL)
        return -4;

    pci_mem->vendor_id = pci_info_list[index].vendor_id;
    pci_mem->device_id = pci_info_list[index].device_id;
    pci_mem->off = offset;

    ret = ioctl(iomem_fd, IOCTL_PCIE_READ_MEM, pci_mem);
    if(ret < 0)
    {
        free(pci_mem);
        return -5;
    }

    data = ((pci_mem->mem & 0xff) >> bit) & 0x01;

    free(pci_mem);

    return  data;
}

/* 8位寄存器写位 */
int pci_reg_write_u8_bit(int index, uint32_t offset, int bit, int level)
{
    int ret = 0;
    uint32_t data;
    struct pci_mem_rw *pci_mem;
    
    if(iomem_fd  == 0 || iomem_fd < 0)
        return -1;

    if(index < 0 || index > MAX_PCI_BOARD - 1)
        return -2;

    if(bit < 0 || bit > 7)
        return -3;

    pci_mem = malloc(sizeof(struct pci_mem_rw));
    if(pci_mem == NULL)
        return -4;

    pci_mem->vendor_id = pci_info_list[index].vendor_id;
    pci_mem->device_id = pci_info_list[index].device_id;
    pci_mem->off = offset;

    ret = ioctl(iomem_fd, IOCTL_PCIE_READ_MEM, pci_mem);
    if(ret < 0)
    {
        free(pci_mem);
        return -5;
    }

    if(level & 0x01)
        data = pci_mem->mem | (0x01 << bit);
    else
        data = ~(~pci_mem->mem | (0x01 << bit));

    pci_mem->mem = data;

    ret = ioctl(iomem_fd, IOCTL_PCIE_WRITE_MEM, pci_mem);
    if(ret < 0)
    {
        free(pci_mem);
        return -6;
    }

    free(pci_mem);

    return 0;
}

/* 32位寄存器取位 */
int pci_reg_read_u32_bit(int index, uint32_t offset, int bit)
{
    int ret = 0;
    int data;
    struct pci_mem_rw *pci_mem;
    
    if(iomem_fd  == 0 || iomem_fd < 0)
        return -1;
    
    if(index < 0 || index > MAX_PCI_BOARD - 1)
        return -2;

    if(bit < 0 || bit > 31)
        return -3;

    pci_mem = malloc(sizeof(struct pci_mem_rw));
    if(pci_mem == NULL)
        return -4;

    pci_mem->vendor_id = pci_info_list[index].vendor_id;
    pci_mem->device_id = pci_info_list[index].device_id;
    pci_mem->off = offset;

    ret = ioctl(iomem_fd, IOCTL_PCIE_READ_MEM, pci_mem);
    if(ret < 0)
    {
        free(pci_mem);
        return -5;
    }

    data = ((pci_mem->mem & 0xffffffff) >> bit) & 0x01;

    free(pci_mem);

    return  data;
}

/* 32位寄存器写位 */
int pci_reg_write_u32_bit(int index, uint32_t offset, int bit, int level)
{
    int ret = 0;
    uint32_t data;
    struct pci_mem_rw *pci_mem;
    
    if(iomem_fd  == 0 || iomem_fd < 0)
        return -1;

    if(index < 0 || index > MAX_PCI_BOARD - 1)
        return -2;

    if(bit < 0 || bit > 31)
        return -3;

    pci_mem = malloc(sizeof(struct pci_mem_rw));
    if(pci_mem == NULL)
        return -4;

    pci_mem->vendor_id = pci_info_list[index].vendor_id;
    pci_mem->device_id = pci_info_list[index].device_id;
    pci_mem->off = offset;

    ret = ioctl(iomem_fd, IOCTL_PCIE_READ_MEM, pci_mem);
    if(ret < 0)
    {
        free(pci_mem);
        return -5;
    }

    if(level & 0x01)
        data = pci_mem->mem | (0x01 << bit);
    else
        data = ~(~pci_mem->mem | (0x01 << bit));
    
    pci_mem->mem = data;

    ret = ioctl(iomem_fd, IOCTL_PCIE_WRITE_MEM, (void*)pci_mem);
    if(ret < 0)
    {
        free(pci_mem);
        return -6;
    }

    free(pci_mem);

    return 0;
}

/* 8位寄存器读 */
int pci_reg_read_u8(int index, uint32_t offset, uint8_t *data)
{
    int ret = 0;
    struct pci_mem_rw *pci_mem;
    
    if(iomem_fd  == 0 || iomem_fd < 0)
        return -1;

    if(index < 0 || index > MAX_PCI_BOARD - 1)
        return -2;

    pci_mem = malloc(sizeof(struct pci_mem_rw));
    if(pci_mem == NULL)
        return -3;

    pci_mem->vendor_id = pci_info_list[index].vendor_id;
    pci_mem->device_id = pci_info_list[index].device_id;
    pci_mem->off = offset;

    ret = ioctl(iomem_fd, IOCTL_PCIE_READ_MEM, pci_mem);
    if(ret < 0)
    {
        free(pci_mem);
        return -4;
    }

    *data = pci_mem->mem & 0xff;

    free(pci_mem);

    return  0;
}

/* 8位寄存器写 */
int pci_reg_write_u8(int index, uint32_t offset, uint8_t data)
{
    int ret = 0;
    struct pci_mem_rw *pci_mem;
    
    if(iomem_fd  == 0 || iomem_fd < 0)
        return -1;

    if(index < 0 || index > MAX_PCI_BOARD - 1)
        return -2;

    pci_mem = malloc(sizeof(struct pci_mem_rw));
    if(pci_mem == NULL)
        return -3;

    pci_mem->vendor_id = pci_info_list[index].vendor_id;
    pci_mem->device_id = pci_info_list[index].device_id;
    pci_mem->off = offset;

    ret = ioctl(iomem_fd, IOCTL_PCIE_READ_MEM, pci_mem);
    if(ret < 0)
    {
        free(pci_mem);
        return -4;
    }

    pci_mem->mem = (pci_mem->mem & 0xffffff00) | (data & 0xff);

    ret = ioctl(iomem_fd, IOCTL_PCIE_WRITE_MEM, pci_mem);
    if(ret < 0)
    {
        free(pci_mem);
        return -5;
    }

    free(pci_mem);
    return 0;
}

/* 32位寄存器读 */
int pci_reg_read_u32(int index, uint32_t offset, uint32_t *data)
{
    int ret = 0;
    struct pci_mem_rw *pci_mem;
    
    if(iomem_fd  == 0 || iomem_fd < 0)
        return -1;

    if(index < 0 || index > MAX_PCI_BOARD - 1)
        return -2;

    pci_mem = malloc(sizeof(struct pci_mem_rw));
    if(pci_mem == NULL)
        return -3;

    pci_mem->vendor_id = pci_info_list[index].vendor_id;
    pci_mem->device_id = pci_info_list[index].device_id;
    pci_mem->off = offset;

    ret = ioctl(iomem_fd, IOCTL_PCIE_READ_MEM, pci_mem);
    if(ret < 0)
    {
        free(pci_mem);
        return -4;
    }

    *data = pci_mem->mem & 0xffffffff;

    free(pci_mem);

    return  0;
}

/* 32位寄存器写 */
int pci_reg_write_u32(int index, uint32_t offset, uint32_t data)
{
    int ret = 0;
    struct pci_mem_rw *pci_mem;
    
    if(iomem_fd  == 0 || iomem_fd < 0)
        return -1;

    if(index < 0 || index > MAX_PCI_BOARD - 1)
        return -2;

    pci_mem = malloc(sizeof(struct pci_mem_rw));
    if(pci_mem == NULL)
        return -3;

    pci_mem->vendor_id = pci_info_list[index].vendor_id;
    pci_mem->device_id = pci_info_list[index].device_id;
    pci_mem->off = offset;
    pci_mem->mem = data;

    ret = ioctl(iomem_fd, IOCTL_PCIE_WRITE_MEM, pci_mem);
    if(ret < 0)
    {
        free(pci_mem);
        return -4;
    }

    free(pci_mem);

    return 0;
}