#include "tempDrv.h"
#include "regDrv/regDrv.h"
#include <stdint.h>

long get_cpu_temp()
{
    uint32_t data;
    uint32_t temp_raw;
    uint32_t temp_low, temp_high;

    reg_write_u32(0x2a000500, 0x1);
    reg_write_u32(0x2a000508, 0x1);
    reg_write_u32(0x2a007400, 0xa6020017);
    reg_write_u32(0x2a007408, 0x0);
    reg_write_u32(0x2a000108, 0x1);

    reg_read_u32(0x2a000000, &data);

    while((data & 0x01) == 0)
    {
        reg_read_u32(0x2a000000, &data);
    }

    reg_read_u32(0x2a007008, &temp_low);
    reg_read_u32(0x2a00700c, &temp_high);
    
    temp_raw = ((unsigned long long)temp_high << 32) | temp_low;

    reg_write_u32(0x2a000010, 0x1);

    /* temp_raw / 1000 = 温度整数部分 */
    /* temp_raw % 1000 = 温度小数部分 */

    printf("[INFO] temp_low: 0x%08x\n", temp_low);
    printf("[INFO] temp_high: 0x%08x\n", temp_high);
    printf("[INFO] temp_raw: 0x%016x\n", temp_raw);

    return (temp_raw / 1000);
}