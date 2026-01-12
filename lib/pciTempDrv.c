#include <stdio.h>
#include "pciTempDrv.h"
#include "pciRegDrv/pciRegDrv.h"

/* 温度寄存器偏移表 */
int pci_temp_reg_shift_tab[MAX_PCI_BOARD] = {
    0x30,
    0x20,
    0x20
};

/* 温度转换公式 */
#define TEMP_CONV_FORMULA(x)    ((((double)x * 503.975) / 4096.0 - 273.15) / 100.0)

/* 获取PCI板卡温度 */
double get_pci_board_temp(int pci_index)
{
    int ret = 0;
    uint32_t pci_temp_raw;

    /* PCI索引有效性判断 */
    if(pci_index < 0 || pci_index > MAX_PCI_BOARD - 1)
        return -1;

    /* PCI读写初始化 */
    ret = pci_reg_rw_init();
    if(ret < 0)
        return -2;   

    /* 读取温度原始值 */
    ret = pci_reg_read_u32(pci_index, pci_temp_reg_shift_tab[pci_index], &pci_temp_raw);
    if(ret < 0)
        return -3;

    /* PCI读写释放 */
    pci_reg_rw_free();

    /* 返回处理后的温度值 */
    return (TEMP_CONV_FORMULA(pci_temp_raw));
}