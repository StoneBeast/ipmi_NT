CC       = gcc
RM       = rm -f
EXE      = ipmi

# ---------- 1. 用户可覆盖的开关 ----------
DEBUG_ENABLE ?= 0
COM_NAME     ?= /dev/ttyFTX0
USE_TEMP_DRV ?= 1

# ---------- 2. 固定宏 ----------
CFLAGS += -DCOM_NAME=\"$(COM_NAME)\" -DDEBUG_ENABLE=$(DEBUG_ENABLE) -Wall -I./lib

# ---------- 3. 基础源码（永远编译） ----------
SRCS = ipmi.c com.c

# ---------- 4. 条件加入库源码 ----------
ifeq ($(USE_TEMP_DRV),1)
  SRCS   += lib/tempDrv.c lib/regDrv/regDrv.c
  CFLAGS += -DUSE_TEMP_DRV=1
endif

OBJS = $(SRCS:%.c=%.o)

# ---------- 5. 链接 ----------
LDFLAGS += -lpthread

# ---------- 6. 规则 ----------
$(EXE): $(OBJS)
	$(CC) -o $@ $^ $(LDFLAGS)

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	$(RM) $(EXE) $(OBJS)

# ---------- 7. 调试打印 ----------
info:
	@echo SRCS=$(SRCS)
	@echo CFLAGS=$(CFLAGS)