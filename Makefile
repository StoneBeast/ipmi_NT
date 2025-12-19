CC       = gcc
RM       = rm
EXE      = ipmi
OBJS     = ipmi.o com.o

# 1. 默认宏值
DEBUG_ENABLE ?= 0
COM_NAME ?= /dev/ttyFTX0
CFLAGS  += -DCOM_NAME=\"$(COM_NAME)\" -Wall -DDEBUG_ENABLE=$(DEBUG_ENABLE)

# 2. 线程库
LDFLAGS += -lpthread

# 3. 规则
$(EXE): $(OBJS)
	$(CC) -o $@ $^ $(LDFLAGS)

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	$(RM) $(EXE) $(OBJS)