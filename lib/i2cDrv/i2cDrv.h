#ifndef I2C_DRV_H
#define I2c_DRV_H

#include <stdint.h>

/* i2c打开操作 */
int i2c_open(int i2c_bus);

/* i2c设置从设备地址 */
int i2c_set_slave(int fd, uint8_t slave_addr);

/* i2c写数据 */
int i2c_write_data(int fd, uint8_t *w_data, int len);

/* i2c读数据 */
int i2c_read_data(int fd, uint8_t *r_data, int len);

/* i2c单次复合操作 */
int i2c_rw_data(int fd, uint8_t slave_addr, uint8_t *w_data, int w_len, uint8_t *r_data, int r_len);

/* i2c关闭操作 */
int i2c_close(int fd);

#endif