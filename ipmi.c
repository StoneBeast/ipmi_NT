/*** 
 * @Author       : stoneBeast
 * @Date         : 2025-09-17 16:13:45
 * @Encoding     : UTF-8
 * @LastEditors  : stoneBeast
 * @LastEditTime : 2026-01-28 17:01:09
 * @Description  : IPMI测试工具——Linux端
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
#include <sys/stat.h>
#include <unistd.h>
#include <time.h>
#include <pthread.h>
#include <errno.h>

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
    System Interface Request Package
    | Package Length 32 Bytes
    | Msg Type(1 Byte) | Msg Code(1 Byte) | Msg Length(2 Byte) | Request Body(27 Byte Max) | Checksum(1 Byte) |

    System Interface Response Package
    | Package Length 256 Bytes |                  |                    |                             |                  |
    | Msg Type(1 Byte)         | Msg Code(1 Byte) | Msg Length(2 Byte) | Response Body(251 Byte Max) | Checksum(1 Byte) |
*/

// TODO: 把核心功能分离出来，暴露接口，适配这个形式的调用，为后续拓展平台预留空间
// TODO: 把请求响应做成阻塞的
// TODO：获取传感器数据，将获取数据和打印分离，将数据做成键值对的形式方便处理

#define MAIN_VERSION    1
#define SUB_VERSION     2
#define FIX_VERSION     0

#define OPTION_TEST         55
#define OPTION_READ_EVENT   90
#define OPTION_AUTO_TEST    91
#define OPTION_REFRESH_CARD 92
#define OPTION_VERSION      98
#define OPTION_EXIT         99

#define CARD_MAIN 0x20
#define CARD_COM  0x84
#define CARD_AD   0x88

#define LOG_FILE_SUFFIX "_bmc_log.txt"
#define LOG_FILE_DIR    "bmc_log"
#define LOG_FILE_PREFIX LOG_FILE_DIR "/"

// 异步日志系统配置
#define LOG_BUFFER_SIZE     (1024 * 64)  // 64KB 环形缓冲区
#define LOG_ENTRY_MAX_SIZE  1024          // 单条日志最大长度
#define LOG_FLUSH_INTERVAL  100           // 日志刷新间隔(ms)

#define UNIT_SYMBOL(unit_code) \
    ((BMC_SENSOR_C == unit_code) ? 'C' : ((BMC_SENSOR_V == unit_code) ? 'V' : 'A'))

// ============ 菜单系统类型定义 ============

// 菜单项类型
typedef enum {
    MENU_TYPE_FUNCTION,     // 功能菜单项
    MENU_TYPE_EXIT,         // 退出选项
    MENU_TYPE_SEPARATOR     // 分隔符（不显示）
} menu_item_type_t;

// 菜单项分组
typedef enum {
    MENU_GROUP_CARD,        // 板卡传感器查询
    MENU_GROUP_FUNCTION,    // 功能选项
    MENU_GROUP_SYSTEM       // 系统选项
} menu_group_t;

// 菜单处理函数类型
typedef void (*menu_handler_t)(void);

// 菜单项结构
typedef struct {
    int                 option_id;      // 选项编号
    const char         *description;    // 菜单描述
    menu_item_type_t    type;           // 菜单类型
    menu_group_t        group;          // 菜单分组
    menu_handler_t      handler;        // 处理函数
    bool                show_in_menu;   // 是否在菜单中显示
} menu_item_t;

// ============ 异步日志系统结构定义 ============
typedef struct {
    char    buffer[LOG_BUFFER_SIZE];
    size_t  write_pos;
    size_t  read_pos;
    size_t  data_size;
    pthread_mutex_t mutex;
    pthread_cond_t  cond_not_empty;
    pthread_cond_t  cond_not_full;
    bool    running;
    int     fd;
} async_logger_t;

// ============ 全局变量 ============
static serial_manager_handle serial_manager = NULL;
static volatile uint8_t cmd_running_flag = 0;
static uint8_t g_card_list[CARD_MAX_COUNT] = {0};
static uint8_t g_card_count = 0;
static char time_buf[80] = {0};
static Sensor_user_data g_req_user_data = {0};

// 异步日志系统
static async_logger_t g_logger = {0};
static pthread_t g_log_thread = 0;

// ============ 函数声明 ============
// 日志系统
static int  async_logger_init(int fd);
static void async_logger_destroy(void);
static int  async_logger_write(const char *data, size_t len);
static void async_logger_flush(void);
static void* log_thread_func(void *arg);

// 工具函数
static double my_pow(double base, int exponent);
static void refresh_time(void);
static int get_input(int base);
static void safe_close_fd(int *fd);

// 菜单和处理函数
static void print_menu(void);
static const menu_item_t* find_menu_item(int option_id);
static bool handle_user_option(int option);
static void exit_handler(void);
static void test_tx_handler(void);
static void auto_test_handler(void);
static void read_event_handler(void);
static void print_card_sensor_handler(uint8_t addr, Sensor_user_data* user_data);
static void version_handler(void);

// 数据处理函数
static void event_data_handler(const uint8_t *data, size_t len);
static void version_info_data_handler(const uint8_t *data, size_t len, uint8_t* p_dev_addr);
static void card_list_data_handler(const uint8_t *data, size_t len);
static void sensor_data_handler(uint8_t addr, const uint8_t *data, size_t len, 
                                uint8_t is_saved, int log_fd);

// 其他函数
static void sig_handler(int sig);
static void get_card_list(void);
static double data_conversion(uint8_t is_sig, uint16_t raw_data, short M, short K2);
static uint8_t get_card_name(uint8_t addr, char *const name);
static IPMI_STATUS ipmi_sys_request(uint8_t code, uint32_t data_len,
                                    const uint8_t *data, void * user_data);

// ============ 菜单配置表 ============

static const menu_item_t g_menu_items[] = {
    // 选项ID, 描述, 类型, 分组, 处理函数, 是否显示
    
    // 功能选项
    {55, "Test Transmit",        MENU_TYPE_FUNCTION, MENU_GROUP_FUNCTION, test_tx_handler,      false},
    {90, "Read System Event",    MENU_TYPE_FUNCTION, MENU_GROUP_FUNCTION, read_event_handler,   true},
    {91, "Auto Test & Log",      MENU_TYPE_FUNCTION, MENU_GROUP_FUNCTION, auto_test_handler,    true},
    {92, "Refresh Card List",    MENU_TYPE_FUNCTION, MENU_GROUP_FUNCTION, get_card_list,        true},
    {98, "Version Info",         MENU_TYPE_FUNCTION, MENU_GROUP_SYSTEM,   version_handler,      true},
    {99, "Exit",                 MENU_TYPE_EXIT,     MENU_GROUP_SYSTEM,   exit_handler,         true},
    
    // 添加新功能示例：
    // {93, "New Feature Name",  MENU_TYPE_FUNCTION, MENU_GROUP_FUNCTION, new_feature_handler,  true},
};

#define MENU_ITEMS_COUNT (sizeof(g_menu_items) / sizeof(menu_item_t))

// ============ 异步日志系统实现 ============

/**
 * @brief 初始化异步日志系统
 * @param fd 日志文件描述符
 * @return 0:成功 -1:失败
 */
static int async_logger_init(int fd)
{
    memset(&g_logger, 0, sizeof(async_logger_t));
    
    g_logger.fd = fd;
    g_logger.running = true;
    
    if (pthread_mutex_init(&g_logger.mutex, NULL) != 0) {
        fprintf(stderr, "Failed to initialize logger mutex\n");
        return -1;
    }
    
    if (pthread_cond_init(&g_logger.cond_not_empty, NULL) != 0) {
        fprintf(stderr, "Failed to initialize cond_not_empty\n");
        pthread_mutex_destroy(&g_logger.mutex);
        return -1;
    }
    
    if (pthread_cond_init(&g_logger.cond_not_full, NULL) != 0) {
        fprintf(stderr, "Failed to initialize cond_not_full\n");
        pthread_cond_destroy(&g_logger.cond_not_empty);
        pthread_mutex_destroy(&g_logger.mutex);
        return -1;
    }
    
    if (pthread_create(&g_log_thread, NULL, log_thread_func, &g_logger) != 0) {
        fprintf(stderr, "Failed to create log thread\n");
        pthread_cond_destroy(&g_logger.cond_not_full);
        pthread_cond_destroy(&g_logger.cond_not_empty);
        pthread_mutex_destroy(&g_logger.mutex);
        return -1;
    }
    
    return 0;
}

/**
 * @brief 销毁异步日志系统
 */
static void async_logger_destroy(void)
{
    if (!g_logger.running) {
        return;
    }
    
    pthread_mutex_lock(&g_logger.mutex);
    g_logger.running = false;
    pthread_cond_signal(&g_logger.cond_not_empty);
    pthread_mutex_unlock(&g_logger.mutex);
    
    if (g_log_thread) {
        pthread_join(g_log_thread, NULL);
        g_log_thread = 0;
    }
    
    // 确保所有数据写入
    if (g_logger.data_size > 0 && g_logger.fd >= 0) {
        write(g_logger.fd, g_logger.buffer + g_logger.read_pos, g_logger.data_size);
        fsync(g_logger.fd);
    }
    
    pthread_cond_destroy(&g_logger.cond_not_full);
    pthread_cond_destroy(&g_logger.cond_not_empty);
    pthread_mutex_destroy(&g_logger.mutex);
}

/**
 * @brief 写入日志到缓冲区（非阻塞）
 * @param data 日志数据
 * @param len 数据长度
 * @return 实际写入的字节数，-1表示失败
 */
static int async_logger_write(const char *data, size_t len)
{
    if (!g_logger.running || g_logger.fd < 0 || data == NULL || len == 0) {
        return -1;
    }
    
    if (len > LOG_ENTRY_MAX_SIZE) {
        len = LOG_ENTRY_MAX_SIZE;
    }
    
    pthread_mutex_lock(&g_logger.mutex);
    
    // 如果缓冲区空间不足，等待一小段时间
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_nsec += 10 * 1000000; // 10ms 超时
    if (ts.tv_nsec >= 1000000000) {
        ts.tv_sec += 1;
        ts.tv_nsec -= 1000000000;
    }
    
    while (g_logger.data_size + len > LOG_BUFFER_SIZE && g_logger.running) {
        if (pthread_cond_timedwait(&g_logger.cond_not_full, &g_logger.mutex, &ts) != 0) {
            // 超时，丢弃本次日志
            pthread_mutex_unlock(&g_logger.mutex);
            return -1;
        }
    }
    
    if (!g_logger.running) {
        pthread_mutex_unlock(&g_logger.mutex);
        return -1;
    }
    
    // 写入环形缓冲区
    size_t written = 0;
    while (written < len) {
        size_t to_write = len - written;
        size_t space_to_end = LOG_BUFFER_SIZE - g_logger.write_pos;
        
        if (to_write > space_to_end) {
            to_write = space_to_end;
        }
        
        memcpy(g_logger.buffer + g_logger.write_pos, data + written, to_write);
        g_logger.write_pos = (g_logger.write_pos + to_write) % LOG_BUFFER_SIZE;
        written += to_write;
    }
    
    g_logger.data_size += len;
    pthread_cond_signal(&g_logger.cond_not_empty);
    pthread_mutex_unlock(&g_logger.mutex);
    
    return len;
}

/**
 * @brief 强制刷新日志缓冲区
 */
static void async_logger_flush(void)
{
    if (!g_logger.running) {
        return;
    }
    
    pthread_mutex_lock(&g_logger.mutex);
    pthread_cond_signal(&g_logger.cond_not_empty);
    pthread_mutex_unlock(&g_logger.mutex);
}

/**
 * @brief 日志线程函数
 */
static void* log_thread_func(void *arg)
{
    async_logger_t *logger = (async_logger_t *)arg;
    char temp_buf[LOG_ENTRY_MAX_SIZE * 4]; // 临时缓冲区
    
    while (1) {
        pthread_mutex_lock(&logger->mutex);
        
        // 等待数据或退出信号
        while (logger->data_size == 0 && logger->running) {
            struct timespec ts;
            clock_gettime(CLOCK_REALTIME, &ts);
            ts.tv_nsec += LOG_FLUSH_INTERVAL * 1000000;
            if (ts.tv_nsec >= 1000000000) {
                ts.tv_sec += 1;
                ts.tv_nsec -= 1000000000;
            }
            pthread_cond_timedwait(&logger->cond_not_empty, &logger->mutex, &ts);
        }
        
        if (!logger->running && logger->data_size == 0) {
            pthread_mutex_unlock(&logger->mutex);
            break;
        }
        
        // 读取数据
        size_t to_read = logger->data_size;
        if (to_read > sizeof(temp_buf)) {
            to_read = sizeof(temp_buf);
        }
        
        size_t read_count = 0;
        while (read_count < to_read) {
            size_t chunk = to_read - read_count;
            size_t space_to_end = LOG_BUFFER_SIZE - logger->read_pos;
            
            if (chunk > space_to_end) {
                chunk = space_to_end;
            }
            
            memcpy(temp_buf + read_count, logger->buffer + logger->read_pos, chunk);
            logger->read_pos = (logger->read_pos + chunk) % LOG_BUFFER_SIZE;
            read_count += chunk;
        }
        
        logger->data_size -= to_read;
        pthread_cond_signal(&logger->cond_not_full);
        pthread_mutex_unlock(&logger->mutex);
        
        // 写入文件（不持有锁）
        if (logger->fd >= 0 && to_read > 0) {
            ssize_t written = write(logger->fd, temp_buf, to_read);
            if (written < 0) {
                fprintf(stderr, "Log write error: %s\n", strerror(errno));
            }
        }
    }
    
    return NULL;
}

// ============ 辅助宏定义 ============

/**
 * @brief 打印并保存到日志（使用异步日志系统）
 */
#define PRINT_SAVE(is_saved, log_fd, format, ...)            \
    do {                                                      \
        printf(format, ##__VA_ARGS__);                        \
        if (is_saved && (log_fd >= 0)) {                      \
            char temp_buf[LOG_ENTRY_MAX_SIZE] = {0};          \
            int len = snprintf(temp_buf, sizeof(temp_buf),    \
                               format, ##__VA_ARGS__);        \
            if (len > 0 && len < (int)sizeof(temp_buf)) {     \
                async_logger_write(temp_buf, len);            \
            }                                                 \
        }                                                     \
    } while(0)

// ============ 主函数 ============

int main(int argc, char* arg[])
{
    int option = 0;
    bool continue_running = true;

    serial_manager = init_sysInterface_com();
    if (serial_manager == NULL) {
        fprintf(stderr, "Serial manager init failed\n");
        return EXIT_FAILURE;
    }

    signal(SIGINT, sig_handler);
    signal(SIGTERM, sig_handler);

    printf("========================================\n");
    printf("        IPMI Tool v%d.%d.%d\n", MAIN_VERSION, SUB_VERSION, FIX_VERSION);
    printf("     (Menu-Driven Architecture)\n");
    printf("========================================\n\n");

    cmd_running_flag = 1;
    get_card_list();

    while (continue_running) {
        if (cmd_running_flag == 0) {
            print_menu();
            
            printf("\nInput Your Option: ");
            fflush(stdout);
            option = get_input(10);
            
            printf("Selected option: %d\n\n", option);
            
            // 使用统一的选项处理函数
            continue_running = handle_user_option(option);
            
            printf("\n");
        }
        usleep(10000);
    }

    return EXIT_SUCCESS;
}

// ============ 菜单和界面函数 ============

static void print_menu(void)
{
    uint8_t i;
    char card_name[32] = {0};
    bool has_cards = (g_card_count > 0);

    printf("========================================\n");
    printf("              Main Menu\n");
    printf("========================================\n");
    
    // 显示板卡传感器选项
    if (has_cards) {
        printf("Card Sensors:\n");
        for (i = 0; i < g_card_count; i++) {
            if (get_card_name(g_card_list[i], card_name) > 0) {
                printf("  %d. %s Sensor Info\n", i+1, card_name);
            }
        }
        printf("\n");
    }
    
    // 显示功能选项
    printf("Functions:\n");
    for (i = 0; i < MENU_ITEMS_COUNT; i++) {
        const menu_item_t *item = &g_menu_items[i];
        if (item->show_in_menu && item->group == MENU_GROUP_FUNCTION) {
            printf("  %d. %s\n", item->option_id, item->description);
        }
    }
    
    // 显示系统选项
    printf("\nSystem:\n");
    for (i = 0; i < MENU_ITEMS_COUNT; i++) {
        const menu_item_t *item = &g_menu_items[i];
        if (item->show_in_menu && item->group == MENU_GROUP_SYSTEM) {
            printf("  %d. %s\n", item->option_id, item->description);
        }
    }
    
    printf("========================================\n");
}

/**
 * @brief 根据选项ID查找菜单项
 * @param option_id 选项ID
 * @return 菜单项指针，未找到返回 NULL
 */
static const menu_item_t* find_menu_item(int option_id)
{
    uint8_t i;
    for (i = 0; i < MENU_ITEMS_COUNT; i++) {
        if (g_menu_items[i].option_id == option_id) {
            return &g_menu_items[i];
        }
    }
    return NULL;
}

/**
 * @brief 处理用户选项
 * @param option 用户输入的选项ID
 * @return true:继续运行 false:退出程序
 */
static bool handle_user_option(int option)
{
    const menu_item_t *menu_item = NULL;
    
    // 检查是否是板卡传感器查询（选项 1-N）
    if (option > 0 && option <= g_card_count) {
        g_req_user_data.t_addr = g_card_list[option-1];
        g_req_user_data.is_saved = 0;
        g_req_user_data.log_fd = -1;
        print_card_sensor_handler(g_card_list[option-1], &g_req_user_data);
        return true;
    }
    
    // 查找菜单项
    menu_item = find_menu_item(option);
    if (menu_item == NULL) {
        printf("Invalid option, please try again.\n");
        return true;
    }
    
    // 执行处理函数
    if (menu_item->handler != NULL) {
        cmd_running_flag = 1;
        menu_item->handler();
    }
    
    // 检查是否退出
    return (menu_item->type != MENU_TYPE_EXIT);
}

// ============ 响应回调函数 ============

/*** 
 * @brief 响应处理回调函数
 * @param data [uint8_t*]       响应数据
 * @param len [size_t]          响应长度
 * @param timeout [int]         超时标志 超时:1
 * @param user_data [void*]     调用请求时传入的自定义数据
 * @return [void]
 */
void response_callback(const uint8_t *data, size_t len, int timeout, void *user_data) 
{
    uint16_t msg_len = 0;

    if (timeout) {  /* 超时 */
        printf("Request timed out\n");
        cmd_running_flag = 0;
        return;
    }
    
    if (data == NULL || len < SYS_MSG_DATA_OFFSET) {
        printf("Invalid response data\n");
        cmd_running_flag = 0;
        return;
    }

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
            if (user_data != NULL) {
                Sensor_user_data *sensor_data = (Sensor_user_data*)user_data;
                sensor_data_handler(sensor_data->t_addr, &(data[SYS_MSG_DATA_OFFSET]), 
                                    msg_len, sensor_data->is_saved, sensor_data->log_fd);
            }
            break;
            
        case SYS_CMD_MCU_VERSION:
            DEBUG_PRINTF("BMC/IPMC Version Info\n");
            version_info_data_handler(&(data[SYS_MSG_DATA_OFFSET]), msg_len, user_data);
            break;
            
        default:
            DEBUG_PRINTF("Unknown CMD: %#02x\n", data[SYS_MSG_CODE_OFFSET]);
            break;
    }
    
    cmd_running_flag = 0;
}

// ============ 测试和事件处理函数 ============

static void test_tx_handler(void)
{
    uint8_t test_data = 0x20;
    ipmi_sys_request(0x02, 0x01, &test_data, NULL);
}

static void auto_test_handler(void)
{
    uint8_t i = 0;
    Sensor_user_data user_data = {0};
    uint16_t interval = 5;
    char default_name[32] = {0};
    char input_name[60] = {0};
    char log_file_name[80] = {0};
    char input_buf[16] = {0};
    int local_log_fd = -1;
    uint8_t save_log = 0;

    // 生成默认文件名
    refresh_time();
    snprintf(default_name, sizeof(default_name), "%.10s", time_buf);

    printf("========================================\n");
    printf("       Auto Test Configuration\n");
    printf("========================================\n");
    
    // 询问是否保存日志
    printf("Save log to file? (y/n, default: y): ");
    fflush(stdout);
    
    if (fgets(input_buf, sizeof(input_buf), stdin) != NULL) {
        size_t len = strlen(input_buf);
        if (len > 0 && input_buf[len-1] == '\n') {
            input_buf[len-1] = '\0';
        }
        
        // 默认为 yes，只有明确输入 n/N/no/NO 才不保存
        if (len == 0 || input_buf[0] == 'y' || input_buf[0] == 'Y') {
            save_log = 1;
        } else if (input_buf[0] == 'n' || input_buf[0] == 'N') {
            save_log = 0;
        } else {
            save_log = 1; // 默认保存
        }
    } else {
        save_log = 1; // 默认保存
    }
    
    // 如果选择保存日志，询问文件名
    if (save_log) {

        mkdir(LOG_FILE_DIR, 0777);

        printf("Enter log file name (default: %s%s): ", default_name, LOG_FILE_SUFFIX);
        fflush(stdout);

        strncpy(log_file_name, LOG_FILE_PREFIX, 1+strlen(LOG_FILE_PREFIX));
        
        if (fgets(input_name, sizeof(log_file_name) - strlen(LOG_FILE_SUFFIX) - strlen(LOG_FILE_PREFIX), stdin) != NULL) {
            size_t len = strlen(input_name);
            if (len > 0 && input_name[len-1] == '\n') {
                input_name[len-1] = '\0';
                len--;
            }
            if (len == 0) {
                snprintf(log_file_name, sizeof(log_file_name), "%s%s%s",  LOG_FILE_PREFIX, default_name, LOG_FILE_SUFFIX);
            } else {
                snprintf(log_file_name, sizeof(log_file_name), "%s%s%s",  LOG_FILE_PREFIX, input_name, LOG_FILE_SUFFIX);
            }
        } else {
            snprintf(log_file_name, sizeof(log_file_name), "%s%s%s",  LOG_FILE_PREFIX, default_name, LOG_FILE_SUFFIX);
        }
    }

    printf("Enter test interval in seconds (default: 5s): ");
    fflush(stdout);
    
    int temp_interval = get_input(10);
    if (temp_interval > 0 && temp_interval <= 3600) {
        interval = temp_interval;
    }

    printf("\n");
    printf("----------------------------------------\n");
    if (save_log) {
        printf("Log file: %s\n", log_file_name);
    } else {
        printf("Log file: Not saving (display only)\n");
    }
    printf("Interval: %d seconds\n", interval);
    printf("Press Ctrl+C to stop...\n");
    printf("----------------------------------------\n\n");

    // 如果选择保存日志，打开日志文件并初始化异步日志系统
    if (save_log) {
        local_log_fd = open(log_file_name, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (local_log_fd < 0) {
            fprintf(stderr, "Failed to open log file: %s\n", strerror(errno));
            printf("Continue without logging? (y/n): ");
            fflush(stdout);
            
            if (fgets(input_buf, sizeof(input_buf), stdin) != NULL) {
                if (input_buf[0] != 'y' && input_buf[0] != 'Y') {
                    return;
                }
            } else {
                return;
            }
            save_log = 0;
            local_log_fd = -1;
        } else {
            // 初始化异步日志系统
            if (async_logger_init(local_log_fd) != 0) {
                fprintf(stderr, "Failed to initialize async logger\n");
                close(local_log_fd);
                
                printf("Continue without logging? (y/n): ");
                fflush(stdout);
                
                if (fgets(input_buf, sizeof(input_buf), stdin) != NULL) {
                    if (input_buf[0] != 'y' && input_buf[0] != 'Y') {
                        return;
                    }
                } else {
                    return;
                }
                save_log = 0;
                local_log_fd = -1;
            } else {
                printf("Auto test started. Logging to: %s\n\n", log_file_name);
            }
        }
    } else {
        printf("Auto test started. Display only mode.\n\n");
    }

    // 测试循环
    while (1) {
        for (i = 0; i < g_card_count; i++) {
            user_data.t_addr = g_card_list[i];
            user_data.is_saved = save_log;
            user_data.log_fd = local_log_fd;
            
            print_card_sensor_handler(g_card_list[i], &user_data);
            
            // 等待响应完成
            while (cmd_running_flag != 0) {
                usleep(10000); // 10ms
            }
        }
        
        // 如果保存日志，强制刷新
        if (save_log) {
            async_logger_flush();
        }
        
        printf("----------------------------------------\n");
        printf("Next test in %d seconds...\n", interval);
        printf("----------------------------------------\n\n");
        
        sleep(interval);
    }

    // 清理（实际上不会执行到这里，除非添加退出机制）
    if (save_log) {
        async_logger_destroy();
        safe_close_fd(&local_log_fd);
    }
}

/*** 
 * @brief 事件功能处理函数
 * @return [void]
 */
static void read_event_handler(void)
{
    ipmi_sys_request(SYS_CMD_GET_EVENT, 0, NULL, NULL);
}

/*** 
 * @brief 事件数据处理函数
 * @param data [uint8_t*]   事件数据
 * @param len [size_t]      事件数据长度
 * @return [void]
 */
static void event_data_handler(const uint8_t *data, size_t len)
{
    BmcEvent_t event_ety;
    uint16_t event_count = 0;
    uint16_t p = 0;
    uint16_t i = 0;

    if (data == NULL || len == 0) {
        printf("No event data\n");
        return;
    }

    event_count = data[0];
    
    printf("========================================\n");
    printf("        System Events (%d)\n", event_count);
    printf("========================================\n\n");

    p = 1;
    for (i = 0; i < event_count && p + sizeof(BmcEvent_t) <= len; i++) {
        memcpy(&event_ety, &(data[p]), sizeof(BmcEvent_t));
        
        printf("Event #%d:\n", i+1);
        printf("  Sensor: %s\n", event_ety.sensor_name);
        printf("  Address: %#02x, Sensor No: %02d\n", 
               event_ety.ipmc_addr, event_ety.sensor_no);
        printf("  Min: %.3lf %c\n",
               data_conversion(event_ety.is_signed, event_ety.lower_threshold, 
                               event_ety.argM, event_ety.argK),
               UNIT_SYMBOL(event_ety.unit_code));
        printf("  Current: %.3lf %c\n",
               data_conversion(event_ety.is_signed, event_ety.read_data, 
                               event_ety.argM, event_ety.argK),
               UNIT_SYMBOL(event_ety.unit_code));
        printf("  Max: %.3lf %c\n\n",
               data_conversion(event_ety.is_signed, event_ety.higher_threshold, 
                               event_ety.argM, event_ety.argK),
               UNIT_SYMBOL(event_ety.unit_code));
        
        p += sizeof(BmcEvent_t);
    }
}

// ============ 版本信息处理 ============

static void version_handler(void)
{
    uint8_t s_card_idx = 0;
    uint8_t target_card_addr = 0;
    uint8_t* card_addr = NULL;

    printf("========================================\n");
    printf("            Version Info\n");
    printf("========================================\n");
    printf("IPMI Tool Version: %d.%d.%d\n", MAIN_VERSION, SUB_VERSION, FIX_VERSION);
    printf("Built: %s %s\n", __DATE__, __TIME__);
    printf("Author: StoneBeast\n\n");

    if (g_card_count == 0) {
        printf("No cards detected\n");
        return;
    }

    printf("Card Firmware Versions:\n");
    printf("----------------------------------------\n");

    while (s_card_idx < g_card_count) {
        cmd_running_flag = 1;
        
        card_addr = malloc(sizeof(uint8_t));
        if (card_addr == NULL) {
            fprintf(stderr, "Memory allocation failed\n");
            break;
        }
        
        target_card_addr = g_card_list[s_card_idx];
        *card_addr = target_card_addr;
        
        ipmi_sys_request(SYS_CMD_MCU_VERSION, 1, &target_card_addr, card_addr);
        
        s_card_idx++;
        usleep(50000); // 50ms 延迟
        
        // 等待响应
        int timeout = 100; // 1秒超时
        while (cmd_running_flag != 0 && timeout-- > 0) {
            usleep(10000); // 10ms
        }
    }

    printf("========================================\n");
}

/*** 
 * @brief 版本信息数据处理函数
 * @param data [uint8_t*]       版本信息数据
 * @param len [size_t]          版本信息数据长度
 * @param p_dev_addr [uint8_t*] 目标设备的地址
 * @return [void]
 */
static void version_info_data_handler(const uint8_t *data, size_t len, uint8_t* p_dev_addr)
{
    char card_name[32] = {0};
    
    if (p_dev_addr == NULL || data == NULL || len < 3) {
        return;
    }
    
    get_card_name(*p_dev_addr, card_name);
    
    /* 
        版本信息数据格式：
        | main Ver(1Byte) | sub ver(1B) | fix ver(1B) | Build date (nbyte) |
    */
    printf("%-10s: v%d.%d.%d", card_name, data[0], data[1], data[2]);
    
    if (len > 3) {
        printf(" (Built: %s)", &(data[3]));
    }
    printf("\n");
    
    free(p_dev_addr);
}

// ============ 设备和传感器处理 ============

static void get_card_list(void)
{
    ipmi_sys_request(SYS_CMD_DEVICE_LIST, 0, NULL, NULL);
    
    // 等待响应
    int timeout = 100; // 1秒超时
    while (cmd_running_flag != 0 && timeout-- > 0) {
        usleep(10000); // 10ms
    }
}

/*** 
 * @brief 板卡数据处理函数
 * @param data [uint8_t*]   板卡数据
 * @param len [size_t]      数据长度
 * @return [void]
 */
static void card_list_data_handler(const uint8_t *data, size_t len)
{
    uint8_t i = 0;

    if (data == NULL || len == 0) {
        printf("No cards detected\n");
        g_card_count = 0;
        return;
    }

    g_card_count = data[0];
    if (g_card_count > CARD_MAX_COUNT) {
        g_card_count = CARD_MAX_COUNT;
    }

    DEBUG_PRINTF("Detected %d card(s):\n", g_card_count);

    for (i = 0; i < g_card_count; i++) {
        g_card_list[i] = data[1+i];
        DEBUG_PRINTF("  Card %d: %#02x\n", i+1, g_card_list[i]);
    }
}

/*** 
 * @brief 获取传感器数据
 * @param addr [uint8_t]    目标板卡地址    
 * @param user_data [Sensor_user_data*]    用于决定是否保存log等
 * @return [void]
 */
static void print_card_sensor_handler(uint8_t addr, Sensor_user_data* user_data)
{
    char temp_card_name[32] = {0};
    
    if (user_data == NULL) {
        return;
    }
    
    cmd_running_flag = 1;

    get_card_name(addr, temp_card_name);
    DEBUG_PRINTF("Reading %s sensor data...\n", temp_card_name);

    ipmi_sys_request(SYS_CMD_DEVICE_SENSOR, 1, &addr, user_data);
}

/*** 
 * @brief 传感器数据处理函数，用于打印和保存传感器数据
 * @param addr [uint8_t]        板卡地址
 * @param data [uint8_t*]       传感器数据
 * @param len [size_t]          数据长度
 * @param is_saved [uint8_t]    是否保存到log
 * @param log_fd [int]          保存的目标log的fd
 * @return [void]
 */
static void sensor_data_handler(uint8_t addr, const uint8_t *data, size_t len, 
                                uint8_t is_saved, int log_fd)
{
    char temp_print_buf[256] = {0};
    char temp_name[32] = {0};
    char card_name[32] = {0};
    uint16_t p = 0;
    uint16_t i = 0;
    uint8_t sensor_count = 0;
    BmcSensor_t sensor_enty;
    
    if (data == NULL || len == 0) {
        printf("No sensor data available\n");
        return;
    }
    
    get_card_name(addr, card_name);
    refresh_time();

    sensor_count = data[0];
    
    snprintf(temp_print_buf, sizeof(temp_print_buf), 
             "\n========================================\n"
             "%s Board - %d Sensor(s)\n"
             "Time: %s\n"
             "========================================\n",
             card_name, sensor_count, time_buf);
    
    printf("%s", temp_print_buf);
    if (is_saved && (log_fd >= 0)) {
        async_logger_write(temp_print_buf, strlen(temp_print_buf));
    }

    p = 1;
    for (i = 0; i < sensor_count && p + sizeof(BmcSensor_t) <= len; i++) {
        memcpy(&sensor_enty, &(data[p]), sizeof(BmcSensor_t));
        p += sizeof(BmcSensor_t);
        
        if (p + sensor_enty.name_len > len) {
            break;
        }
        
        memset(temp_name, 0, sizeof(temp_name));
        strncpy(temp_name, (char*)(&(data[p])), 
                sensor_enty.name_len < sizeof(temp_name) ? sensor_enty.name_len : sizeof(temp_name)-1);
        p += sensor_enty.name_len;

        double value = data_conversion(sensor_enty.is_data_signed, 
                                       sensor_enty.formula_rawData, 
                                       sensor_enty.formula_M, 
                                       sensor_enty.formula_K);
        
        snprintf(temp_print_buf, sizeof(temp_print_buf), 
                 "  %-3d %-20s %10.3lf %c\n", 
                 sensor_enty.sensor_id, temp_name, value,
                 UNIT_SYMBOL(sensor_enty.unit_code));
        
        PRINT_SAVE(is_saved, log_fd, "%s", temp_print_buf);
    }

    // 额外的温度传感器
    if (addr == CARD_MAIN) {
#if USE_CPU_TEMP
        PRINT_SAVE(is_saved, log_fd, "  CPU Temperature:       %8ld C\n", get_cpu_temp());
#endif //USE_CPU_TEMP
#if USE_X100_TEMP
        PRINT_SAVE(is_saved, log_fd, "  X100 Temperature:      %8.3lf C\n", get_fx_temp());
#endif //USE_X100_TEMP
#if USE_PCI_TEMP
        PRINT_SAVE(is_saved, log_fd, "  Main FPGA Temperature: %8.3lf C\n", get_pci_board_temp(0));
#endif  
    } else if (addr == CARD_COM) {
#if USE_PCI_TEMP
        PRINT_SAVE(is_saved, log_fd, "  COM FPGA Temperature:  %8.3lf C\n", get_pci_board_temp(1));
#endif
    } else if (addr == CARD_AD) {
#if USE_PCI_TEMP
        PRINT_SAVE(is_saved, log_fd, "  AD_DA FPGA Temperature:%8.3lf C\n", get_pci_board_temp(2));
#endif
    }

    PRINT_SAVE(is_saved, log_fd, "========================================\n\n");
}

// ============ 工具函数 ============

/*** 
 * @brief 由目标地址获取板卡名称
 * @param addr [uint8_t]    板卡地址
 * @param name [char*]      [out]返回的板卡地址
 * @return [uint8_t]        name length
 */
static uint8_t get_card_name(uint8_t addr, char *const name)
{
    if (name == NULL) {
        return 0;
    }

    const char *card_name = NULL;
    uint8_t name_len = 0;

    switch (addr) {
        case CARD_MAIN:
            card_name = "CPU";
            break;
        case CARD_AD:
            card_name = "AD_DA";
            break;
        case CARD_COM:
            card_name = "COM";
            break;
        default:
            name[0] = '\0';
            return 0;
    }

    name_len = strlen(card_name);
    strncpy(name, card_name, 31);
    name[31] = '\0';

    return name_len;
}

/*** 
 * @brief 发起ipmi请求
 * @param code [uint8_t]        func code    
 * @param data_len [uint32_t]   请求体长度
 * @param data [uint8_t*]       请求体
 * @param user_data [void *]    自定义数据，在处理响应回调中使用
 * @return [IPMI_STATUS]        成功: IPMI_OK
 */
static IPMI_STATUS ipmi_sys_request(uint8_t code, uint32_t data_len,
                                    const uint8_t *data, void * user_data) 
{
    uint8_t send_buf[SYS_PKG_REQ_MSG_LENGTH] = {0};
    
    if (data_len > 27) {
        fprintf(stderr, "Request data too large: %u bytes (max 27)\n", data_len);
        return IPMI_ERR;
    }
    
    send_buf[SYS_MSG_TYPE_OFFSET] = SYS_MSG_TYPE_REQ;
    send_buf[SYS_MSG_CODE_OFFSET] = code;
    memcpy(&(send_buf[SYS_MSG_DATA_LEN_OFFSET]), &data_len, SYS_MSG_DATA_LEN_LEN);
    
    if (data != NULL && data_len > 0) {
        memcpy(&(send_buf[SYS_MSG_DATA_OFFSET]), data, data_len);
    }

    if (serial_manager_send_request(serial_manager, send_buf,
                                    SYS_PKG_REQ_MSG_LENGTH, response_callback, 
                                    user_data, 5000) < 0) {
        fprintf(stderr, "Failed to send request\n");
        return IPMI_ERR;
    }

    return IPMI_OK;
}

/*** 
 * @brief 获取用户输入
 * @param base [int]    输入的数据的进制  
 * @return [int]        用户输入的数字
 */
static int get_input(int base)
{
    char input[32] = {0};
    
    if (fgets(input, sizeof(input), stdin) == NULL) {
        return -1;
    }
    
    // 移除换行符
    size_t len = strlen(input);
    if (len > 0 && input[len-1] == '\n') {
        input[len-1] = '\0';
    }

    return (int)strtol(input, NULL, base);
}

/*** 
 * @brief 信号处理函数，主要用于处理SIGTERM和SIGTERM信号，为程序善后
 * @param sig [int]    信号
 * @return [void]
 */
static void sig_handler(int sig) 
{
    printf("\n\nReceived signal %d, cleaning up...\n", sig);
    exit_handler();
    exit(EXIT_SUCCESS);
}

/*** 
 * @brief 退出善后函数
 * @return [void]
 */
static void exit_handler(void)
{
    printf("Shutting down IPMI Tool...\n");
    
    // 销毁异步日志系统
    async_logger_destroy();
    
    // 清理串口管理器
    if (serial_manager != NULL) {
        sysInterface_com_close(serial_manager);
        serial_manager = NULL;
    }
    
    printf("Goodbye!\n");
}

/*** 
 * @brief 更新并格式化当前时间戳
 * @return [void]
 */
static void refresh_time(void)
{
    time_t t = time(NULL);
    struct tm* tm_info = localtime(&t);
    if (tm_info != NULL) {
        strftime(time_buf, sizeof(time_buf), "%Y-%m-%d %H:%M:%S", tm_info);
    }
}

/*** 
 * @brief 数据转换函数
 * @param is_sig [uint8_t]      是否有标志
 * @param raw_data [uint16_t]   原始数据
 * @param M [short]             转换参数1
 * @param K2 [short]            转换参数2
 * @return [double]             转换后的数据
 */
static double data_conversion(uint8_t is_sig, uint16_t raw_data, short M, short K2)
{
    double ret = 0;
    
    if (is_sig == 1) {
        ret = ((short)raw_data) * M * my_pow(10, K2);
    } else {
        ret = ((uint32_t)raw_data) * ((int)M) * my_pow(10, K2);
    }

    return ret;
}

/*** 
 * @brief 指数工具函数
 * @param base [double]     基数
 * @param exponent [int]    指数
 * @return [double]         计算后的数据
 */
static double my_pow(double base, int exponent) 
{
    if (exponent == 0) {
        return 1.0;
    }
    
    int abs_exponent = (exponent < 0) ? -exponent : exponent;
    double result = 1.0;
    
    for (int i = 0; i < abs_exponent; i++) {
        result *= base;
    }
    
    return (exponent < 0) ? (1.0 / result) : result;
}

/*** 
 * @brief 安全关闭函数
 * @param fd [int*]    
 * @return []
 */
static void safe_close_fd(int *fd)
{
    if (fd != NULL && *fd >= 0) {
        close(*fd);
        *fd = -1;
    }
}
