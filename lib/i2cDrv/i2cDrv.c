#include <stdio.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/i2c-dev.h>
#include <linux/i2c.h>
#include "i2cDrv.h"

/* i2c打开操作 */
int i2c_open(int i2c_bus)
{
    int fd = 0;
    char dev_name[20];
    sprintf(dev_name, "/dev/i2c-%d", i2c_bus);

    /* 打开设备 */
    fd = open(dev_name, O_RDWR);
    if(fd < 0)
        return -1;
    
    return fd;
}

/* i2c设置从设备地址 */
int i2c_set_slave(int fd, uint8_t slave_addr)
{
    int ret = 0;

    if(fd < 0)
        return -1;
    
    /* 设置从设备地址 */
    ret = ioctl(fd, I2C_SLAVE, slave_addr);
    if(ret < 0)
        return -2;

    return 0;
}

/* i2c写数据 */
int i2c_write_data(int fd, uint8_t *w_data, int len)
{
    int ret = 0;

    if(fd < 0)
        return -1;

    /* 写入数据 */
    ret = write(fd, w_data, len);
    if(ret != len)
        return -3;
    
    return len;
}

/* i2c读数据 */
int i2c_read_data(int fd, uint8_t *r_data, int len)
{
    int ret = 0;

    if(fd < 0)
        return -1;

    /* 写入数据 */
    ret = read(fd, r_data, len);
    if(ret != len)
    {
        printf("[ERROR] read return %d\n", ret);
        return -3;
    }
    
    return len;
}

/* i2c单次复合操作 */
int i2c_rw_data(int fd, uint8_t slave_addr, uint8_t *w_data, int w_len, uint8_t *r_data, int r_len)
{
    int ret = 0;

    /* 复合消息 */
    struct i2c_msg msgs[2];

    /* 复合ioctl参数 */
    struct i2c_rdwr_ioctl_data ioctl_data;

    if(fd < 0)
        return -1;

    /* 写信息 */
    msgs[0].addr = slave_addr;
    msgs[0].flags = 0;
    msgs[0].len = w_len;
    msgs[0].buf = w_data;

    /* 读信息 */
    msgs[1].addr = slave_addr;
    msgs[1].flags = I2C_M_RD;
    msgs[1].len = r_len;
    msgs[1].buf = r_data;

    /* 复合ioctl参数 */
    ioctl_data.msgs = msgs;
    ioctl_data.nmsgs = sizeof(msgs) / sizeof(msgs[1]);

    /* 复合操作 */
    ret = ioctl(fd, I2C_RDWR, &ioctl_data);
    if(ret < 0)
        return -2;

    return 0;
}

/* i2c关闭操作 */
int i2c_close(int fd)
{
    if(fd != 0)
    {
        close(fd);
        fd = 0;
    }

    return 0;
}