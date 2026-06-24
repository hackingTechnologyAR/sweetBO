/*
 * Файл src/main.c
 * 
 * Copyright 2026 Unknown <ar@arch>
 * 
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 * 
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 * 
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston,
 * MA 02110-1301, USA.
 * 
 * Здесь находится точка входа приложения, 
 * инициализация signalfd 
 * для безопасной обработки сигналов ядра ОС Linux 
 * и главный цикл обработки событий.
 * 
 */
 
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/signalfd.h>
#include <signal.h>
#include <errno.h>
#include <time.h>
#include "connection.h" 

int main(void) {
    srand(time(NULL)); 

    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGINT);
    sigaddset(&mask, SIGTERM);

    if (sigprocmask(SIG_BLOCK, &mask, NULL) == -1) {
        perror("sigprocmask");
        return EXIT_FAILURE;
    }

    int sig_fd = signalfd(-1, &mask, SFD_NONBLOCK);
    if (sig_fd < 0) {
        perror("signalfd");
        return EXIT_FAILURE;
    }

    int epoll_fd = epoll_create1(0);
    if (epoll_fd < 0) {
        perror("epoll_create1");
        close(sig_fd);
        return EXIT_FAILURE;
    }

    struct epoll_event sig_ev;
    sig_ev.events = EPOLLIN;
    sig_ev.data.ptr = &sig_fd; 
    if (epoll_ctl(epoll_fd, EPOLL_CTL_ADD, sig_fd, &sig_ev) == -1) {
        perror("epoll_ctl signalfd");
        close(epoll_fd);
        close(sig_fd);
        return EXIT_FAILURE;
    }

    struct connection_context *head = load_proxies(CONFIG_FILE);
    if (!head) {
        fprintf(stderr, "Нет доступных хостов в файле %s\n", CONFIG_FILE);
        close(epoll_fd);
        close(sig_fd);
        return EXIT_FAILURE;
    }

    struct connection_context *curr = head;
    int active_connections = 0;
    while (curr) {
        if (start_connection(curr, epoll_fd) == 0) {
            active_connections++;
        }
        curr = curr->next;
    }

    struct epoll_event events[MAX_EVENTS];
    int running = 1;

    printf("[*] Асинхронный цикл epoll запущен. Активных хостов: %d\n", active_connections);

    while (running && active_connections > 0) {
        int nfds = epoll_wait(epoll_fd, events, MAX_EVENTS, EPOLL_TICK_MS);
        
        if (nfds < 0) {
            if (errno == EINTR) continue;
            perror("epoll_wait");
            break;
        }

        if (nfds == 0) {
            active_connections += process_timers(head, epoll_fd);
            continue;
        }

        for (int i = 0; i < nfds; i++) {
            if (events[i].data.ptr == &sig_fd) {
                struct signalfd_siginfo fdsi;
                if (read(sig_fd, &fdsi, sizeof(fdsi)) > 0) {
                    printf("\n[!] Получен сигнал %d. Завершение работы...\n", fdsi.ssi_signo);
                    running = 0;
                    break;
                }
            }

            struct connection_context *ctx = (struct connection_context *)events[i].data.ptr;

            if (events[i].events & (EPOLLERR | EPOLLHUP | EPOLLRDHUP)) {
                int res = schedule_retry(ctx, epoll_fd);
                if (res < 0) {
                    active_connections--;
                }
                continue;
            }

            if (events[i].events & EPOLLOUT) {
                if (handle_write(ctx, epoll_fd) < 0) {
                    int res = schedule_retry(ctx, epoll_fd);
                    if (res < 0) {
                        active_connections--;
                    }
                }
            }

            if (events[i].events & EPOLLIN) {
                char dummy_buf[BUFFER_SIZE];
                ssize_t n = recv(ctx->fd, dummy_buf, sizeof(dummy_buf) - 1, 0);
                if (n > 0) {
                    dummy_buf[n] = '\0';
                    printf("[<-] Ответ от %s:%d: %s\n", ctx->ip, ctx->port, dummy_buf);
                    ctx->last_activity_ms = get_monotonic_time_ms(); 
                } else if (n == 0 || (n < 0 && errno != EAGAIN)) {
                    int res = schedule_retry(ctx, epoll_fd);
                    if (res < 0) {
                        active_connections--;
                    }
                }
            }
        }

        active_connections += process_timers(head, epoll_fd);
    }

    printf("[*] Очистка ресурсов...\n");
    curr = head;
    while (curr) {
        struct connection_context *tmp = curr->next;
        if (curr->fd != -1) {
            close_connection(curr, epoll_fd);
        }
        free(curr);
        curr = tmp;
    }

    close(epoll_fd);
    close(sig_fd);
    printf("[+] Работа программы завершена.\n");
    return EXIT_SUCCESS;
}































 
 
 
 
 
 
 
 
 
 
 
 
 
 
 
 



