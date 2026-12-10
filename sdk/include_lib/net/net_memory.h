#ifndef _NET_MEMORY_H_
#define _NET_MEMORY_H_

#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>
#include <stdarg.h>

void *net_malloc(size_t size);
void *net_calloc(size_t nmemb, size_t size);
void *net_realloc(void *rmem, size_t newsize);
void *net_zalloc(size_t size);
void net_free(void *ptr);
char *net_strdup(const char *s);
int net_asprintf(char **ret, const char *format, ...);

#ifdef __cplusplus
}
#endif

#endif /* _NET_MEMORY_H_ */
