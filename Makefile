


CC = gcc
CFLAGS = -Wall -Wextra -Werror -O2 -Iinclude
TARGET = async_client
SRCS = src/main.c src/connection.c
OBJS = $(SRCS:.c=.o)

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $(TARGET) $(OBJS)

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) $(TARGET)

.PHONY: all clean




