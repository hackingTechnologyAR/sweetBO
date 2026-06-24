/*
 * 
 * Файл src/connection.h
 * 
 * Copyright 2026 Unknown <ar@arch>
 * 
 * Заголовочный файл, связывающий оба модуля 
 * и содержащий все макросы конфигурации сети.
 * 
 * 
 */ 

#ifndef CONNECTION_H
#define CONNECTION_H

#include <stdio.h>
#include <stdlib.h>
#include <arpa/inet.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <time.h>

#define MAX_EVENTS 64
#define BUFFER_SIZE 1024
#define CHUNK_SIZE 4
#define CONFIG_FILE "proxies.txt"

// Настройки тайм-аутов и повторов
#define TIMEOUT_CONNECT_MS 2500  
#define TIMEOUT_DATA_MS    1500  
#define EPOLL_TICK_MS      20    
#define MAX_RETRIES        3     

// Настройки бэкоффа
#define BACKOFF_BASE_MS    1000  
#define BACKOFF_MAX_MS     8000  

struct connection_context {
    int fd;
    char ip[INET_ADDRSTRLEN];
    int port;
    unsigned char payload[BUFFER_SIZE];
    size_t size;
    size_t offset;
    int connected;
    int is_waiting_retry;       
    long long last_activity_ms; 
    long long next_retry_time_ms; 
    int retry_count;            
    struct connection_context *next;
};

long long get_monotonic_time_ms(void);
int set_nonblocking(int sockfd);
void init_payload(struct connection_context *ctx);
int check_socket_error(int sockfd);
int start_connection(struct connection_context *ctx, int epoll_fd);
struct connection_context* load_proxies(const char *filename);
void close_connection(struct connection_context *ctx, int epoll_fd);
int schedule_retry(struct connection_context *ctx, int epoll_fd);
int process_timers(struct connection_context *head, int epoll_fd);
int handle_write(struct connection_context *ctx, int epoll_fd);

#endif // CONNECTION_H
