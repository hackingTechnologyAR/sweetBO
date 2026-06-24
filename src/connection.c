/*
 * Файл src/connection.c
 * 
 * Copyright 2026 Unknown <ar@arch>
 * 
 * Файл src/connection.cЗдесь сосредоточена вся сетевая логика, 
 * работа со временем, 
 * конечный автомат отправки данных 
 * и управление повторными попытками.
 * 
 */

#include "connection.h"
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <fcntl.h>
#include <errno.h>

long long get_monotonic_time_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) == -1) {
        return 0;
    }
    return ((long long)ts.tv_sec * 1000LL) + (ts.tv_nsec / 1000000LL);
}

int set_nonblocking(int sockfd) {
    int flags = fcntl(sockfd, F_GETFL, 0);
    if (flags == -1) return -1;
    return fcntl(sockfd, F_SETFL, flags | O_NONBLOCK);
}

void init_payload(struct connection_context *ctx) {
    unsigned char raw_data[] = "\x90\x90\x90\x90\x41\x41\x41\x41\x90";
    size_t raw_len = sizeof(raw_data) - 1;
    unsigned char key = 0xAA;

    for (size_t i = 0; i < raw_len; i++) {
        ctx->payload[i] = raw_data[i] ^ key;
    }
    ctx->size = raw_len;
    ctx->offset = 0;
    ctx->connected = 0;
    ctx->is_waiting_retry = 0;
    ctx->fd = -1;
    ctx->last_activity_ms = get_monotonic_time_ms();
    ctx->next_retry_time_ms = 0;
}

int check_socket_error(int sockfd) {
    int error = 0;
    socklen_t len = sizeof(error);
    if (getsockopt(sockfd, SOL_SOCKET, SO_ERROR, &error, &len) < 0) return -1;
    return (error == 0) ? 0 : -1;
}

int start_connection(struct connection_context *ctx, int epoll_fd) {
    ctx->fd = socket(AF_INET, SOCK_STREAM, 0);
    if (ctx->fd < 0) {
        perror("Ошибка создания сокета");
        return -1;
    }

    if (set_nonblocking(ctx->fd) == -1) {
        close(ctx->fd);
        ctx->fd = -1;
        return -1;
    }

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(ctx->port);
    if (inet_pton(AF_INET, ctx->ip, &addr.sin_addr) <= 0) {
        fprintf(stderr, "Неверный IP-адрес: %s\n", ctx->ip);
        close(ctx->fd);
        ctx->fd = -1;
        return -1;
    }

    ctx->last_activity_ms = get_monotonic_time_ms(); 
    int res = connect(ctx->fd, (struct sockaddr *)&addr, sizeof(addr));
    if (res < 0 && errno != EINPROGRESS) {
        close(ctx->fd);
        ctx->fd = -1;
        return -1;
    }

    struct epoll_event ev;
    ev.events = EPOLLOUT | EPOLLET | EPOLLRDHUP;
    ev.data.ptr = ctx; 

    if (epoll_ctl(epoll_fd, EPOLL_CTL_ADD, ctx->fd, &ev) == -1) {
        perror("Ошибка epoll_ctl ADD");
        close(ctx->fd);
        ctx->fd = -1;
        return -1;
    }

    if (ctx->retry_count == 0) {
        printf("[+] Подключение к %s:%d инициализировано (FD: %d)\n", ctx->ip, ctx->port, ctx->fd);
    } else {
        printf("[🔄] Повторная попытка %d/%d для %s:%d (FD: %d)\n", ctx->retry_count, MAX_RETRIES, ctx->ip, ctx->port, ctx->fd);
    }
    return 0;
}

struct connection_context* load_proxies(const char *filename) {
    FILE *file = fopen(filename, "r");
    if (!file) {
        perror("Не удалось открыть файл конфигурации");
        return NULL;
    }

    struct connection_context *head = NULL;
    struct connection_context *tail = NULL;
    char ip[INET_ADDRSTRLEN];
    int port;

    while (fscanf(file, "%15s %d", ip, &port) == 2) {
        struct connection_context *ctx = malloc(sizeof(struct connection_context));
        if (!ctx) {
            perror("Ошибка выделения памяти");
            break;
        }
        strncpy(ctx->ip, ip, INET_ADDRSTRLEN);
        ctx->port = port;
        init_payload(ctx);
        ctx->retry_count = 0;
        ctx->next = NULL;

        if (!head) {
            head = ctx;
            tail = ctx;
        } else {
            tail->next = ctx;
            tail = ctx;
        }
    }
    fclose(file);
    return head;
}

void close_connection(struct connection_context *ctx, int epoll_fd) {
    if (ctx->fd != -1) {
        epoll_ctl(epoll_fd, EPOLL_CTL_DEL, ctx->fd, NULL);
        close(ctx->fd);
        printf("[-] Соединение с %s:%d закрыто (FD: %d)\n", ctx->ip, ctx->port, ctx->fd);
        ctx->fd = -1;
    }
}

int schedule_retry(struct connection_context *ctx, int epoll_fd) {
    close_connection(ctx, epoll_fd); 
    
    if (ctx->retry_count >= MAX_RETRIES) {
        fprintf(stderr, "[❌] Превышено максимальное число попыток (%d) для %s:%d. Узел исключен.\n", MAX_RETRIES, ctx->ip, ctx->port);
        return -1; 
    }

    ctx->retry_count++;
    ctx->offset = 0;       
    ctx->connected = 0;    

    long long delay = BACKOFF_BASE_MS * (1 << (ctx->retry_count - 1));
    if (delay > BACKOFF_MAX_MS) {
        delay = BACKOFF_MAX_MS;
    }

    long long jitter = rand() % 300;
    delay += jitter;

    ctx->is_waiting_retry = 1;
    ctx->next_retry_time_ms = get_monotonic_time_ms() + delay;

    printf("[⏳] Узел %s:%d ушел на задержку перед ретраем на %lld мс\n", ctx->ip, ctx->port, delay);
    return 1; 
}

int process_timers(struct connection_context *head, int epoll_fd) {
    long long now = get_monotonic_time_ms();
    struct connection_context *curr = head;
    int change_in_active = 0;

    while (curr) {
        if (curr->is_waiting_retry) {
            if (now >= curr->next_retry_time_ms) {
                curr->is_waiting_retry = 0;
                if (start_connection(curr, epoll_fd) != 0) {
                    change_in_active--; 
                }
            }
        }
        else if (curr->fd != -1) {
            long long diff = now - curr->last_activity_ms;
            int trigger_retry = 0;
            
            if (!curr->connected && diff >= TIMEOUT_CONNECT_MS) {
                fprintf(stderr, "[⏰] Тайм-аут коннекта: %s:%d не ответил за %d мс.\n", curr->ip, curr->port, TIMEOUT_CONNECT_MS);
                trigger_retry = 1;
            } 
            else if (curr->connected && diff >= TIMEOUT_DATA_MS) {
                fprintf(stderr, "[⏰] Тайм-аут передачи: %s:%d завис на %d мс.\n", curr->ip, curr->port, TIMEOUT_DATA_MS);
                trigger_retry = 1;
            }

            if (trigger_retry) {
                int res = schedule_retry(curr, epoll_fd);
                if (res < 0) {
                    change_in_active--; 
                }
            }
        }
        curr = curr->next;
    }
    return change_in_active; 
}

int handle_write(struct connection_context *ctx, int epoll_fd) {
    ctx->last_activity_ms = get_monotonic_time_ms(); 

    if (!ctx->connected) {
        if (check_socket_error(ctx->fd) < 0) {
            fprintf(stderr, "[!] Ошибка асинхронного подключения к %s:%d\n", ctx->ip, ctx->port);
            return -1; 
        }
        ctx->connected = 1;
        printf("[*] Успешно подключено к %s:%d\n", ctx->ip, ctx->port);
    }

    while (ctx->offset < ctx->size) {
        size_t remaining = ctx->size - ctx->offset;
        size_t to_send = (remaining > CHUNK_SIZE) ? CHUNK_SIZE : remaining;

        ssize_t sent = send(ctx->fd, ctx->payload + ctx->offset, to_send, MSG_NOSIGNAL);
        if (sent < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                return 0; 
            }
            perror("Ошибка отправки данных (send)");
            return -1;
        }
        ctx->offset += sent;
        ctx->last_activity_ms = get_monotonic_time_ms(); 
        printf("[->] Отправлено %zd байт на %s:%d (Всего: %zd/%zd)\n", 
               sent, ctx->ip, ctx->port, ctx->offset, ctx->size);
    }

    if (ctx->offset >= ctx->size) {
        printf("[✅] Пакет успешно передан целиком для %s:%d\n", ctx->ip, ctx->port);
        struct epoll_event ev;
        ev.events = EPOLLIN | EPOLLET | EPOLLRDHUP;
        ev.data.ptr = ctx;
        epoll_ctl(epoll_fd, EPOLL_CTL_MOD, ctx->fd, &ev);
    }
    return 0;
}


