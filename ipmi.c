/*** 
 * @Author       : stoneBeast
 * @Date         : 2025-09-17 16:13:45
 * @Encoding     : UTF-8
 * @LastEditors  : stoneBeast
 * @LastEditTime : 2026-01-27 11:02:43
 * @Description  : 
 */
#include <fcntl.h>
#include <signal.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>
#include <time.h>

#include "ipmi.h"
#include "com.h"

#if USE_CPU_TEMP
    #include "tempDrv.h"
#endif

#if USE_X100_TEMP
    #include "fxTempDrv.h"
#endif

#if USE_PCI_TEMP
    #include "pciTempDrv.h"
#endif

/*
    System Interface Request Packeg
    |Packeg Length 32 Bytes
    | Msg Type(1 Byte)        | Msg Code(1 Byte) | Msg Length(2 Byte) | Request Body(27 Byte Max)   | Checksum(1 Byte) |

    System Interface Responst Packeg
    | Packeg Length 256 Bytes |                  |                    |                             |                  |
    | Msg Type(1 Byte)        | Msg Code(1 Byte) | Msg Length(2 Byte) | Response Body(251 Byte Max) | Checksum(1 Byte) |
*/

// TODO: 把核心功能分离出来，暴露接口，适配这个形式的调用，为后续拓展平台预留空间
// TODO: 把请求响应做成阻塞的
// TODO：获取传感器数据，将获取数据和打印分离，将数据做成键值对的形式方便处理

#define MAIN_VERSION    1
#define SUB_VERSION     1
#define FIX_VERSION     3

#define OPTION_TEST 55
#define OPTION_READ_EVENT   90
#define OPTION_AUTO_TEST    91
#define OPTION_REFRESH_CARD 92
#define OPTION_VERSION      98
#define OPTION_EXTI 99

#define CARD_MAIN 0x20
#define CARD_COM 0x84
#define CARD_AD 0x88

#define LOG_FILE_SUFFIX "_bmc_log.txt"

#define UNIT_SYMBOL(unit_code)                                                 \
  ((BMC_SENSOR_C == unit_code) ? 'C'                                           \
                               : ((BMC_SENSOR_V == unit_code) ? 'V' : 'A'))

#define PRINT_SAVE(is_saved, log_fd, format, ...)            \
    do {                                                        \
        printf(format, ##__VA_ARGS__);                         \
        if (is_saved && (log_fd >=0)) {                        \
            char temp_buf[256] = {0};                           \
            int len = snprintf(temp_buf, sizeof(temp_buf), format, ##__VA_ARGS__); \
            write(log_fd, temp_buf, len);                       \
            fsync(log_fd);                                      \
        }                                                       \
    } while(0)

static serial_manager_handle serial_manager;
static volatile uint8_t cmd_running_flag = 0;
static uint8_t g_card_list[CARD_MAX_COUNT] = {0};
static uint8_t g_card_count = 0;
static char time_buf[80] = {0};
static struct tm* tm_info;
static int log_fd = -1;

static double my_pow(double base, int exponent);
static void refresh_time(void);
static int get_input(int base);
static void print_menu(void);
static void exit_handler(void);
static void test_tx_handler(void);
static void auto_test_handler(void);
static void read_event_handler(void);
static void event_data_handler(const uint8_t *data, size_t len);
static void print_card_sensor_handler(uint8_t addr, Sensor_user_data* user_data);
static void version_handler(void);
static void version_info_data_handler(const uint8_t *data, size_t len, uint8_t* p_dev_addr);
static void sig_handler(int sig);
static void get_card_list(void);
static void card_list_data_handler(const uint8_t *data, size_t len);
static double data_conversion(uint8_t is_sig, uint16_t raw_data, short M, short K2);
static void sensor_data_handler(uint8_t addr, const uint8_t *data, size_t  len, uint8_t is_saved, int log_fd);
static uint8_t get_card_name(uint8_t addr, char *const name);
static IPMI_STATUS ipmi_sys_request(uint8_t code, uint32_t data_len,
                                    const uint8_t *data, void * user_data);
int main(int argc, char* arg[])
{
    int option = 0;
    Sensor_user_data user_data;

    serial_manager = init_sysInterface_com();
    if (serial_manager == NULL) {
        fprintf(stderr, "serial manager init failed\n");
    }

    signal(SIGINT, sig_handler);

    printf("hello\n");
    printf("========IPMI Tool========\n\n");

    cmd_running_flag = 1;
    get_card_list();

    while (OPTION_EXTI != option) {
        if (cmd_running_flag == 0) {
            print_menu();
            
            printf("Input Your Option: \n");
            option = get_input(10);
            
            printf("Your option: %d\n", option);
            
            if (option > 0 && option <= g_card_count) {
                user_data.t_addr = g_card_list[option-1];
                user_data.is_saved = 0;
                print_card_sensor_handler(g_card_list[option-1], &user_data);
            } else {
                switch (option) {
                    case OPTION_TEST:
                        cmd_running_flag = 1;
                        test_tx_handler();
                        break;
                    case OPTION_READ_EVENT:
                        cmd_running_flag = 1;
                        DEBUG_PRINTF("Get Event\n");
                        read_event_handler();
                        break;
                    case OPTION_AUTO_TEST:
                        auto_test_handler();
                        break;
                    case OPTION_REFRESH_CARD:
                        cmd_running_flag = 1;
                        get_card_list();
                        break;
                    case OPTION_VERSION:
                        version_handler();
                        break;
                    case OPTION_EXTI:
                        exit_handler();
                        break;
                }
                printf("\n");

            }

        }
    }

    return 0;
}

static void print_menu(void)
{
    uint8_t i = 0;
    char card_name[32] = {0};
    uint8_t name_len = 0;

    if (g_card_count) {
        for (i = 0; i< g_card_count; i++) {
            name_len = get_card_name(g_card_list[i], card_name);
            if (name_len)
                printf("%d. %s Sensor Info\n", i+1, card_name);
        }
    }
    printf("%d. Test Transmit\n", OPTION_TEST);
    printf("%d. Read System Event\n", OPTION_READ_EVENT);
    printf("%d. Auto Test Transmit\n", OPTION_AUTO_TEST);
    printf("%d. Refresh Card List\n", OPTION_REFRESH_CARD);
    printf("%d. Version Info\n", OPTION_VERSION);
    printf("%d. Exti\n", OPTION_EXTI);
}

// 响应回调函数示例
void response_callback(const uint8_t *data, size_t len, int timeout,
                       void *user_data) 
{
    uint16_t msg_len = 0;
    uint8_t i = 0;

    if (timeout) {
        printf("Request timed out\n");
    } else {
        memcpy(&msg_len, &(data[SYS_MSG_DATA_LEN_OFFSET]), SYS_MSG_DATA_LEN_LEN);
        switch (data[SYS_MSG_CODE_OFFSET]) {
            case SYS_CMD_DEVICE_LIST:
                DEBUG_PRINTF("Get Device List\n");
                card_list_data_handler(&(data[SYS_MSG_DATA_OFFSET]), msg_len);
                break;
            case SYS_CMD_GET_EVENT:
                DEBUG_PRINTF("Get Event\n");
                event_data_handler(&(data[SYS_MSG_DATA_OFFSET]), msg_len);
                break;
            case SYS_CMD_DEVICE_SENSOR:
                DEBUG_PRINTF("Get Sensor Info\n");
                sensor_data_handler(((Sensor_user_data*)user_data)->t_addr, &(data[SYS_MSG_DATA_OFFSET]), msg_len, ((Sensor_user_data*)user_data)->is_saved, ((Sensor_user_data*)user_data)->log_fd);
                break;
            case SYS_CMD_MCU_VERSION:
                DEBUG_PRINTF("BMC/IPMC Version Info\n");
                version_info_data_handler(&(data[SYS_MSG_DATA_OFFSET]), msg_len, user_data);
                break;
            default:
                DEBUG_PRINTF("Unkonw CMD: %#02x\n", data[SYS_MSG_DATA_OFFSET]);
                break;

        }
        DEBUG_PRINTF("Received response, length: %zu\n", len);
        for (i = 0; i < 0xF; i++)
        {
            DEBUG_PRINTF(" %#02x ", data[SYS_MSG_DATA_OFFSET+i]);
        }
        DEBUG_PRINTF("\n");
    }

    cmd_running_flag = 0;
}

static void test_tx_handler(void)
{
    uint8_t test_data = 0x20;
    //TODO: 再包装一层请求，调用发送函数
    ipmi_sys_request(0x02, 0x01, &test_data, NULL);
}

static void auto_test_handler(void)
{
    uint8_t i = 0;
    // Sensor_user_data* user_data = NULL;
    Sensor_user_data user_data;
    uint16_t interval = 5;
    char default_name[11] = {0};
    char log_file_name[64] = {0};

    /* 默认文件名为当前日期 */
    refresh_time();
    memcpy(default_name, time_buf, 10);

    printf("Input test interval(default:5s): \n");
    interval = get_input(10);
    if (interval == 0)
        interval = 5;

    printf("Save Log File? (1:Yes, 0:No): \n");
    user_data.is_saved = get_input(10);
    if (user_data.is_saved) {
        printf("Input Log File Name(default: %s): \n", default_name);
        
        if (fgets(log_file_name, sizeof(log_file_name), stdin) == NULL) {
            /* EOF 或错误，直接用默认 */
            strcpy(log_file_name, default_name);
        } else {
            /* 去掉末尾换行符 */
            log_file_name[strcspn(log_file_name, "\r\n")] = '\0';

            /* 空行 -> 用默认 */
            if (log_file_name[0] == '\0')
                strcpy(log_file_name, default_name);
        }

        strcat(log_file_name, LOG_FILE_SUFFIX);

        user_data.log_fd = open(log_file_name, O_CREAT|O_WRONLY|O_TRUNC, 0644);
        log_fd = user_data.log_fd;
        if (user_data.log_fd < 0) {
            printf("open/create log file failed\n");
            user_data.is_saved = 0;
        } else {
            printf("Log File: %s\n", log_file_name);
        }
    }

    while(1) {
        for (i = 0; i < g_card_count; i++)
        {
            user_data.t_addr = g_card_list[i];
            print_card_sensor_handler(g_card_list[i], &user_data);
            sleep(1);
        }
        sleep(interval);
    }
}

static void exit_handler(void)
{
    printf("Exit\n");
    sysInterface_com_close(serial_manager);
    close(log_fd);
}

static void get_card_list(void)
{
    ipmi_sys_request(SYS_CMD_DEVICE_LIST, 0, NULL, NULL);
}

static void card_list_data_handler(const uint8_t *data, size_t len)
{
    uint8_t i = 0;

    if (data == NULL || len == 0)
        return;

    g_card_count = data[0];

    DEBUG_PRINTF("data len: %lu\n", len);
    DEBUG_PRINTF("card count: %d\n", g_card_count);

    for (i = 0; (i < g_card_count)&&(i<CARD_MAX_COUNT); i++)
    {
        g_card_list[i] = data[1+i];
        DEBUG_PRINTF(" %#02x ", g_card_list[i]);
    }
}

static void print_card_sensor_handler(uint8_t addr, Sensor_user_data* user_data)
{
    char temp_card_name[32] = {0};
    
    cmd_running_flag = 1;

    get_card_name(addr, temp_card_name);
    DEBUG_PRINTF("Print %s Sensor Info\n", temp_card_name);

    ipmi_sys_request(SYS_CMD_DEVICE_SENSOR, 1, &addr, user_data);
}

static void sensor_data_handler(uint8_t addr, const uint8_t *data, size_t len, uint8_t is_saved, int log_fd)
{
    static char temp_print_buf[128] = {0};
    static char temp_name[32] = {0};
    uint16_t p = 0;
    uint16_t i = 0;
    uint8_t sensor_count = 0;
      BmcSensor_t sensor_enty;
    
    get_card_name(addr, temp_name);
    refresh_time();

    sensor_count = data[0];
    sprintf(temp_print_buf, "\n%s | %d Sensors | %s\n", temp_name, sensor_count, time_buf);
    printf("%s", temp_print_buf);
    if (is_saved && (log_fd >=0)) {
        write(log_fd, temp_print_buf, strlen(temp_print_buf));
    }
    memset(temp_print_buf, 0, 128);

    p += 1;
    for (i = 0; i < sensor_count; i++) {
        memcpy(&sensor_enty, &(data[p]), sizeof(BmcSensor_t));
        p += sizeof(BmcSensor_t);
        memset(temp_name, 0, 16);
        strncpy(temp_name,(char*)(&(data[p])) , sensor_enty.name_len);
        p += sensor_enty.name_len;

        sprintf(temp_print_buf, "%d\t%-15s\t%lf %c\n", sensor_enty.sensor_id, temp_name, data_conversion(sensor_enty.is_data_signed, sensor_enty.formula_rawData, sensor_enty.formula_M, sensor_enty.formula_K),
            UNIT_SYMBOL(sensor_enty.unit_code));
        PRINT_SAVE(is_saved, log_fd, "%s", temp_print_buf);

        memset(temp_print_buf, 0, 128);
    }
    if (addr == CARD_MAIN) {
#if USE_CPU_TEMP
    PRINT_SAVE(is_saved, log_fd, "CPU Temperature: %ld C\n", get_cpu_temp());
    PRINT_SAVE(is_saved, log_fd, "X100 Temperature: %lf C\n", get_fx_temp());
#endif // USE_CPU_TEMP
#if USE_PCI_TEMP
    PRINT_SAVE(is_saved, log_fd, "Main FPGA Temperature: %lf C\n", get_pci_board_temp(0));
#endif // USE_PCI_TEMP
    }

    if (addr == CARD_COM) {
#if USE_PCI_TEMP
        PRINT_SAVE(is_saved, log_fd, "COM FPGA Temperature: %lf C\n", get_pci_board_temp(1));
#endif // USE_PCI_TEMP
    }

    if (addr == CARD_AD) {
#if USE_PCI_TEMP
        PRINT_SAVE(is_saved, log_fd, "AD_DA FPGA Temperature: %lf C\n", get_pci_board_temp(2));
#endif // USE_PCI_TEMP
    }
    printf("\n");
}

static void read_event_handler(void)
{
    ipmi_sys_request(SYS_CMD_GET_EVENT, 0, NULL, NULL);
}

static void event_data_handler(const uint8_t *data, size_t len)
{
    BmcEvent_t event_ety;
    uint16_t event_count = 0;
    uint16_t p = 0;
    uint16_t i = 0;

    event_count = data[0];
    DEBUG_PRINTF("event item size: %zu\r\n", sizeof(BmcEvent_t));

    printf("event count: %d\n", event_count);
    p = 1;
    for (i = 0; i < event_count; i++) {
        memcpy(&event_ety, &(data[p]), sizeof(BmcEvent_t));
        printf("Sendor Name: %s\n", event_ety.sensor_name);

        printf(
            "addr: %#02x, Sensor.%02d, %s\nMin: %.3lf, read: %.3lf, MAX: %.3lf, Unit: %c\n\n",
            event_ety.ipmc_addr, event_ety.sensor_no, event_ety.sensor_name,
            data_conversion(event_ety.is_signed, event_ety.lower_threshold, event_ety.argM, event_ety.argK),
            data_conversion(event_ety.is_signed, event_ety.read_data, event_ety.argM, event_ety.argK),
            data_conversion(event_ety.is_signed, event_ety.higher_threshold, event_ety.argM, event_ety.argK),
            UNIT_SYMBOL(event_ety.unit_code));
        printf("\n");
        p += sizeof(BmcEvent_t);
    }
}

static void version_handler(void)
{
    uint8_t s_card_idx = 0;
    uint8_t target_card_addr = 0;
    uint8_t* card_addr = NULL;

    printf("Version %d.%d.%d\n", MAIN_VERSION, SUB_VERSION, FIX_VERSION);
    printf("StoneBeast, Built on %s %s\n", __DATE__, __TIME__);
    DEBUG_PRINTF("date size: %zu\n", strlen(__DATE__)+strlen(__TIME__));

    while (s_card_idx != g_card_count) {
        cmd_running_flag = 1;
        card_addr = malloc(sizeof(uint8_t));
        target_card_addr = g_card_list[s_card_idx];
        *card_addr = target_card_addr;
        ipmi_sys_request(SYS_CMD_MCU_VERSION, 1, &target_card_addr, card_addr);
        s_card_idx++;
        usleep(10*1000);
    }
    sleep(1);

    cmd_running_flag = 0;
}

static void version_info_data_handler(const uint8_t *data, size_t len, uint8_t* p_dev_addr)
{
    char card_name[32] = {0};
    get_card_name(*p_dev_addr, card_name);
    if (p_dev_addr)
        free(p_dev_addr);

    printf("%s MCU Software Version: %d.%d.%d Built on %s\n", card_name, data[0], data[1], data[2], &(data[3]));
}

static uint8_t get_card_name(uint8_t addr, char *const name)
{
    uint8_t name_len = 0;

    if (name == NULL)
        return 0;

    switch (addr) {
        case CARD_MAIN:
            strcpy(name, "CPU");
            name_len = strlen("CPU");
            break;
        case CARD_AD:
            strcpy(name, "AD_DA");
            name_len = strlen("AD_DA");
            break;
        case CARD_COM:
            strcpy(name, "COM");
            name_len = strlen("COM");
            break;
        default:
            name_len = 0;
            break;
    }

    return name_len;
}

static IPMI_STATUS ipmi_sys_request(uint8_t code, uint32_t data_len,
                                    const uint8_t *data, void * user_data) 
{
    uint8_t send_buf[SYS_PKG_REQ_MSG_LENGTH] = {0};
    send_buf[SYS_MSG_TYPE_OFFSET] = SYS_MSG_TYPE_REQ;
    send_buf[SYS_MSG_CODE_OFFSET] = code;
    memcpy(&(send_buf[SYS_MSG_DATA_LEN_OFFSET]), &data_len,
           SYS_MSG_DATA_LEN_LEN);
    memcpy(&(send_buf[SYS_MSG_DATA_OFFSET]), data, data_len);

    serial_manager_send_request(serial_manager, send_buf,
                                SYS_PKG_REQ_MSG_LENGTH, response_callback, user_data,
                                5000);

    return IPMI_OK;
}

static int get_input(int base)
{
    int c;
    int count = 0;
    char input[16] = {0};

    // 逐字符读取直到回车
    while ((c = getchar()) != '\n' && c != EOF) {
        if (count == 15)
            break;

        input[count++] = (char)c;
    }

    return strtol(input, NULL, base);
}

static void sig_handler(int sig) 
{
    exit_handler();
    exit(0);
}

static void refresh_time(void)
{
    time_t t = time(NULL);
    tm_info = localtime(&t);
    strftime(time_buf, sizeof(time_buf), "%Y-%m-%d %H:%M:%S", tm_info);
}

static double data_conversion(uint8_t is_sig, uint16_t raw_data, short M, short K2)
{
  /* sensor_enty.formula_rawData * sensor_enty.formula_M *
               my_pow(10, sensor_enty.formula_K) */
  double ret = 0;
  if (is_sig == 1) {
    ret = ((short)raw_data) * M *my_pow(10, K2);
  } else {
    ret = (((uint32_t)raw_data) * ((int)M) * my_pow(10, K2));
  }

  return ret;
}

static double my_pow(double base, int exponent) {
    if (exponent == 0) return 1.0;  // 任何数的0次幂等于1
    
    // 处理负指数
    int abs_exponent = exponent;
    if (exponent < 0) abs_exponent = -exponent;
    
    double result = 1.0;
    for (int i = 0; i < abs_exponent; i++) {
        result *= base;
    }
    
    return (exponent < 0) ? 1.0 / result : result;
}
