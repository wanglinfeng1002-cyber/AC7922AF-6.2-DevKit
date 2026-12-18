#import <Foundation/Foundation.h>
#import <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include <libusb.h>
#include <turbojpeg.h>
#include "MacDisplayNative.h"

/* ---------------- Private CoreGraphics CGVirtualDisplay declarations ---------------- */

@interface CGVirtualDisplayMode : NSObject
@property(readonly, nonatomic) unsigned int width;
@property(readonly, nonatomic) unsigned int height;
@property(readonly, nonatomic) double refreshRate;
- (instancetype)initWithWidth:(unsigned int)width
                       height:(unsigned int)height
                  refreshRate:(double)refreshRate;
@end

@interface CGVirtualDisplaySettings : NSObject
@property(nonatomic) unsigned int hiDPI;
@property(retain, nonatomic) NSArray<CGVirtualDisplayMode *> *modes;
- (instancetype)init;
@end

@interface CGVirtualDisplayDescriptor : NSObject
@property(retain, nonatomic) dispatch_queue_t queue;
@property(retain, nonatomic) NSString *name;
@property(nonatomic) unsigned int maxPixelsWide;
@property(nonatomic) unsigned int maxPixelsHigh;
@property(nonatomic) CGSize sizeInMillimeters;
@property(nonatomic) unsigned int serialNum;
@property(nonatomic) unsigned int productID;
@property(nonatomic) unsigned int vendorID;
@property(nonatomic) CGPoint redPrimary;
@property(nonatomic) CGPoint greenPrimary;
@property(nonatomic) CGPoint bluePrimary;
@property(nonatomic) CGPoint whitePoint;
@property(copy, nonatomic) void (^terminationHandler)(id, id);
- (instancetype)init;
- (void)setDispatchQueue:(dispatch_queue_t)queue;
@end

@interface CGVirtualDisplay : NSObject
@property(readonly, nonatomic) CGDirectDisplayID displayID;
- (instancetype)initWithDescriptor:(CGVirtualDisplayDescriptor *)descriptor;
- (BOOL)applySettings:(CGVirtualDisplaySettings *)settings;
@end

struct MDVirtualDisplayHandle {
    void *display_ref; /* Retained CGVirtualDisplay */
    uint32_t display_id;
};

MDVirtualDisplayHandle *md_virtual_display_create(uint32_t width,
                                                  uint32_t height,
                                                  double refresh_hz,
                                                  bool hi_dpi,
                                                  const char *name)
{
    @autoreleasepool {
        Class descCls = NSClassFromString(@"CGVirtualDisplayDescriptor");
        Class dispCls = NSClassFromString(@"CGVirtualDisplay");
        Class settingsCls = NSClassFromString(@"CGVirtualDisplaySettings");
        Class modeCls = NSClassFromString(@"CGVirtualDisplayMode");
        if (!descCls || !dispCls || !settingsCls || !modeCls) {
            return NULL;
        }

        CGVirtualDisplayDescriptor *desc = [[descCls alloc] init];
        if ([desc respondsToSelector:@selector(setDispatchQueue:)]) {
            [desc setDispatchQueue:dispatch_get_main_queue()];
        } else {
            desc.queue = dispatch_get_main_queue();
        }
        desc.name = name ? [NSString stringWithUTF8String:name] : @"Sila Mac Display";
        desc.vendorID = MD_USB_VID;
        desc.productID = MD_USB_PID;
        desc.serialNum = 0x4D44u;
        uint32_t pixW = hi_dpi ? (width * 2u) : width;
        uint32_t pixH = hi_dpi ? (height * 2u) : height;
        uint32_t maxDim = pixW > pixH ? pixW : pixH;
        desc.maxPixelsWide = maxDim;
        desc.maxPixelsHigh = maxDim;
        /* Desktop-friendly physical dimension ratio (1280:452 -> 300x106 mm) */
        desc.sizeInMillimeters = CGSizeMake(300.0, 106.0);
        desc.redPrimary = CGPointMake(0.6797, 0.3203);
        desc.greenPrimary = CGPointMake(0.2559, 0.6983);
        desc.bluePrimary = CGPointMake(0.1494, 0.0557);
        desc.whitePoint = CGPointMake(0.3125, 0.3291);

        CGVirtualDisplay *display = [[dispCls alloc] initWithDescriptor:desc];
        if (!display || display.displayID == 0) {
            return NULL;
        }

        CGVirtualDisplaySettings *settings = [[settingsCls alloc] init];
        settings.hiDPI = hi_dpi ? 1u : 0u;
        CGVirtualDisplayMode *mode = [[modeCls alloc] initWithWidth:pixW
                                                             height:pixH
                                                        refreshRate:refresh_hz];
        settings.modes = @[ mode ];
        if (![display applySettings:settings]) {
            return NULL;
        }

        MDVirtualDisplayHandle *h = (MDVirtualDisplayHandle *)calloc(1, sizeof(*h));
        if (!h) {
            return NULL;
        }
        h->display_id = (uint32_t)display.displayID;
        h->display_ref = (__bridge_retained void *)display;
        return h;
    }
}

uint32_t md_virtual_display_id(MDVirtualDisplayHandle *handle)
{
    return handle ? handle->display_id : 0u;
}

bool md_virtual_display_configure_extended(uint32_t display_id, int placement)
{
    if (display_id == 0u) {
        return false;
    }
    CGDirectDisplayID did = (CGDirectDisplayID)display_id;
    CGDirectDisplayID mainID = CGMainDisplayID();

    CGDisplayConfigRef cfg = NULL;
    if (CGBeginDisplayConfiguration(&cfg) != kCGErrorSuccess || !cfg) {
        return false;
    }

    /* Always enforce Extended Desktop mode (never mirror main display). */
    bool needs_commit = false;
    if (CGDisplayMirrorsDisplay(did) != kCGNullDirectDisplay) {
        CGConfigureDisplayMirrorOfDisplay(cfg, did, kCGNullDirectDisplay);
        needs_commit = true;
    }
    if (mainID != did && CGDisplayMirrorsDisplay(mainID) == did) {
        CGConfigureDisplayMirrorOfDisplay(cfg, mainID, kCGNullDirectDisplay);
        needs_commit = true;
    }

    if (mainID != did && placement != MD_PLACEMENT_AUTO) {
        CGRect mainBounds = CGDisplayBounds(mainID);
        CGRect curBounds = CGDisplayBounds(did);
        int32_t w = (int32_t)(curBounds.size.width > 0 ? curBounds.size.width : MD_LOGICAL_W);
        int32_t h = (int32_t)(curBounds.size.height > 0 ? curBounds.size.height : MD_LOGICAL_H);
        int32_t mx = (int32_t)mainBounds.origin.x;
        int32_t my = (int32_t)mainBounds.origin.y;
        int32_t mw = (int32_t)mainBounds.size.width;
        int32_t mh = (int32_t)mainBounds.size.height;

        int32_t ox = mx + (mw - w) / 2;
        int32_t oy = my + mh;
        if (placement == MD_PLACEMENT_RIGHT) {
            ox = mx + mw;
            oy = my + (mh - h) / 2;
        } else if (placement == MD_PLACEMENT_LEFT) {
            ox = mx - w;
            oy = my + (mh - h) / 2;
        }
        CGConfigureDisplayOrigin(cfg, did, ox, oy);
        needs_commit = true;
    }

    if (!needs_commit) {
        CGCancelDisplayConfiguration(cfg);
        return true;
    }

    CGError err = CGCompleteDisplayConfiguration(cfg, kCGConfigurePermanently);
    return err == kCGErrorSuccess;
}

typedef int (*SLSSetDisplayRotationFn)(CGDirectDisplayID, int);

bool md_virtual_display_set_rotation(uint32_t display_id, int degrees)
{
    if (display_id == 0u) {
        return false;
    }
    int norm = ((degrees % 360) + 360) % 360;
    if (norm != 0 && norm != 90 && norm != 180 && norm != 270) {
        norm = 0;
    }
    static SLSSetDisplayRotationFn s_set_rot = NULL;
    static bool s_loaded = false;
    if (!s_loaded) {
        s_loaded = true;
        void *sl = dlopen("/System/Library/PrivateFrameworks/SkyLight.framework/SkyLight", RTLD_LAZY);
        if (sl) {
            s_set_rot = (SLSSetDisplayRotationFn)dlsym(sl, "SLSSetDisplayRotation");
        }
    }
    if (!s_set_rot) {
        return false;
    }
    return s_set_rot((CGDirectDisplayID)display_id, norm) == 0;
}

void md_virtual_display_destroy(MDVirtualDisplayHandle *handle)
{
    if (!handle) {
        return;
    }
    @autoreleasepool {
        if (handle->display_ref) {
            CGVirtualDisplay *display = (__bridge_transfer CGVirtualDisplay *)handle->display_ref;
            (void)display;
            handle->display_ref = NULL;
        }
    }
    free(handle);
}

/* ---------------- Rotation, Dirty Rect & Hybrid RGB565 / JPEG Encoder ---------------- */

#define MD_RGB565_DIRTY_MAX_PIXELS 42000u
#define MD_PAD_W_MAX               464u

struct MDEncoder {
    tjhandle tj;
    uint32_t *cur_phys;     /* 452 x 1280 BGRA in physical orientation */
    uint32_t *prev_phys;    /* Previous physical frame for dirty rect diff */
    uint32_t *jpeg_scratch; /* Padded 16-aligned BGRA crop for tjCompress2 */
    uint8_t  *packet_buf;   /* Header + payload buffer */
    bool      has_prev;
    bool      batch;
};

MDEncoder *md_encoder_create(void)
{
    MDEncoder *enc = (MDEncoder *)calloc(1, sizeof(*enc));
    if (!enc) {
        return NULL;
    }
    enc->tj = tjInitCompress();
    enc->cur_phys = (uint32_t *)malloc((size_t)MD_PANEL_W * MD_PANEL_H * sizeof(uint32_t));
    enc->prev_phys = (uint32_t *)malloc((size_t)MD_PANEL_W * MD_PANEL_H * sizeof(uint32_t));
    enc->jpeg_scratch = (uint32_t *)malloc((size_t)MD_PAD_W_MAX * MD_PANEL_H * sizeof(uint32_t));
    /* TJFLAG_NOREALLOC needs space for the codec's worst-case padded frame. */
    size_t jpeg_cap = tjBufSize(MD_PAD_W_MAX, MD_PANEL_H, TJSAMP_420);
    enc->packet_buf = (uint8_t *)malloc(sizeof(md_smdp_hdr_t) + jpeg_cap);
    if (!enc->tj || !enc->cur_phys || !enc->prev_phys || !enc->jpeg_scratch || !enc->packet_buf) {
        md_encoder_destroy(enc);
        return NULL;
    }
    return enc;
}

void md_encoder_destroy(MDEncoder *enc)
{
    if (!enc) {
        return;
    }
    if (enc->tj) {
        tjDestroy(enc->tj);
    }
    free(enc->cur_phys);
    free(enc->prev_phys);
    free(enc->jpeg_scratch);
    free(enc->packet_buf);
    free(enc);
}

void md_encoder_reset_history(MDEncoder *enc)
{
    if (enc) {
        enc->has_prev = false;
    }
}

static inline uint16_t bgra_to_rgb565_le(uint32_t px)
{
    /* CoreGraphics 32BGRA in little-endian memory: B=[7:0], G=[15:8], R=[23:16], A=[31:24] */
    uint32_t b = (px & 0xFFu) >> 3;
    uint32_t g = ((px >> 8) & 0xFFu) >> 2;
    uint32_t r = ((px >> 16) & 0xFFu) >> 3;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static void rotate_bgra_to_physical(const uint8_t *src,
                                    uint32_t src_w,
                                    uint32_t src_h,
                                    uint32_t src_bpr,
                                    int rotation_deg,
                                    uint32_t *dst_phys)
{
    int deg = ((rotation_deg % 360) + 360) % 360;
    if (deg != 0 && deg != 90 && deg != 180 && deg != 270) {
        deg = 0;
    }

    if (deg == 0 || deg == 180) {
        /* Landscape logical 1280x452 -> physical 452x1280 */
        const bool exact = (src_w == MD_LOGICAL_W && src_h == MD_LOGICAL_H);
        if (exact) {
            if (deg == 0) {
                /* px = 451 - ly, py = lx */
                for (uint32_t ly = 0; ly < MD_LOGICAL_H; ++ly) {
                    const uint32_t *row = (const uint32_t *)(src + (size_t)ly * src_bpr);
                    uint32_t px = (MD_PANEL_W - 1u) - ly;
                    uint32_t *col_dst = dst_phys + px;
                    for (uint32_t lx = 0; lx < MD_LOGICAL_W; ++lx) {
                        *col_dst = row[lx];
                        col_dst += MD_PANEL_W;
                    }
                }
            } else {
                /* deg == 180: px = ly, py = 1279 - lx */
                for (uint32_t ly = 0; ly < MD_LOGICAL_H; ++ly) {
                    const uint32_t *row = (const uint32_t *)(src + (size_t)ly * src_bpr);
                    uint32_t *col_dst = dst_phys + (size_t)(MD_PANEL_H - 1u) * MD_PANEL_W + ly;
                    for (uint32_t lx = 0; lx < MD_LOGICAL_W; ++lx) {
                        *col_dst = row[lx];
                        col_dst -= MD_PANEL_W;
                    }
                }
            }
            return;
        }
        for (uint32_t ly = 0; ly < MD_LOGICAL_H; ++ly) {
            uint32_t sy = (ly * src_h) / MD_LOGICAL_H;
            const uint32_t *row = (const uint32_t *)(src + (size_t)sy * src_bpr);
            uint32_t px = (deg == 180) ? ly : ((MD_PANEL_W - 1u) - ly);
            for (uint32_t lx = 0; lx < MD_LOGICAL_W; ++lx) {
                uint32_t sx = (lx * src_w) / MD_LOGICAL_W;
                uint32_t py = (deg == 180) ? ((MD_PANEL_H - 1u) - lx) : lx;
                dst_phys[(size_t)py * MD_PANEL_W + px] = row[sx];
            }
        }
        return;
    }

    /* Portrait logical 452x1280 -> physical 452x1280 */
    const bool exact = (src_w == MD_PANEL_W && src_h == MD_PANEL_H);
    if (exact) {
        if (deg == 90) {
            /* 90 deg CW: direct 1:1 copy (px = lx, py = ly) */
            for (uint32_t ly = 0; ly < MD_PANEL_H; ++ly) {
                const uint32_t *row = (const uint32_t *)(src + (size_t)ly * src_bpr);
                memcpy(dst_phys + (size_t)ly * MD_PANEL_W, row, MD_PANEL_W * sizeof(uint32_t));
            }
        } else {
            /* 270 deg CW: px = 451 - lx, py = 1279 - ly */
            for (uint32_t ly = 0; ly < MD_PANEL_H; ++ly) {
                const uint32_t *row = (const uint32_t *)(src + (size_t)ly * src_bpr);
                uint32_t *dst_row = dst_phys + (size_t)(MD_PANEL_H - 1u - ly) * MD_PANEL_W;
                for (uint32_t lx = 0; lx < MD_PANEL_W; ++lx) {
                    dst_row[(MD_PANEL_W - 1u) - lx] = row[lx];
                }
            }
        }
        return;
    }

    for (uint32_t ly = 0; ly < MD_PANEL_H; ++ly) {
        uint32_t sy = (ly * src_h) / MD_PANEL_H;
        const uint32_t *row = (const uint32_t *)(src + (size_t)sy * src_bpr);
        uint32_t py = (deg == 270) ? ((MD_PANEL_H - 1u) - ly) : ly;
        uint32_t *dst_row = dst_phys + (size_t)py * MD_PANEL_W;
        for (uint32_t lx = 0; lx < MD_PANEL_W; ++lx) {
            uint32_t sx = (lx * src_w) / MD_PANEL_W;
            uint32_t px = (deg == 270) ? ((MD_PANEL_W - 1u) - lx) : lx;
            dst_row[px] = row[sx];
        }
    }
}

void md_encoder_set_batch(MDEncoder *enc, bool enabled)
{
    enc->batch = enabled;
}

static void commit_history(MDEncoder *enc)
{
    uint32_t *tmp = enc->prev_phys;
    enc->prev_phys = enc->cur_phys;
    enc->cur_phys = tmp;
    enc->has_prev = true;
}

typedef struct { uint32_t x, y, right, bottom; } DirtyRect;
#define MD_MAX_RECTS 8u
#define MD_TILE 32u

/* Keep exact bounds inside each tile. Coalesce touching regions and abandon
 * batching if fragmented updates would cost more than one JPEG. */
static unsigned collect_rects(DirtyRect *rects, const DirtyRect *tiles, unsigned count)
{
    unsigned n = 0;
    for (unsigned t = 0; t < count; ++t) {
        DirtyRect r = tiles[t];
        if (!r.right) continue;
        for (unsigned i = 0; i < n;) {
            DirtyRect q = rects[i];
            if (q.x > r.right || q.right < r.x || q.y > r.bottom || q.bottom < r.y) {
                ++i;
                continue;
            }
            if (q.x < r.x) r.x = q.x;
            if (q.y < r.y) r.y = q.y;
            if (q.right > r.right) r.right = q.right;
            if (q.bottom > r.bottom) r.bottom = q.bottom;
            rects[i] = rects[--n];
            i = 0;
        }
        if (n == MD_MAX_RECTS) return 0;
        rects[n++] = r;
    }
    return n;
}

static uint32_t encode_rects(MDEncoder *enc, const DirtyRect *rects, unsigned count)
{
    uint8_t *out = enc->packet_buf;
    for (unsigned i = 0; i < count; ++i) {
        DirtyRect r = rects[i];
        uint32_t w = r.right - r.x, h = r.bottom - r.y;
        md_smdp_hdr_t hdr = {
            .magic = MD_MAGIC_HOST, .version = MD_PROTO_VERSION, .cmd = MD_CMD_FRAME_RGB565,
            .flags = i + 1 == count ? MD_FLAG_COMMIT : 0,
            .x = r.x, .y = r.y, .w = w, .h = h, .payload_len = w * h * 2u
        };
        memcpy(out, &hdr, sizeof(hdr));
        out += sizeof(hdr);
        uint16_t *pixels = (uint16_t *)out;
        for (uint32_t y = r.y; y < r.bottom; ++y) {
            const uint32_t *row = enc->cur_phys + y * MD_PANEL_W;
            for (uint32_t x = r.x; x < r.right; ++x)
                *pixels++ = bgra_to_rgb565_le(row[x]);
        }
        out += hdr.payload_len;
    }
    return (uint32_t)(out - enc->packet_buf);
}

const uint8_t *md_encoder_process_bgra(MDEncoder *enc,
                                       const uint8_t *bgra,
                                       uint32_t src_w,
                                       uint32_t src_h,
                                       uint32_t src_bytes_per_row,
                                       int rotation_deg,
                                       int jpeg_quality,
                                       bool force_full,
                                       bool allow_rgb565_dirty,
                                       md_encoded_frame_t *out_info)
{
    if (out_info) memset(out_info, 0, sizeof(*out_info));
    if (!enc || !bgra || !src_w || !src_h || src_w > src_bytes_per_row / 4u) {
        return NULL;
    }

    rotate_bgra_to_physical(bgra, src_w, src_h, src_bytes_per_row, rotation_deg, enc->cur_phys);

    uint32_t min_x = MD_PANEL_W;
    uint32_t min_y = MD_PANEL_H;
    uint32_t max_x = 0;
    uint32_t max_y = 0;

    enum { cols = (MD_PANEL_W + MD_TILE - 1) / MD_TILE, rows = (MD_PANEL_H + MD_TILE - 1) / MD_TILE };
    DirtyRect tiles[cols * rows] = {0};
    bool batch = enc->batch && allow_rgb565_dirty && !force_full && enc->has_prev;
    unsigned changes = 0;
    if (force_full || !enc->has_prev) {
        min_x = 0;
        min_y = 0;
        max_x = MD_PANEL_W - 1u;
        max_y = MD_PANEL_H - 1u;
    } else {
        for (uint32_t y = 0; y < MD_PANEL_H; ++y) {
            const uint32_t *c_row = enc->cur_phys + (size_t)y * MD_PANEL_W;
            const uint32_t *p_row = enc->prev_phys + (size_t)y * MD_PANEL_W;
            if (memcmp(c_row, p_row, MD_PANEL_W * sizeof(uint32_t)) == 0) {
                continue;
            }
            if (y < min_y) min_y = y;
            if (y > max_y) max_y = y;
            for (uint32_t x = 0; x < MD_PANEL_W; ++x) {
                if (c_row[x] != p_row[x]) {
                    if (x < min_x) min_x = x;
                    if (x > max_x) max_x = x;
                    if (batch && ++changes > MD_RGB565_DIRTY_MAX_PIXELS) batch = false;
                    if (batch) {
                        DirtyRect *t = &tiles[(y / MD_TILE) * cols + x / MD_TILE];
                        if (!t->right) {
                            t->x = x & ~1u;
                            t->y = y & ~1u;
                        }
                        if (x < t->x) t->x = x & ~1u;
                        if (x >= t->right) t->right = (x + 2u) & ~1u;
                        t->bottom = (y + 2u) & ~1u;
                    }
                }
            }
        }
    }

    if (min_x > max_x || min_y > max_y) {
        return NULL;
    }

    /* Align bounding box to even pixels for clean DMA2D / YUV420 alignment */
    uint32_t rx = min_x & ~1u;
    uint32_t ry = min_y & ~1u;
    uint32_t rx2 = (max_x + 2u) & ~1u;
    uint32_t ry2 = (max_y + 2u) & ~1u;
    if (rx2 > MD_PANEL_W) rx2 = MD_PANEL_W;
    if (ry2 > MD_PANEL_H) ry2 = MD_PANEL_H;

    uint32_t rw = rx2 - rx;
    uint32_t rh = ry2 - ry;
    bool is_full = (rx == 0u && ry == 0u && rw == MD_PANEL_W && rh == MD_PANEL_H);
    uint32_t area = rw * rh;

    md_smdp_hdr_t *hdr = (md_smdp_hdr_t *)enc->packet_buf;
    uint8_t *payload = enc->packet_buf + sizeof(md_smdp_hdr_t);

    DirtyRect rects[MD_MAX_RECTS];
    unsigned n = batch ? collect_rects(rects, tiles, cols * rows) : 0;
    uint32_t pixels = 0;
    for (unsigned i = 0; i < n; ++i) {
        pixels += (rects[i].right - rects[i].x) * (rects[i].bottom - rects[i].y);
    }
    if (n < 2 || pixels > MD_RGB565_DIRTY_MAX_PIXELS || pixels + (n - 1u) * 10u >= area) {
        n = allow_rgb565_dirty && !is_full && area <= MD_RGB565_DIRTY_MAX_PIXELS ? 1 : 0;
        rects[0] = (DirtyRect){rx, ry, rx2, ry2};
    }
    if (n) {
        uint32_t bytes = encode_rects(enc, rects, n);
        if (out_info) {
            *out_info = (md_encoded_frame_t){true, MD_CMD_FRAME_RGB565, rx, ry, rw, rh, bytes};
        }
        commit_history(enc);
        return enc->packet_buf;
    }

    /* Hardware JPEG path: pad crop width/height to 16-pixel MCU multiples */
    uint32_t jw = (rw + 15u) & ~15u;
    uint32_t jh = (rh + 15u) & ~15u;
    if (jw > MD_PAD_W_MAX) jw = MD_PAD_W_MAX;
    if (jh > MD_PANEL_H) jh = MD_PANEL_H;

    for (uint32_t y = 0; y < jh; ++y) {
        uint32_t sy = (y < rh) ? (ry + y) : (ry + rh - 1u);
        const uint32_t *src_row = enc->cur_phys + (size_t)sy * MD_PANEL_W + rx;
        uint32_t *dst_row = enc->jpeg_scratch + (size_t)y * jw;
        memcpy(dst_row, src_row, (size_t)rw * sizeof(uint32_t));
        if (jw > rw) {
            uint32_t edge = src_row[rw - 1u];
            for (uint32_t x = rw; x < jw; ++x) {
                dst_row[x] = edge;
            }
        }
    }

    if (jpeg_quality < 40) jpeg_quality = 40;
    if (jpeg_quality > 95) jpeg_quality = 95;

    unsigned char *jpg_out = payload;
    unsigned long jpg_size = tjBufSize(MD_PAD_W_MAX, MD_PANEL_H, TJSAMP_420);
    int rc = tjCompress2(enc->tj,
                         (const unsigned char *)enc->jpeg_scratch,
                         (int)jw,
                         (int)(jw * 4u),
                         (int)jh,
                         TJPF_BGRA,
                         &jpg_out,
                         &jpg_size,
                         TJSAMP_420,
                         jpeg_quality,
                         TJFLAG_FASTDCT | TJFLAG_NOREALLOC);
    if (rc != 0 || jpg_size == 0 || jpg_size > MD_PANEL_W * MD_PANEL_H * 2u) {
        enc->has_prev = false;
        return NULL;
    }

    hdr->magic = MD_MAGIC_HOST;
    hdr->version = MD_PROTO_VERSION;
    hdr->cmd = MD_CMD_FRAME_JPEG;
    hdr->flags = MD_FLAG_COMMIT | (is_full ? MD_FLAG_FULL_SYNC : 0u);
    hdr->x = (uint16_t)rx;
    hdr->y = (uint16_t)ry;
    hdr->w = (uint16_t)rw;
    hdr->h = (uint16_t)rh;
    hdr->payload_len = (uint32_t)jpg_size;

    if (out_info) {
        out_info->has_update = true;
        out_info->cmd = MD_CMD_FRAME_JPEG;
        out_info->x = hdr->x;
        out_info->y = hdr->y;
        out_info->w = hdr->w;
        out_info->h = hdr->h;
        out_info->packet_bytes = (uint32_t)sizeof(md_smdp_hdr_t) + (uint32_t)jpg_size;
    }
    commit_history(enc);
    return enc->packet_buf;
}

/* ---------------- libusb Vendor Bulk Transport ---------------- */

/*
 * Keep a single process-lifetime libusb_context instead of calling
 * libusb_init()/libusb_exit() on every reconnect poll or disconnect.
 * Repeatedly tearing down libusb on macOS triggers a known Darwin backend
 * deadlock between darwin_exit() (waiting for hotplug thread exit) and
 * darwin_devices_detached() (waiting on the context lock during sleep/wake).
 */
static libusb_context *md_usb_shared_context(void)
{
    static libusb_context *s_ctx = NULL;
    static dispatch_once_t s_once;
    dispatch_once(&s_once, ^{
        libusb_context *ctx = NULL;
        if (libusb_init(&ctx) == 0) {
            s_ctx = ctx;
        }
    });
    return s_ctx;
}

struct MDUsbLink {
    libusb_context *ctx; /* Non-owning pointer to shared context */
    libusb_device_handle *dev;
    int iface_num;
    uint8_t ep_out;
    uint8_t ep_in;
    /* Optional TCP Wi-Fi transport (is_wifi == true -> uses tcp_fd) */
    bool is_wifi;
    int tcp_fd;
    uint8_t tcp_rx_buf[sizeof(md_smdp_evt_t)];
    size_t tcp_rx_len;
};

static bool find_vendor_bulk_interface(libusb_device *dev, int *out_iface,
                                       uint8_t *out_ep_out, uint8_t *out_ep_in)
{
    struct libusb_config_descriptor *cfg = NULL;
    if (libusb_get_active_config_descriptor(dev, &cfg) != 0 || !cfg) {
        return false;
    }
    bool found = false;
    for (uint8_t i = 0; i < cfg->bNumInterfaces && !found; ++i) {
        const struct libusb_interface *itf = &cfg->interface[i];
        for (int a = 0; a < itf->num_altsetting && !found; ++a) {
            const struct libusb_interface_descriptor *alt = &itf->altsetting[a];
            if (alt->bInterfaceClass == LIBUSB_CLASS_VENDOR_SPEC &&
                alt->bInterfaceSubClass == 0x4D &&
                alt->bInterfaceProtocol == 0x01) {
                uint8_t ep_out = 0, ep_in = 0;
                for (uint8_t e = 0; e < alt->bNumEndpoints; ++e) {
                    const struct libusb_endpoint_descriptor *ep = &alt->endpoint[e];
                    if ((ep->bmAttributes & LIBUSB_TRANSFER_TYPE_MASK) != LIBUSB_TRANSFER_TYPE_BULK) {
                        continue;
                    }
                    if (ep->bEndpointAddress & LIBUSB_ENDPOINT_IN) {
                        ep_in = ep->bEndpointAddress;
                    } else {
                        ep_out = ep->bEndpointAddress;
                    }
                }
                if (ep_out && ep_in) {
                    *out_iface = alt->bInterfaceNumber;
                    *out_ep_out = ep_out;
                    *out_ep_in = ep_in;
                    found = true;
                }
            }
        }
    }
    libusb_free_config_descriptor(cfg);
    return found;
}

int md_usb_list_devices(md_usb_device_info_t *out_list, int max_count)
{
    libusb_context *ctx = md_usb_shared_context();
    if (!ctx) {
        return 0;
    }
    libusb_device **devs = NULL;
    ssize_t cnt = libusb_get_device_list(ctx, &devs);
    int found = 0;
    for (ssize_t i = 0; i < cnt && found < max_count; ++i) {
        struct libusb_device_descriptor desc;
        if (libusb_get_device_descriptor(devs[i], &desc) != 0) {
            continue;
        }
        if (desc.idVendor != MD_USB_VID || desc.idProduct != MD_USB_PID) {
            continue;
        }
        md_usb_device_info_t *info = &out_list[found];
        memset(info, 0, sizeof(*info));
        info->vid = desc.idVendor;
        info->pid = desc.idProduct;
        info->bus = libusb_get_bus_number(devs[i]);
        info->address = libusb_get_device_address(devs[i]);

        libusb_device_handle *h = NULL;
        if (libusb_open(devs[i], &h) == 0 && h) {
            if (desc.iSerialNumber) {
                libusb_get_string_descriptor_ascii(h, desc.iSerialNumber,
                                                   (unsigned char *)info->serial,
                                                   (int)sizeof(info->serial) - 1);
            }
            if (desc.iProduct) {
                libusb_get_string_descriptor_ascii(h, desc.iProduct,
                                                   (unsigned char *)info->product,
                                                   (int)sizeof(info->product) - 1);
            }
            libusb_close(h);
        }
        found++;
    }
    if (devs) {
        libusb_free_device_list(devs, 1);
    }
    return found;
}

MDUsbLink *md_usb_open(const char *preferred_serial, char *connected_serial, size_t serial_cap)
{
    libusb_context *ctx = md_usb_shared_context();
    if (!ctx) {
        return NULL;
    }
    libusb_device **devs = NULL;
    ssize_t cnt = libusb_get_device_list(ctx, &devs);
    MDUsbLink *result = NULL;

    for (ssize_t i = 0; i < cnt; ++i) {
        struct libusb_device_descriptor desc;
        if (libusb_get_device_descriptor(devs[i], &desc) != 0) {
            continue;
        }
        if (desc.idVendor != MD_USB_VID || desc.idProduct != MD_USB_PID) {
            continue;
        }
        int iface = -1;
        uint8_t ep_out = 0, ep_in = 0;
        if (!find_vendor_bulk_interface(devs[i], &iface, &ep_out, &ep_in)) {
            continue;
        }
        libusb_device_handle *h = NULL;
        if (libusb_open(devs[i], &h) != 0 || !h) {
            continue;
        }
        char serial[64] = {0};
        if (desc.iSerialNumber) {
            libusb_get_string_descriptor_ascii(h, desc.iSerialNumber,
                                               (unsigned char *)serial,
                                               (int)sizeof(serial) - 1);
        }
        if (preferred_serial && preferred_serial[0] != '\0' &&
            strcasecmp(preferred_serial, serial) != 0) {
            libusb_close(h);
            continue;
        }
        if (libusb_claim_interface(h, iface) != 0) {
            libusb_close(h);
            continue;
        }

        result = (MDUsbLink *)calloc(1, sizeof(*result));
        if (!result) {
            libusb_release_interface(h, iface);
            libusb_close(h);
            break;
        }
        result->ctx = ctx;
        result->dev = h;
        result->iface_num = iface;
        result->ep_out = ep_out;
        result->ep_in = ep_in;
        result->is_wifi = false;
        result->tcp_fd = -1;
        if (connected_serial && serial_cap > 0) {
            snprintf(connected_serial, serial_cap, "%s", serial);
        }
        break;
    }

    if (devs) {
        libusb_free_device_list(devs, 1);
    }
    return result;
}

static bool parse_beacon_line(const char *line, const char *src_ip, md_wifi_device_info_t *out)
{
    if (!line || strncmp(line, "SMDP_BEACON", 11) != 0 || !out) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->port = MD_WIFI_TCP_PORT;
    if (src_ip && src_ip[0] != '\0') {
        snprintf(out->ip, sizeof(out->ip), "%s", src_ip);
    }

    char copy[256];
    snprintf(copy, sizeof(copy), "%s", line);
    char *save = NULL;
    for (char *tok = strtok_r(copy, " \r\n\t", &save); tok; tok = strtok_r(NULL, " \r\n\t", &save)) {
        if (strncmp(tok, "serial=", 7) == 0) {
            snprintf(out->serial, sizeof(out->serial), "%s", tok + 7);
        } else if (strncmp(tok, "ip=", 3) == 0 && tok[3] != '\0' && strcmp(tok + 3, "0.0.0.0") != 0) {
            snprintf(out->ip, sizeof(out->ip), "%s", tok + 3);
        } else if (strncmp(tok, "port=", 5) == 0) {
            long p = strtol(tok + 5, NULL, 10);
            if (p > 0 && p <= 65535) out->port = (uint16_t)p;
        } else if (strncmp(tok, "rssi=", 5) == 0) {
            out->rssi = (int16_t)strtol(tok + 5, NULL, 10);
        } else if (strncmp(tok, "usb=", 4) == 0) {
            out->usb_online = (tok[4] == '1');
        }
    }
    return out->ip[0] != '\0';
}

int md_wifi_discover(md_wifi_device_info_t *out_list, int max_count, int timeout_ms)
{
    if (!out_list || max_count <= 0) {
        return 0;
    }
    if (timeout_ms < 100) timeout_ms = 100;
    if (timeout_ms > 3000) timeout_ms = 3000;

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        return 0;
    }
    int yes = 1;
    setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &yes, sizeof(yes));
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &yes, sizeof(yes));

    struct sockaddr_in bind_addr;
    memset(&bind_addr, 0, sizeof(bind_addr));
    bind_addr.sin_family = AF_INET;
    bind_addr.sin_addr.s_addr = htonl(INADDR_ANY);
    bind_addr.sin_port = htons(0);
    bind(fd, (struct sockaddr *)&bind_addr, sizeof(bind_addr));

    /* Send discovery probe to global broadcast and every active IPv4 subnet broadcast */
    const char *probe = "SMDP_DISCOVER?\n";
    struct sockaddr_in bcast;
    memset(&bcast, 0, sizeof(bcast));
    bcast.sin_family = AF_INET;
    bcast.sin_port = htons(MD_WIFI_UDP_PORT);
    bcast.sin_addr.s_addr = htonl(INADDR_BROADCAST);
    sendto(fd, probe, strlen(probe), 0, (struct sockaddr *)&bcast, sizeof(bcast));

    struct ifaddrs *ifap = NULL;
    if (getifaddrs(&ifap) == 0 && ifap) {
        for (struct ifaddrs *ifa = ifap; ifa; ifa = ifa->ifa_next) {
            if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET) continue;
            if (!(ifa->ifa_flags & IFF_UP) || (ifa->ifa_flags & IFF_LOOPBACK)) continue;
            if ((ifa->ifa_flags & IFF_BROADCAST) && ifa->ifa_dstaddr &&
                ifa->ifa_dstaddr->sa_family == AF_INET) {
                struct sockaddr_in sb = *(struct sockaddr_in *)ifa->ifa_dstaddr;
                sb.sin_port = htons(MD_WIFI_UDP_PORT);
                sendto(fd, probe, strlen(probe), 0, (struct sockaddr *)&sb, sizeof(sb));
            }
        }
        freeifaddrs(ifap);
    }

    int found = 0;
    struct timeval start_tv;
    gettimeofday(&start_tv, NULL);
    int64_t deadline_ms = (int64_t)start_tv.tv_sec * 1000 + start_tv.tv_usec / 1000 + timeout_ms;

    while (found < max_count) {
        struct timeval now_tv;
        gettimeofday(&now_tv, NULL);
        int64_t now_ms = (int64_t)now_tv.tv_sec * 1000 + now_tv.tv_usec / 1000;
        int remain = (int)(deadline_ms - now_ms);
        if (remain <= 0) break;

        struct pollfd pfd = { .fd = fd, .events = POLLIN };
        int prc = poll(&pfd, 1, remain);
        if (prc <= 0) break;

        char buf[256];
        struct sockaddr_in from;
        socklen_t from_len = sizeof(from);
        ssize_t n = recvfrom(fd, buf, sizeof(buf) - 1, 0, (struct sockaddr *)&from, &from_len);
        if (n <= 0) continue;
        buf[n] = '\0';

        char ip_str[46] = {0};
        inet_ntop(AF_INET, &from.sin_addr, ip_str, sizeof(ip_str));
        md_wifi_device_info_t info;
        if (!parse_beacon_line(buf, ip_str, &info)) continue;

        bool dup = false;
        for (int i = 0; i < found; ++i) {
            if (strcmp(out_list[i].ip, info.ip) == 0 ||
                (info.serial[0] && strcasecmp(out_list[i].serial, info.serial) == 0)) {
                dup = true;
                break;
            }
        }
        if (!dup) {
            out_list[found++] = info;
        }
    }

    close(fd);
    return found;
}

MDUsbLink *md_tcp_open(const char *ip, uint16_t port, unsigned int timeout_ms)
{
    if (!ip || ip[0] == '\0') {
        return NULL;
    }
    if (port == 0) port = MD_WIFI_TCP_PORT;
    if (timeout_ms < 200) timeout_ms = 200;

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return NULL;
    }

    int yes = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &yes, sizeof(yes));
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof(yes));
    int sndbuf = 48 * 1024;
    setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &sndbuf, sizeof(sndbuf));

    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) {
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    }

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &addr.sin_addr) != 1) {
        close(fd);
        return NULL;
    }

    int rc = connect(fd, (struct sockaddr *)&addr, sizeof(addr));
    if (rc != 0) {
        if (errno != EINPROGRESS) {
            close(fd);
            return NULL;
        }
        struct pollfd pfd = { .fd = fd, .events = POLLOUT };
        int prc = poll(&pfd, 1, (int)timeout_ms);
        if (prc <= 0) {
            close(fd);
            return NULL;
        }
        int so_err = 0;
        socklen_t err_len = sizeof(so_err);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &so_err, &err_len) != 0 || so_err != 0) {
            close(fd);
            return NULL;
        }
    }

    MDUsbLink *link = (MDUsbLink *)calloc(1, sizeof(*link));
    if (!link) {
        close(fd);
        return NULL;
    }
    link->is_wifi = true;
    link->tcp_fd = fd;
    return link;
}

bool md_usb_is_wifi(MDUsbLink *link)
{
    return link && link->is_wifi;
}

void md_usb_close(MDUsbLink *link)
{
    if (!link) {
        return;
    }
    if (link->is_wifi) {
        if (link->tcp_fd >= 0) {
            shutdown(link->tcp_fd, SHUT_RDWR);
            close(link->tcp_fd);
            link->tcp_fd = -1;
        }
    } else if (link->dev) {
        libusb_release_interface(link->dev, link->iface_num);
        libusb_close(link->dev);
    }
    free(link);
}

bool md_usb_send_bulk(MDUsbLink *link, const uint8_t *data, uint32_t len, unsigned int timeout_ms)
{
    if (!link || !data || len == 0) {
        return false;
    }
    if (link->is_wifi) {
        if (link->tcp_fd < 0) return false;
        struct timeval start_tv;
        gettimeofday(&start_tv, NULL);
        int64_t deadline_ms = (int64_t)start_tv.tv_sec * 1000 + start_tv.tv_usec / 1000 + (timeout_ms ? timeout_ms : 1500);
        uint32_t sent_total = 0;
        while (sent_total < len) {
            ssize_t n = send(link->tcp_fd, data + sent_total, len - sent_total, 0);
            if (n > 0) {
                sent_total += (uint32_t)n;
                continue;
            }
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
                struct timeval now_tv;
                gettimeofday(&now_tv, NULL);
                int64_t now_ms = (int64_t)now_tv.tv_sec * 1000 + now_tv.tv_usec / 1000;
                int remain = (int)(deadline_ms - now_ms);
                if (remain <= 0) return false;
                struct pollfd pfd = { .fd = link->tcp_fd, .events = POLLOUT };
                if (poll(&pfd, 1, remain) <= 0) return false;
                continue;
            }
            return false;
        }
        return true;
    }

    if (!link->dev) {
        return false;
    }
    uint32_t sent_total = 0;
    while (sent_total < len) {
        int transferred = 0;
        int rc = libusb_bulk_transfer(link->dev,
                                      link->ep_out,
                                      (unsigned char *)(data + sent_total),
                                      (int)(len - sent_total),
                                      &transferred,
                                      timeout_ms);
        if (rc != 0 || transferred <= 0) {
            return false;
        }
        sent_total += (uint32_t)transferred;
    }
    return true;
}

bool md_usb_send_config(MDUsbLink *link, uint8_t brightness, uint8_t orientation, uint8_t standby_s)
{
    struct __attribute__((packed)) {
        md_smdp_hdr_t hdr;
        md_smdp_config_t cfg;
    } pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.hdr.magic = MD_MAGIC_HOST;
    pkt.hdr.version = MD_PROTO_VERSION;
    pkt.hdr.cmd = MD_CMD_SET_CONFIG;
    pkt.hdr.payload_len = sizeof(pkt.cfg);
    pkt.cfg.brightness = brightness;
    pkt.cfg.orientation = orientation ? 1u : 0u;
    pkt.cfg.standby_timeout_s = standby_s;
    return md_usb_send_bulk(link, (const uint8_t *)&pkt, sizeof(pkt), 500);
}

bool md_usb_send_wifi(MDUsbLink *link, const char *ssid, const char *password)
{
    struct __attribute__((packed)) {
        md_smdp_hdr_t hdr;
        md_smdp_wifi_t wifi;
    } pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.hdr.magic = MD_MAGIC_HOST;
    pkt.hdr.version = MD_PROTO_VERSION;
    pkt.hdr.cmd = MD_CMD_SET_WIFI;
    pkt.hdr.payload_len = sizeof(pkt.wifi);
    if (ssid) {
        size_t slen = strlen(ssid);
        if (slen > sizeof(pkt.wifi.ssid)) slen = sizeof(pkt.wifi.ssid);
        memcpy(pkt.wifi.ssid, ssid, slen);
    }
    if (password) {
        size_t plen = strlen(password);
        if (plen > sizeof(pkt.wifi.password)) plen = sizeof(pkt.wifi.password);
        memcpy(pkt.wifi.password, password, plen);
    }
    return md_usb_send_bulk(link, (const uint8_t *)&pkt, sizeof(pkt), 800);
}

bool md_usb_send_ping(MDUsbLink *link)
{
    md_smdp_hdr_t hdr;
    memset(&hdr, 0, sizeof(hdr));
    hdr.magic = MD_MAGIC_HOST;
    hdr.version = MD_PROTO_VERSION;
    hdr.cmd = MD_CMD_PING;
    return md_usb_send_bulk(link, (const uint8_t *)&hdr, sizeof(hdr), 500);
}

bool md_usb_send_clear(MDUsbLink *link, uint16_t rgb565_color)
{
    md_smdp_hdr_t hdr;
    memset(&hdr, 0, sizeof(hdr));
    hdr.magic = MD_MAGIC_HOST;
    hdr.version = MD_PROTO_VERSION;
    hdr.cmd = MD_CMD_CLEAR;
    hdr.flags = rgb565_color;
    return md_usb_send_bulk(link, (const uint8_t *)&hdr, sizeof(hdr), 500);
}

int md_usb_read_event(MDUsbLink *link, md_smdp_evt_t *out_evt, unsigned int timeout_ms)
{
    if (!link || !out_evt) {
        return -1;
    }
    if (link->is_wifi) {
        if (link->tcp_fd < 0) return -1;
        struct timeval start_tv;
        gettimeofday(&start_tv, NULL);
        int64_t deadline_ms = (int64_t)start_tv.tv_sec * 1000 + start_tv.tv_usec / 1000 + timeout_ms;
        while (link->tcp_rx_len < sizeof(md_smdp_evt_t)) {
            struct timeval now_tv;
            gettimeofday(&now_tv, NULL);
            int64_t now_ms = (int64_t)now_tv.tv_sec * 1000 + now_tv.tv_usec / 1000;
            int remain = (int)(deadline_ms - now_ms);
            if (remain < 0) remain = 0;
            struct pollfd pfd = { .fd = link->tcp_fd, .events = POLLIN };
            int prc = poll(&pfd, 1, remain);
            if (prc == 0) return 0;
            if (prc < 0) {
                if (errno == EINTR) continue;
                return -1;
            }
            ssize_t n = recv(link->tcp_fd,
                             link->tcp_rx_buf + link->tcp_rx_len,
                             sizeof(md_smdp_evt_t) - link->tcp_rx_len,
                             0);
            if (n == 0) return -1;
            if (n < 0) {
                if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) continue;
                return -1;
            }
            link->tcp_rx_len += (size_t)n;
        }
        memcpy(out_evt, link->tcp_rx_buf, sizeof(md_smdp_evt_t));
        link->tcp_rx_len = 0;
        if (out_evt->magic != MD_MAGIC_EVT) {
            return 0;
        }
        return 1;
    }

    if (!link->dev) {
        return -1;
    }
    unsigned char buf[64];
    int transferred = 0;
    int rc = libusb_bulk_transfer(link->dev,
                                  link->ep_in,
                                  buf,
                                  (int)sizeof(buf),
                                  &transferred,
                                  timeout_ms);
    if (rc == LIBUSB_ERROR_TIMEOUT) {
        return 0;
    }
    if (rc != 0) {
        return -1;
    }
    if (transferred < (int)sizeof(md_smdp_evt_t)) {
        return 0;
    }
    memcpy(out_evt, buf, sizeof(md_smdp_evt_t));
    if (out_evt->magic != MD_MAGIC_EVT) {
        return 0;
    }
    return 1;
}
