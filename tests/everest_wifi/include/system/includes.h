#pragma once
#include "generic/typedef.h"
#include <stdio.h>
typedef struct { int held; } OS_MUTEX;
typedef int OS_SEM;
#define OS_NO_ERR 0
int os_mutex_create(OS_MUTEX *);
int os_mutex_pend(OS_MUTEX *, int);
int os_mutex_post(OS_MUTEX *);
int os_sem_create(OS_SEM *, int);
int os_sem_post(OS_SEM *);
int os_sem_pend(OS_SEM *, int);
void os_time_dly(int);
int thread_fork(const char *, int, int, u32, int *, void (*)(void *), void *);
