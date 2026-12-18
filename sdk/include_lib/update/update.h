#ifndef _UPDATE_H_
#define _UPDATE_H_

#include "sd_upgrade_impl.h"

extern void *update_malloc(size_t size);
extern void *update_calloc(size_t nmemb, size_t size);
extern void *update_zalloc(size_t size);
extern void *update_realloc(void *ptr, size_t size);
extern void  update_free(void *ptr);

#endif
