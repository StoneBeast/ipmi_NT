/*
 * @Author       : stoneBeast
 * @Date         : 2025-09-17 16:13:49
 * @Encoding     : UTF-8
 * @LastEditors  : stoneBeast
 * @LastEditTime : 2026-01-12 16:07:22
 * @Description  : 
 */

#ifndef __IPMI_H
#define __IPMI_H

#include <stdint.h>

#define IPMI_SYS_REQUEST_LEN 32
#define IPMI_SYS_RESPONSE_LEN 256
#define CARD_MAX_COUNT  8
#define SENSOR_NAME_MAX_LEN (10)

#define SYS_PKG_HEADER_OFFSET 0
#define SYS_PKG_HEADER_LENGTH 4
#define SYS_PKG_LEN_OFFSET    4
#define SYS_PKG_LEN_LENGTH    2
#define SYS_PKG_SEQUENCE_ID_OFFSET  6
#define SYS_PKG_SEQUENCE_ID_LENGTH  2
#define SYS_PKG_CHK_LENGTH    1
#define SYS_PKG_REQ_CHK_OFFSET (IPMI_SYS_REQUEST_LEN - SYS_PKG_CHK_LENGTH)
#define SYS_PKG_RES_CHK_OFFSET (IPMI_SYS_RESPONSE_LEN - SYS_PKG_CHK_LENGTH)
#define SYS_PKG_MSG_OFFSET    8
#define SYS_PKG_FORMAT_LENGTH                                                  \
  (SYS_PKG_HEADER_LENGTH + SYS_PKG_LEN_LENGTH + SYS_PKG_SEQUENCE_ID_LENGTH +   \
   SYS_PKG_CHK_LENGTH)
#define SYS_PKG_REQ_MSG_LENGTH (IPMI_SYS_REQUEST_LEN - SYS_PKG_FORMAT_LENGTH)
#define SYS_PKG_RES_MSG_LENGTH (IPMI_SYS_RESPONSE_LEN - SYS_PKG_FORMAT_LENGTH)

#define SYS_MSG_TYPE_OFFSET 0
#define SYS_MSG_TYPE_LEN 1
#define SYS_MSG_CODE_OFFSET 1
#define SYS_MSG_CODE_LEN 1
#define SYS_MSG_DATA_LEN_OFFSET 2
#define SYS_MSG_DATA_LEN_LEN 2
#define SYS_MSG_DATA_OFFSET 4

#define SYS_MSG_TYPE_REQ 0x01
#define SYS_MSG_TYPE_RES 0x02
#define SYS_CMD_DEVICE_LIST 0x01
#define SYS_CMD_DEVICE_SENSOR 0x02
#define SYS_CMD_MCU_VERSION   0xA1
#define SYS_CMD_GET_EVENT 0x81

/* BMC传感器单位码 */
#define BMC_SENSOR_C (0x01) /* 摄氏度 */
#define BMC_SENSOR_V (0x04) /* 电压 */
#define BMC_SENSOR_A (0x05) /* 电流 */

typedef enum { 
    IPMI_OK = 0,
    IPMI_COM_ERR = -1,
} IPMI_STATUS;

typedef struct BmcSensor_s {
  uint8_t sensor_id;
  uint8_t is_data_signed;
  uint16_t formula_rawData;
  uint16_t formula_M;
  uint16_t formula_K;
  uint8_t unit_code;
  uint8_t name_len;
} BmcSensor_t;

// typedef struct {
//   uint8_t addr;
//   uint8_t sensor_no;
//   uint8_t is_data_signed;
//   short formula_min;
//   short formula_max;
//   short formula_rawData;
//   short formula_M;
//   short formula_K;
//   uint8_t unit_code;
//   uint8_t name_len;
// } BmcEvent_t;
typedef struct {
  uint8_t ipmc_addr;
  uint8_t sensor_no;
  uint8_t is_signed;
  uint8_t sensor_type;
  uint16_t read_data;
  uint16_t lower_threshold;
  uint16_t higher_threshold;
  short argM;
  short argK;
  uint8_t unit_code;
  uint8_t name_len;
  char sensor_name[SENSOR_NAME_MAX_LEN];
} BmcEvent_t;

typedef struct {
  uint8_t t_addr;
  uint8_t is_saved;
  int log_fd;
} Sensor_user_date;

#endif // !__IPMI_H
