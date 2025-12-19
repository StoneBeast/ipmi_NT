/*
 * @Author       : stoneBeast
 * @Date         : 2025-10-13 15:07:04
 * @Encoding     : UTF-8
 * @LastEditors  : stoneBeast
 * @LastEditTime : 2025-12-19 16:40:48
 * @Description  : 
 */

#ifndef __COM_H
#define __COM_H

#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#ifndef COM_NAME
    #error "COM_NAME must be defined via Makefile"
#endif

#define COM_BAUDRATE    115200

// 协议常量定义
#define SERIAL_BUFFER_SIZE 4096
#define MAX_PACKET_SIZE 1024
#define HEADER_MAGIC 0xAA5555AA

/* 如果 Makefile 没传，就默认关闭 */
#ifndef DEBUG_ENABLE
#define DEBUG_ENABLE 0
#endif

#if DEBUG_ENABLE
#include <stdio.h>
#define DEBUG_PRINTF(...) printf(__VA_ARGS__)
#else
#define DEBUG_PRINTF(...)
#endif

typedef void* serial_manager_handle;

// 响应回调函数类型定义
typedef void (*response_callback_t)(const uint8_t *data, size_t len,
                                    int timeout, void *user_data);

serial_manager_handle init_sysInterface_com(void);
int serial_manager_send_request(serial_manager_handle manager,
                                const uint8_t *request_data, size_t request_len,
                                response_callback_t callback, void *user_data,
                                int timeout_ms);
void sysInterface_com_close(serial_manager_handle handle);

#endif // !__COM_H
