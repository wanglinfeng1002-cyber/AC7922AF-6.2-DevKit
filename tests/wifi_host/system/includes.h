#pragma once
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
typedef uint32_t u32;
typedef int OS_MUTEX;
typedef int OS_SEM;
#define OS_NO_ERR 0
void os_mutex_pend(OS_MUTEX *, int);
void os_mutex_post(OS_MUTEX *);
int os_mutex_create(OS_MUTEX *);
int os_sem_create(OS_SEM *, int);
void os_sem_pend(OS_SEM *, int);
void os_sem_post(OS_SEM *);
void os_time_dly(int);
u32 timer_get_ms(void);
int thread_fork(const char *, int, int, int, void *, void (*)(void *), void *);
