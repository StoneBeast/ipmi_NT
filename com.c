/***
 * @Author       : stoneBeast
 * @Date         : 2025-10-10 17:31:20
 * @Encoding     : UTF-8
 * @LastEditors  : stoneBeast
 * @LastEditTime : 2025-10-10 17:52:45
 * @Description  :
 */
#include <curses.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/timerfd.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#include "com.h"
#include "ipmi.h"

// 待处理请求结构
typedef struct pending_request {
  uint32_t sequence_id;
  struct timespec deadline;
  response_callback_t callback;
  void *user_data;
  uint8_t *request_data;
  size_t request_len;
  struct pending_request *next;
} pending_request_t;

// 串口通信管理器
typedef struct serial_manager {
  int serial_fd;
  int epoll_fd;
  int timer_fd;

  // 线程控制
  pthread_t event_thread;
  atomic_bool running;

  // 请求管理
  pthread_mutex_t request_mutex;
  uint32_t next_sequence_id;
  pending_request_t *pending_requests;
  pending_request_t *timeout_queue;

  // 数据缓冲区
  uint8_t *read_buffer;
  size_t buffer_size;
  size_t buffer_used;

  // 协议解析状态
  enum {
    STATE_WAITING_HEADER,
    STATE_READING_LENGTH,
    STATE_READING_DATA,
    STATE_READING_CHECKSUM
  } parse_state;

  size_t expected_length;
  uint8_t *current_packet;
  size_t packet_size;

} serial_manager_t;

static int configure_serial(int fd, int baudrate);
serial_manager_t *serial_manager_create(const char *device, int baudrate);
static int create_timer_fd(int interval_ms);
int serial_manager_init_epoll(serial_manager_t *manager);
static int add_pending_request(serial_manager_t *manager,
                               const uint8_t *request_data, size_t request_len,
                               response_callback_t callback, void *user_data,
                               int timeout_ms);
static pending_request_t *find_and_remove_request(serial_manager_t *manager,
                                                  uint32_t sequence_id);
static void free_request(pending_request_t *request);
static int find_header(const uint8_t *data, size_t len);
static void process_received_data(serial_manager_t *manager);
static uint16_t calculate_checksum(const uint8_t *data, size_t len);
static void handle_serial_input(serial_manager_t *manager);
static void handle_timeout_check(serial_manager_t *manager);
static void *event_loop_thread(void *arg);
static void handle_complete_packet(serial_manager_t *manager,
                                   const uint8_t *packet, size_t len);
// int serial_manager_send_request(serial_manager_t *manager,
//                                 const uint8_t *request_data, size_t request_len,
//                                 response_callback_t callback, void *user_data,
//                                 int timeout_ms);
static uint8_t get_check(uint8_t *const send_buf, uint16_t buf_len);
int serial_manager_start(serial_manager_t *manager);
void serial_manager_destroy(serial_manager_t *manager);
void response_callback(const uint8_t *data, size_t len, int timeout,
                       void *user_data);

// 配置串口为原始模式
static int configure_serial(int fd, int baudrate) {
  struct termios tty;

  if (tcgetattr(fd, &tty) < 0) {
    perror("tcgetattr");
    return -1;
  }

  // 设置波特率
  speed_t speed;
  switch (baudrate) {
  case 9600:
    speed = B9600;
    break;
  case 19200:
    speed = B19200;
    break;
  case 38400:
    speed = B38400;
    break;
  case 57600:
    speed = B57600;
    break;
  case 115200:
    speed = B115200;
    break;
  case 230400:
    speed = B230400;
    break;
  default:
    speed = B115200;
    break;
  }
  cfsetispeed(&tty, speed);
  cfsetospeed(&tty, speed);

  // 8位数据，无校验，1位停止位
  tty.c_cflag &= ~PARENB;
  tty.c_cflag &= ~CSTOPB;
  tty.c_cflag &= ~CSIZE;
  tty.c_cflag |= CS8;

  // 关闭流控
  tty.c_cflag &= ~CRTSCTS;
  tty.c_iflag &= ~(IXON | IXOFF | IXANY);

  // 原始输入模式
  tty.c_lflag &= ~(ICANON | ECHO | ECHOE | ECHONL | ISIG);
  tty.c_iflag &= ~(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL);

  // 原始输出模式
  tty.c_oflag &= ~OPOST;

  // 读取超时设置
  tty.c_cc[VMIN] = 0;
  tty.c_cc[VTIME] = 1; // 0.1秒超时

  if (tcsetattr(fd, TCSANOW, &tty) != 0) {
    perror("tcsetattr");
    return -1;
  }

  tcflush(fd, TCIOFLUSH);
  return 0;
}

// 初始化串口管理器
serial_manager_t *serial_manager_create(const char *device, int baudrate) {
  serial_manager_t *manager = calloc(1, sizeof(serial_manager_t));
  if (!manager) {
    return NULL;
  }

  // 打开串口设备（非阻塞模式）
  manager->serial_fd = open(device, O_RDWR | O_NOCTTY | O_NONBLOCK);
  if (manager->serial_fd < 0) {
    perror("open serial device");
    free(manager);
    return NULL;
  }

  // 配置串口
  if (configure_serial(manager->serial_fd, baudrate) < 0) {
    close(manager->serial_fd);
    free(manager);
    return NULL;
  }

  // 初始化互斥锁
  if (pthread_mutex_init(&manager->request_mutex, NULL) != 0) {
    close(manager->serial_fd);
    free(manager);
    return NULL;
  }

  // 分配缓冲区
  manager->read_buffer = malloc(SERIAL_BUFFER_SIZE);
  manager->buffer_size = SERIAL_BUFFER_SIZE;
  manager->buffer_used = 0;

  if (!manager->read_buffer) {
    pthread_mutex_destroy(&manager->request_mutex);
    close(manager->serial_fd);
    free(manager);
    return NULL;
  }

  manager->current_packet = malloc(MAX_PACKET_SIZE);
  if (!manager->current_packet) {
    free(manager->read_buffer);
    pthread_mutex_destroy(&manager->request_mutex);
    close(manager->serial_fd);
    free(manager);
    return NULL;
  }

  manager->packet_size = MAX_PACKET_SIZE;
  manager->parse_state = STATE_WAITING_HEADER;

  return manager;
}

// 创建定时器
static int create_timer_fd(int interval_ms) {
  int timer_fd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK);
  if (timer_fd < 0) {
    return -1;
  }

  struct itimerspec timer_spec;
  timer_spec.it_interval.tv_sec = interval_ms / 1000;
  timer_spec.it_interval.tv_nsec = (interval_ms % 1000) * 1000000;
  timer_spec.it_value = timer_spec.it_interval;

  if (timerfd_settime(timer_fd, 0, &timer_spec, NULL) < 0) {
    close(timer_fd);
    return -1;
  }

  return timer_fd;
}

// 初始化epoll
int serial_manager_init_epoll(serial_manager_t *manager) {
  // 创建epoll实例
  manager->epoll_fd = epoll_create1(0);
  if (manager->epoll_fd < 0) {
    perror("epoll_create1");
    return -1;
  }

  // 添加串口到epoll
  struct epoll_event serial_event;
  serial_event.events = EPOLLIN | EPOLLET; // 边缘触发
  serial_event.data.fd = manager->serial_fd;

  if (epoll_ctl(manager->epoll_fd, EPOLL_CTL_ADD, manager->serial_fd,
                &serial_event) < 0) {
    perror("epoll_ctl serial");
    close(manager->epoll_fd);
    return -1;
  }

  // 创建并添加定时器
  manager->timer_fd = create_timer_fd(100); // 100ms超时检查
  if (manager->timer_fd < 0) {
    perror("timerfd_create");
    close(manager->epoll_fd);
    return -1;
  }

  struct epoll_event timer_event;
  timer_event.events = EPOLLIN;
  timer_event.data.fd = manager->timer_fd;

  if (epoll_ctl(manager->epoll_fd, EPOLL_CTL_ADD, manager->timer_fd,
                &timer_event) < 0) {
    perror("epoll_ctl timer");
    close(manager->timer_fd);
    close(manager->epoll_fd);
    return -1;
  }

  return 0;
}

// 添加待处理请求
static int add_pending_request(serial_manager_t *manager,
                               const uint8_t *request_data, size_t request_len,
                               response_callback_t callback, void *user_data,
                               int timeout_ms) {

  pthread_mutex_lock(&manager->request_mutex);

  // 创建新请求
  pending_request_t *new_request = malloc(sizeof(pending_request_t));
  if (!new_request) {
    pthread_mutex_unlock(&manager->request_mutex);
    return -1;
  }

  // 分配请求数据内存
  new_request->request_data = malloc(request_len);
  if (!new_request->request_data) {
    free(new_request);
    pthread_mutex_unlock(&manager->request_mutex);
    return -1;
  }

  memcpy(new_request->request_data, request_data, request_len);
  new_request->request_len = request_len;

  srandom(time(NULL));

  // 设置请求属性
  new_request->sequence_id = (random()%0x10000);
  DEBUG_PRINTF("create sequence_id: %d\n", new_request->sequence_id);
  new_request->callback = callback;
  new_request->user_data = user_data;

  // 计算超时时间
  clock_gettime(CLOCK_MONOTONIC, &new_request->deadline);
  new_request->deadline.tv_sec += timeout_ms / 1000;
  new_request->deadline.tv_nsec += (timeout_ms % 1000) * 1000000;

  // 规范化时间
  if (new_request->deadline.tv_nsec >= 1000000000) {
    new_request->deadline.tv_sec += new_request->deadline.tv_nsec / 1000000000;
    new_request->deadline.tv_nsec %= 1000000000;
  }

  // 添加到待处理列表
  new_request->next = manager->pending_requests;
  manager->pending_requests = new_request;

  pthread_mutex_unlock(&manager->request_mutex);
  return new_request->sequence_id;
}

// 查找并移除待处理请求
static pending_request_t *find_and_remove_request(serial_manager_t *manager,
                                                  uint32_t sequence_id) {
  pthread_mutex_lock(&manager->request_mutex);

  pending_request_t **prev = &manager->pending_requests;
  pending_request_t *current = manager->pending_requests;

  while (current) {
    if (current->sequence_id == sequence_id) {
      *prev = current->next;
      pthread_mutex_unlock(&manager->request_mutex);
      return current;
    }
    prev = &current->next;
    current = current->next;
  }

  pthread_mutex_unlock(&manager->request_mutex);
  return NULL;
}

// 释放请求资源
static void free_request(pending_request_t *request) {
  if (request) {
    free(request->request_data);
    free(request);
  }
}

// 查找协议头
static int find_header(const uint8_t *data, size_t len) {
  if (len < 4)
    return -1;

  for (size_t i = 0; i <= len - 4; i++) {
    uint32_t magic = (data[i] << 24) | (data[i + 1] << 16) |
                     (data[i + 2] << 8) | data[i + 3];
    if (magic == HEADER_MAGIC) {
      return i;
    }
  }
  return -1;
}

// 处理接收到的数据
static void process_received_data(serial_manager_t *manager) {
  while (manager->buffer_used > 0) {
    switch (manager->parse_state) {
    case STATE_WAITING_HEADER: {
      DEBUG_PRINTF("wait header\n");
      int header_pos = find_header(manager->read_buffer, manager->buffer_used);
      if (header_pos >= 0) {
        // 找到头部，移动到长度字段
        size_t bytes_to_remove = header_pos + SYS_PKG_HEADER_LENGTH;
        if (bytes_to_remove < manager->buffer_used) {
          memmove(manager->read_buffer, manager->read_buffer + bytes_to_remove,
                  manager->buffer_used - bytes_to_remove);
          manager->buffer_used -= bytes_to_remove;
          manager->parse_state = STATE_READING_LENGTH;
        } else {
          manager->buffer_used = 0;
        }
      } else {
        // 没找到头部，清空缓冲区
        manager->buffer_used = 0;
      }
      break;
    }

    case STATE_READING_LENGTH: {
      DEBUG_PRINTF("reading length\n");
      if (manager->buffer_used >= SYS_PKG_LEN_LENGTH) {
        manager->expected_length =
            manager->read_buffer[0] | (manager->read_buffer[1] << 8);

        // 移动缓冲区，移除长度字段
        memmove(manager->read_buffer, manager->read_buffer + SYS_PKG_LEN_LENGTH,
                manager->buffer_used - SYS_PKG_LEN_LENGTH);
        manager->buffer_used -= SYS_PKG_LEN_LENGTH;
        manager->parse_state = STATE_READING_DATA;
      } else {
        return; // 等待更多数据
      }
      break;
    }

    case STATE_READING_DATA: {
      DEBUG_PRINTF("reading data, expected len: %lu\n",
                   manager->expected_length);
      if (manager->buffer_used >= manager->expected_length) {
        // 复制数据到当前包
        if (manager->expected_length <= manager->packet_size) {
          memcpy(manager->current_packet, manager->read_buffer,
                 manager->expected_length);

          // 移动缓冲区
          memmove(manager->read_buffer,
                  manager->read_buffer + manager->expected_length,
                  manager->buffer_used - manager->expected_length);
          manager->buffer_used -= manager->expected_length;
          manager->parse_state = STATE_READING_CHECKSUM;
        } else {
          // 包太大，重置状态
          manager->parse_state = STATE_WAITING_HEADER;
          manager->buffer_used = 0;
        }
      } else {
        return; // 等待更多数据
      }
      break;
    }

    case STATE_READING_CHECKSUM: {
      DEBUG_PRINTF("reading check\n");
      if (manager->buffer_used >= SYS_PKG_CHK_LENGTH) {
        uint8_t received_checksum = manager->read_buffer[0];
        uint8_t calculated_checksum = calculate_checksum(
            manager->current_packet, manager->expected_length);

        DEBUG_PRINTF("msg chk: %#2x chk: %#02x, pkg len: %lu\n",received_checksum, calculated_checksum, manager->expected_length);

        if (0 == ((received_checksum + calculated_checksum)%0x100)) {
          DEBUG_PRINTF("check ok\n");
          handle_complete_packet(manager, manager->current_packet,
                                 manager->expected_length);
        } else {
          fprintf(stderr, "Checksum error\n");
        }

        // 移动缓冲区，移除校验和
        memmove(manager->read_buffer, manager->read_buffer + SYS_PKG_CHK_LENGTH,
                manager->buffer_used - SYS_PKG_CHK_LENGTH);
        manager->buffer_used -= SYS_PKG_CHK_LENGTH;
        manager->parse_state = STATE_WAITING_HEADER;
      } else {
        return; // 等待更多数据
      }
      break;
    }
    }
  }
}

// 计算校验和（简单示例）
static uint16_t calculate_checksum(const uint8_t *data, size_t len) {
  uint16_t sum = 0;
  for (size_t i = 0; i < len; i++) {
    sum += data[i];
  }
  return sum%0x100;
}

// 处理串口输入
static void handle_serial_input(serial_manager_t *manager) {
  uint8_t buffer[512];
  ssize_t bytes_read;

  // 边缘触发模式下读取所有可用数据
  while ((bytes_read = read(manager->serial_fd, buffer, sizeof(buffer))) > 0) {
    // 检查缓冲区空间
    if (manager->buffer_used + bytes_read > manager->buffer_size) {
      // 缓冲区满，丢弃最旧的数据
      size_t overflow =
          (manager->buffer_used + bytes_read) - manager->buffer_size;
      memmove(manager->read_buffer, manager->read_buffer + overflow,
              manager->buffer_used - overflow);
      manager->buffer_used -= overflow;
    }

    // 添加新数据到缓冲区
    memcpy(manager->read_buffer + manager->buffer_used, buffer, bytes_read);
    manager->buffer_used += bytes_read;

    DEBUG_PRINTF("get recv: %lu\n", manager->buffer_used);
    // 处理接收到的数据
    process_received_data(manager);
  }

  if (bytes_read < 0 && errno != EAGAIN) {
    perror("read from serial");
  }
}

// 处理超时检查
static void handle_timeout_check(serial_manager_t *manager) {
  uint64_t expirations;
  read(manager->timer_fd, &expirations, sizeof(expirations));

  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);

  pthread_mutex_lock(&manager->request_mutex);

  pending_request_t **prev = &manager->pending_requests;
  pending_request_t *current = manager->pending_requests;

  while (current) {
    // 比较时间，处理超时请求
    if ((now.tv_sec > current->deadline.tv_sec) ||
        (now.tv_sec == current->deadline.tv_sec &&
         now.tv_nsec > current->deadline.tv_nsec)) {

      // 超时，执行回调
      if (current->callback) {
        current->callback(current->request_data, current->request_len, 1, current->user_data); // timeout=1
        DEBUG_PRINTF("timeout callback: req_len: %zu\n", current->request_len);
      }

      // 从列表中移除
      *prev = current->next;
      pending_request_t *to_free = current;
      current = current->next;
      free_request(to_free);
    } else {
      prev = &current->next;
      current = current->next;
    }
  }

  pthread_mutex_unlock(&manager->request_mutex);
}

// 事件循环线程函数
static void *event_loop_thread(void *arg) {
  serial_manager_t *manager = (serial_manager_t *)arg;
  struct epoll_event events[10];

  while (atomic_load(&manager->running)) {
    int num_events =
        epoll_wait(manager->epoll_fd, events, 10, 100); // 100ms超时

    if (num_events < 0) {
      if (errno == EINTR)
        continue;
      perror("epoll_wait");
      break;
    }

    for (int i = 0; i < num_events; i++) {
      if (events[i].data.fd == manager->serial_fd) {
        handle_serial_input(manager);
      } else if (events[i].data.fd == manager->timer_fd) {
        handle_timeout_check(manager);
      }
    }
  }

  return NULL;
}

// 处理完整的数据包
static void handle_complete_packet(serial_manager_t *manager,
                                   const uint8_t *packet, size_t len) {
  if (len < SYS_PKG_SEQUENCE_ID_LENGTH)
    return; // 至少需要序列号

  // 解析序列号（前2字节）
  uint16_t sequence_id = *((uint16_t*)packet);

  DEBUG_PRINTF("res: sequence_id: %d\n", sequence_id);

  // 查找对应的请求
  pending_request_t *request = find_and_remove_request(manager, sequence_id);
  if (request) {
    // 执行成功回调
    if (request->callback) {
      DEBUG_PRINTF("call back\n");
      request->callback(packet + SYS_PKG_SEQUENCE_ID_LENGTH,
                        len - SYS_PKG_SEQUENCE_ID_LENGTH, 0,
                        request->user_data); // timeout=0
    }
    free_request(request);
  } else {
    fprintf(stderr, "Orphaned response for sequence %u\n", sequence_id);
  }
}

// 发送异步请求
int serial_manager_send_request(serial_manager_handle handle,
                                const uint8_t *request_data, size_t request_len,
                                response_callback_t callback, void *user_data,
                                int timeout_ms) {

  serial_manager_t *manager = (serial_manager_t*)handle;
  if (!manager || !request_data || request_len == 0) {
    return -1;
  }

  uint8_t req_msg[IPMI_SYS_REQUEST_LEN] = {0};
  ((uint32_t *)req_msg)[0] = HEADER_MAGIC;
  ((uint16_t *)(&(req_msg[SYS_PKG_LEN_OFFSET])))[0] =
      SYS_PKG_REQ_MSG_LENGTH + SYS_PKG_SEQUENCE_ID_LENGTH;

  // 添加待处理请求
  int sequence_id = add_pending_request(manager, request_data, request_len,
                                        callback, user_data, timeout_ms);

  memcpy(&req_msg[SYS_PKG_SEQUENCE_ID_OFFSET], &sequence_id,
         SYS_PKG_SEQUENCE_ID_LENGTH);
  DEBUG_PRINTF("req: sequence_id: %d\n", sequence_id);
  if (sequence_id < 0) {
    return -1;
  }

  memcpy(&req_msg[SYS_PKG_MSG_OFFSET], request_data, SYS_PKG_REQ_MSG_LENGTH);

  req_msg[SYS_PKG_REQ_CHK_OFFSET] =
      get_check(&(req_msg[SYS_PKG_MSG_OFFSET]),
                SYS_PKG_REQ_MSG_LENGTH);

  DEBUG_PRINTF("REQUEST msg: ");
  for (size_t i = 0; i < IPMI_SYS_REQUEST_LEN; i++)
  {
    DEBUG_PRINTF("%#02x ", req_msg[i]);
  }
  DEBUG_PRINTF("\n");

  // 发送数据
  ssize_t bytes_written = write(manager->serial_fd, req_msg, IPMI_SYS_REQUEST_LEN);
  if (bytes_written != (ssize_t)IPMI_SYS_REQUEST_LEN) {
    // 发送失败，移除请求
    pending_request_t *request = find_and_remove_request(manager, sequence_id);
    if (request) {
      free_request(request);
    }
    return -1;
  }

  return sequence_id;
}

// 启动串口管理器
int serial_manager_start(serial_manager_t *manager) {
  if (!manager)
    return -1;

  // 初始化epoll
  if (serial_manager_init_epoll(manager) < 0) {
    return -1;
  }

  atomic_store(&manager->running, true);

  // 启动事件循环线程
  if (pthread_create(&manager->event_thread, NULL, event_loop_thread,
                     manager) != 0) {
    atomic_store(&manager->running, false);
    return -1;
  }

  return 0;
}

// 停止串口管理器
void serial_manager_stop(serial_manager_t *manager) {
  if (!manager)
    return;

  atomic_store(&manager->running, false);

  // 等待事件线程结束
  if (manager->event_thread) {
    pthread_join(manager->event_thread, NULL);
  }

  // 清理所有待处理请求
  pthread_mutex_lock(&manager->request_mutex);
  pending_request_t *current = manager->pending_requests;
  while (current) {
    pending_request_t *next = current->next;
    if (current->callback) {
      current->callback(NULL, 0, 1, current->user_data); // 通知超时
    }
    free_request(current);
    current = next;
  }
  manager->pending_requests = NULL;
  pthread_mutex_unlock(&manager->request_mutex);
}

// 销毁串口管理器
void serial_manager_destroy(serial_manager_t *manager) {
  if (!manager)
    return;

  serial_manager_stop(manager);

  if (manager->serial_fd >= 0) {
    close(manager->serial_fd);
  }
  if (manager->epoll_fd >= 0) {
    close(manager->epoll_fd);
  }
  if (manager->timer_fd >= 0) {
    close(manager->timer_fd);
  }

  free(manager->read_buffer);
  free(manager->current_packet);
  pthread_mutex_destroy(&manager->request_mutex);
  free(manager);
}

void sysInterface_com_close(serial_manager_handle handle)
{
    serial_manager_t *manager = (serial_manager_t*)handle;

    serial_manager_stop(manager);
    serial_manager_destroy(manager);
}

serial_manager_handle init_sysInterface_com(void)
{
    // 创建串口管理器
    serial_manager_t *manager = serial_manager_create(COM_NAME, COM_BAUDRATE);

  CREATE_SERIAL:
    if (!manager) {
      fprintf(stderr, "Failed to create serial manager, retry\n");
      manager = serial_manager_create(COM_NAME_BAK, COM_BAUDRATE);
      goto CREATE_SERIAL;
      
      return NULL;
    }

    // 启动管理器
    if (serial_manager_start(manager) < 0) {
      fprintf(stderr, "Failed to start serial manager\n");
      serial_manager_destroy(manager);
      return NULL;
    }

#if 0
    // 准备请求数据
    uint8_t request_data[] = {0x01, 0x02, 0x03, 0x04};

    // 发送异步请求
    int seq_id = serial_manager_send_request(
        manager, request_data, sizeof(request_data), response_callback,
        NULL,  // user_data
        5000); // 5秒超时

    if (seq_id < 0) {
      fprintf(stderr, "Failed to send request\n");
    } else {
      printf("Request sent with sequence ID: %d\n", seq_id);
    }

    // 主线程可以继续做其他工作
    sleep(10);

    // 清理
    serial_manager_stop(manager);
    serial_manager_destroy(manager);
#endif

    return manager;
}

static uint8_t get_check(uint8_t *const send_buf, uint16_t buf_len) {
  uint16_t sum = 0;
  uint8_t chk = 0;
  uint16_t i = 0;

  for (i = 0; i < buf_len; i++)
    sum += send_buf[i];

  chk = (0x100 - sum % 0x100);

  return chk;
}

// int main() {
//   // 创建串口管理器
//   serial_manager_t *manager = serial_manager_create(COM_NAME, 115200);
//   if (!manager) {
//     fprintf(stderr, "Failed to create serial manager\n");
//     return 1;
//   }

//   // 启动管理器
//   if (serial_manager_start(manager) < 0) {
//     fprintf(stderr, "Failed to start serial manager\n");
//     serial_manager_destroy(manager);
//     return 1;
//   }

//   // 准备请求数据
//   uint8_t request_data[] = {0x01, 0x02, 0x03, 0x04};

//   // 发送异步请求
//   int seq_id = serial_manager_send_request(
//       manager, request_data, sizeof(request_data), response_callback,
//       NULL,  // user_data
//       5000); // 5秒超时

//   if (seq_id < 0) {
//     fprintf(stderr, "Failed to send request\n");
//   } else {
//     printf("Request sent with sequence ID: %d\n", seq_id);
//   }

//   // 主线程可以继续做其他工作
//   sleep(10);

//   // 清理
//   serial_manager_stop(manager);
//   serial_manager_destroy(manager);

//   return 0;
// }