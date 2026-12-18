#ifndef SMDP_PARSER_H
#define SMDP_PARSER_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "smdp_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*smdp_packet_cb_t)(const smdp_hdr_t *hdr, const uint8_t *payload, void *user);

typedef struct {
    uint8_t  hdr_buf[sizeof(smdp_hdr_t)];
    size_t   hdr_pos;
    smdp_hdr_t cur_hdr;
    uint8_t *payload_buf;
    size_t   payload_cap;
    size_t   payload_pos;
    bool     in_payload;
    uint32_t packets_ok;
    uint32_t resync_bytes;
    uint32_t invalid_headers;
} smdp_parser_t;

void smdp_parser_init(smdp_parser_t *parser, uint8_t *payload_buf, size_t payload_cap);
void smdp_parser_reset(smdp_parser_t *parser);
bool smdp_header_is_valid(const smdp_hdr_t *hdr, size_t max_payload);
void smdp_parser_feed(smdp_parser_t *parser, const uint8_t *data, size_t len,
                      smdp_packet_cb_t cb, void *user);

#ifdef __cplusplus
}
#endif

#endif /* SMDP_PARSER_H */
