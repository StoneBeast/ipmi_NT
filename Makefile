CC = gcc
RM = rm
EXE = ipmi
OBJS = ipmi.o com.o
$(EXE): $(OBJS)
	$(CC) -o  $@ $^
%.o: %.c
	$(CC) -o $@ -c $^
clean:
	$(RM) $(EXE) $(OBJS)