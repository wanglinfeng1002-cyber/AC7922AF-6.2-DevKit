#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if defined(CONFIG_CHIPMOE_TF_SYNC)
enum { WORKSPACE_TF_CHUNK_MAX = 65536 };
#else
enum { WORKSPACE_TF_CHUNK_MAX = 16384 };
#endif
bool workspace_tf_sync_valid_path(const char *path);
void workspace_tf_sync_start(void);
bool workspace_tf_format_allowed(uint32_t key, unsigned session);
void workspace_tf_confirm_format(uint32_t key, unsigned session);
bool workspace_tf_sync_busy(void);
bool workspace_tf_sync_active(void);
void workspace_tf_sync_on_unmount(void); /* Called with the SD mount lock held. */
void workspace_tf_sync_abort(void);
void workspace_tf_sync_disconnect(void);
void workspace_tf_sync_poll(unsigned session);
/* A nonzero result arms binary reception; other commands reply directly or via poll. */
size_t workspace_tf_sync_command(const char *cmd, unsigned session, uint32_t *crc);
/* Transfers ownership of the allocated chunk to the worker. */
void workspace_tf_sync_submit_chunk(uint8_t *data, size_t length, uint32_t crc);
uint32_t workspace_cdc_crc32(const void *data, size_t length);
