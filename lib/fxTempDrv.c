#include <stdio.h>
#include <unistd.h>
#include "fxTempDrv.h"
#include "i2cDrv/i2cDrv.h"

/* i2c总线 */
#define I2C_BUS     1

/* 从设备地址 */
#define SLAVE_ADDR  0x18

/* 获取飞腾X100温度 */
double get_fx_temp()
{
    int ret = 0;

    /* 节点0原始温度值 */
    uint16_t node_0_raw_temp;
    
    /* 节点1原始温度值 */
    uint16_t node_1_raw_temp;

    /* 打开i2c设备 */
    int fd = i2c_open(I2C_BUS);
    if(fd < 0)
        return -1;

    /* 设置从设备地址 */
    ret = i2c_set_slave(fd, SLAVE_ADDR);
    if(ret < 0)
        return -2;

    /* 第一次写指令 */
    uint8_t w_data[10] = { 0x00, 0x70, 0x02, 0x10, 0x28, 0x00, 0x00, 0x00, 0x01, 0x82 };

    /* 复合操作写指令 */
    uint8_t rw_w_data[7] = { 0x00, 0x70, 0x02, 0x10, 0x40, 0x01, 0x18 };

    /* 复合操作读缓冲区 */
    uint8_t rw_r_data[8] = { 0 };

    /* 单次传输 */
    ret = i2c_write_data(fd, w_data, sizeof(w_data));
    if(ret < 0)
        return -3;

    /* 延时 */
    usleep(100 * 1000);

    /* i2c单次复合操作 */
    ret = i2c_rw_data(fd, SLAVE_ADDR, rw_w_data, sizeof(rw_w_data), rw_r_data, sizeof(rw_r_data));
    if(ret < 0)
        return -4;

    /* 关闭设备 */
    i2c_close(fd);

    /* 获取节点温度原始值 */
    node_0_raw_temp = (rw_r_data[6] << 8) | rw_r_data[7];
    node_1_raw_temp = (rw_r_data[4] << 8) | rw_r_data[5];

    /* 获取实际温度值 */
    double node_0_temp = (double)(node_0_raw_temp / 100 / 1.0) + (double)(node_0_raw_temp % 100 / 100.0);
    double node_1_temp = (double)(node_1_raw_temp / 100 / 1.0) + (double)(node_1_raw_temp % 100 / 100.0);

    /* 返回较大值 */
    return(node_0_temp > node_1_temp ? node_0_temp : node_1_temp);
}