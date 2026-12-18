#include "smdp_parser.h"
#include <string.h>

static const uint8_t k_magic_bytes[4] = { 'S', 'M', 'D', 'P' };

void smdp_parser_init(smdp_parser_t *parser, uint8_t *payload_buf, size_t payload_cap)
{
    if (!parser) {
        return;
    }
    memset(parser, 0, sizeof(*parser));
    parser->payload_buf = payload_buf;
    parser->payload_cap = payload_cap;
}

void smdp_parser_reset(smdp_parser_t *parser)
{
    if (!parser) {
        return;
    }
    parser->hdr_pos = 0;
    parser->payload_pos = 0;
    parser->in_payload = false;
}

bool smdp_header_is_valid(const smdp_hdr_t *hdr, size_t max_payload)
{
    if (!hdr) {
        return false;
    }
    if (hdr->magic != SMDP_MAGIC_HOST || hdr->version != SMDP_PROTO_VERSION) {
        return false;
    }
    if (hdr->payload_len > max_payload) {
        return false;
    }

    if ((hdr->cmd == SMDP_CMD_FRAME_JPEG || hdr->cmd == SMDP_CMD_FRAME_RGB565) &&
        (hdr->flags & SMDP_FLAG_FULL_SYNC) &&
        (hdr->x || hdr->y || hdr->w != SMDP_PANEL_W || hdr->h != SMDP_PANEL_H)) {
        return false;
    }

    switch (hdr->cmd) {
    case SMDP_CMD_FRAME_JPEG:
        if (hdr->w == 0 || hdr->h == 0) {
            return false;
        }
        if ((uint32_t)hdr->x + hdr->w > SMDP_PANEL_W ||
            (uint32_t)hdr->y + hdr->h > SMDP_PANEL_H) {
            return false;
        }
        return hdr->payload_len >= 4u;

    case SMDP_CMD_FRAME_RGB565:
        if (hdr->w == 0 || hdr->h == 0) {
            return false;
        }
        if ((uint32_t)hdr->x + hdr->w > SMDP_PANEL_W ||
            (uint32_t)hdr->y + hdr->h > SMDP_PANEL_H) {
            return false;
        }
        return hdr->payload_len == (uint32_t)hdr->w * (uint32_t)hdr->h * 2u;

    case SMDP_CMD_SET_CONFIG:
        return hdr->payload_len == sizeof(smdp_config_payload_t);

    case SMDP_CMD_PING:
        return hdr->payload_len == 0u;

    case SMDP_CMD_CLEAR:
        return hdr->payload_len == 0u || hdr->payload_len == 2u;

    case SMDP_CMD_SET_WIFI:
        return hdr->payload_len == sizeof(smdp_wifi_config_t);

    default:
        return false;
    }
}

/* Shift header buffer left to find the next potential 'S','M','D','P' prefix. */
static void smdp_shift_to_next_magic(smdp_parser_t *parser)
{
    size_t len = parser->hdr_pos;
    for (size_t shift = 1; shift < len; ++shift) {
        size_t rem = len - shift;
        size_t cmp = rem < 4u ? rem : 4u;
        if (memcmp(parser->hdr_buf + shift, k_magic_bytes, cmp) == 0) {
            memmove(parser->hdr_buf, parser->hdr_buf + shift, rem);
            parser->hdr_pos = rem;
            parser->resync_bytes += (uint32_t)shift;
            return;
        }
    }
    parser->resync_bytes += (uint32_t)len;
    parser->hdr_pos = 0;
}

void smdp_parser_feed(smdp_parser_t *parser, const uint8_t *data, size_t len,
                      smdp_packet_cb_t cb, void *user)
{
    if (!parser || !data || len == 0) {
        return;
    }

    size_t offset = 0;
    while (offset < len) {
        if (parser->in_payload) {
            size_t need = parser->cur_hdr.payload_len - parser->payload_pos;
            size_t take = len - offset;
            if (take > need) {
                take = need;
            }
            if (parser->payload_buf && take > 0) {
                memcpy(parser->payload_buf + parser->payload_pos, data + offset, take);
            }
            parser->payload_pos += take;
            offset += take;

            if (parser->payload_pos == parser->cur_hdr.payload_len) {
                parser->in_payload = false;
                parser->packets_ok++;
                if (cb) {
                    cb(&parser->cur_hdr, parser->payload_buf, user);
                }
            }
            continue;
        }

        /* Sync on the 4-byte magic prefix before buffering the rest of header. */
        if (parser->hdr_pos < 4u) {
            uint8_t byte = data[offset++];
            if (byte == k_magic_bytes[parser->hdr_pos]) {
                parser->hdr_buf[parser->hdr_pos++] = byte;
            } else if (byte == k_magic_bytes[0]) {
                parser->resync_bytes += (uint32_t)parser->hdr_pos;
                parser->hdr_buf[0] = byte;
                parser->hdr_pos = 1u;
            } else {
                parser->resync_bytes += (uint32_t)parser->hdr_pos + 1u;
                parser->hdr_pos = 0u;
            }
            continue;
        }

        size_t need = sizeof(smdp_hdr_t) - parser->hdr_pos;
        size_t take = len - offset;
        if (take > need) {
            take = need;
        }
        memcpy(parser->hdr_buf + parser->hdr_pos, data + offset, take);
        parser->hdr_pos += take;
        offset += take;

        if (parser->hdr_pos < sizeof(smdp_hdr_t)) {
            continue;
        }

        smdp_hdr_t hdr;
        memcpy(&hdr, parser->hdr_buf, sizeof(hdr));
        if (!smdp_header_is_valid(&hdr, parser->payload_cap)) {
            parser->invalid_headers++;
            smdp_shift_to_next_magic(parser);
            continue;
        }

        parser->hdr_pos = 0;
        parser->cur_hdr = hdr;
        if (hdr.payload_len == 0) {
            parser->packets_ok++;
            if (cb) {
                cb(&parser->cur_hdr, NULL, user);
            }
        } else {
            parser->payload_pos = 0;
            parser->in_payload = true;
        }
    }
}
