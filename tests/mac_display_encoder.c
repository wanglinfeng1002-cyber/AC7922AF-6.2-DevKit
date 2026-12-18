#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "MacDisplayNative.h"
#include "smdp_parser.h"

static uint32_t bgra[452][1280];
static uint16_t screen[1280][452];
static unsigned commits, packets;

static void receive(const smdp_hdr_t *h, const uint8_t *data, void *ctx)
{
    ++packets;
    commits += (h->flags & SMDP_FLAG_COMMIT) != 0;
    if (h->cmd == SMDP_CMD_FRAME_RGB565) {
        for (unsigned row = 0; row < h->h; row++)
            memcpy(&screen[h->y + row][h->x], data + row*h->w*2, h->w*2);
    }
}

int main(void)
{
    MDEncoder *enc = md_encoder_create();
    assert(enc);
    static uint8_t payload[SMDP_MAX_PAYLOAD_BYTES];
    smdp_parser_t parser;
    smdp_parser_init(&parser, payload, sizeof(payload));
    md_encoded_frame_t info;
    for (unsigned i = 0; i < 104; ++i) {
        if (i == 1 || i == 2) {
            bgra[0][0] ^= 0xffffff;
            bgra[451][1279] ^= 0xffffff;
        } else if (i > 3) {
            bgra[(i * 47) % 452][(i * 97) % 1280] ^= 0xffffff;
            bgra[(i * 17) % 452][(i * 31) % 1280] ^= 0xffffff;
        }
        md_encoder_set_batch(enc, i >= 2);
        const uint8_t *bytes = md_encoder_process_bgra(enc, (uint8_t *)bgra, 1280, 452,
            sizeof(bgra[0]), 0, 80, false, true, &info);
        if (i == 3) {
            assert(!bytes && !info.has_update);
            continue;
        }
        assert(bytes && info.has_update);
        commits = packets = 0;
        for (unsigned off = 0; off < info.packet_bytes; off += 13) {
            unsigned n = info.packet_bytes - off;
            smdp_parser_feed(&parser, bytes+off, n > 13 ? 13 : n, receive, NULL);
            if (n > 13) assert(!commits);
        }
        assert(commits == 1 && !parser.invalid_headers && !parser.resync_bytes);
        if (i < 2) {
            assert(info.cmd == MD_CMD_FRAME_JPEG);
            if (i == 1) printf("legacy=%u ", info.packet_bytes);
        } else {
            assert(info.cmd == MD_CMD_FRAME_RGB565);
            if (i == 2) {
                assert(packets == 2 && info.packet_bytes == 56);
                printf("batch=%u\n", info.packet_bytes);
            }
            for (unsigned y = 0; y < 452; ++y)
                for (unsigned x = 0; x < 1280; ++x)
                    assert(screen[x][451-y] == (bgra[y][x] ? 0xffff : 0));
        }
    }
    md_encoder_destroy(enc);
    puts("ENCODER_OK");
}
