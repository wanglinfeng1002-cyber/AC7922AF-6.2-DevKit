/* 轻量伪富文本分段排版 + 长回复折叠阅读浮层（与 codex_task_detail.inc 共享视觉语言与单浮层互斥）。 */

static void close_all_overlays(feed_ctx_t *ctx)
{
    if (!ctx) return;
    if (ctx->overlay_owner) {
        feed_card_t *prev = ctx->overlay_owner;
        ctx->overlay_owner = NULL;
        if (prev->overlay) lv_obj_delete(prev->overlay);
        prev->overlay = NULL;
        prev->steps_view = NULL;
        prev->files_view = NULL;
        prev->detail_timer = NULL;
        prev->file_key[0] = 0;
    }
    if (ctx->reader_overlay) {
        lv_obj_delete(ctx->reader_overlay);
        ctx->reader_overlay = NULL;
    }
    ctx->reader_owner = NULL;
}

/* 拉丁补充区含 ²、° 等窄字形，先用正文数字的实际宽度判断是否占一个半角。 */
static size_t rich_char_units(const char *s, size_t available)
{
    const unsigned char lead = (unsigned char)s[0];
    if (lead < 0x80u) return 1;
    if ((lead == 0xc2u || lead == 0xc3u) && available >= 2 && codex_font_small) {
        const unsigned char trail = (unsigned char)s[1];
        if ((trail & 0xc0u) == 0x80u) {
            uint32_t cp = ((lead & 0x1fu) << 6) | (trail & 0x3fu);
            lv_font_glyph_dsc_t glyph;
            if (lv_font_get_glyph_dsc(codex_font_small, &glyph, cp, 0) && !glyph.is_placeholder &&
                glyph.adv_w <= lv_font_get_glyph_width(codex_font_small, '0', 0)) return 1;
        }
    }
    return 2;
}

static size_t rich_line_halfwidth_units(const char *s, size_t len)
{
    size_t units = 0;
    for (size_t i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)s[i];
        if ((c & 0xC0u) != 0x80u) {
            units += rich_char_units(s + i, len - i);
        }
    }
    return units;
}

/* 按最大半角单位在安全 UTF-8 字符边界截断单行文本并追加 "…" */
static char *rich_truncate_utf8(const char *s, size_t len, size_t max_units)
{
    size_t units = 0;
    size_t cut = 0;
    size_t i = 0;
    while (i < len) {
        unsigned char c = (unsigned char)s[i];
        size_t ch_len = 1;
        if (c >= 0xF0u) ch_len = 4;
        else if (c >= 0xE0u) ch_len = 3;
        else if (c >= 0xC0u) ch_len = 2;
        if (i + ch_len > len) break;
        size_t ch_u = rich_char_units(s + i, ch_len);
        if (units + ch_u > max_units) break;
        units += ch_u;
        i += ch_len;
        cut = i;
    }
    while (cut > 0 && (s[cut - 1] == ' ' || s[cut - 1] == '\t')) --cut;
    static const char k_ell[] = "…";
    char *out = lv_malloc(cut + sizeof(k_ell));
    if (!out) return NULL;
    if (cut) memcpy(out, s, cut);
    memcpy(out + cut, k_ell, sizeof(k_ell));
    return out;
}

static bool rich_starts_with(const char *s, size_t len, const char *prefix)
{
    size_t plen = strlen(prefix);
    return len >= plen && memcmp(s, prefix, plen) == 0;
}

static lv_obj_t *rich_add_block(lv_obj_t *parent, const char *text, size_t len,
                                const codex_theme_t *theme, uint32_t accent,
                                bool first_block, bool is_user)
{
    char *copy = lv_malloc(len + 1);
    if (!copy) return NULL;
    memcpy(copy, text, len);
    copy[len] = '\0';

    bool is_heading = !is_user && rich_starts_with(copy, len, "\xE2\x96\xB8 "); /* ▸ */
    bool is_bullet = !is_user && (rich_starts_with(copy, len, "\xE2\x80\xA2 ") || /* • */
                                  rich_starts_with(copy, len, "- "));
    bool is_code = !is_user && (rich_starts_with(copy, len, "[代码]") ||
                                rich_starts_with(copy, len, "[代码片段") ||
                                rich_starts_with(copy, len, "$ "));

    lv_obj_t *created = NULL;
    if (is_code) {
        lv_obj_t *pill = lv_obj_create(parent);
        lv_obj_remove_style_all(pill);
        lv_obj_remove_flag(pill, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(pill, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_set_style_radius(pill, 7, 0);
        lv_obj_set_style_bg_color(pill, lv_color_hex(theme->btn_bg), 0);
        lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(pill, 1, 0);
        lv_obj_set_style_border_color(pill, lv_color_hex(theme->sep_col), 0);
        lv_obj_set_style_pad_hor(pill, 9, 0);
        lv_obj_set_style_pad_ver(pill, 4, 0);
        if (!first_block) lv_obj_set_style_margin_top(pill, 2, 0);

        lv_obj_t *lbl = lv_label_create(pill);
        lv_obj_set_style_text_font(lbl, codex_font_small, 0);
        lv_obj_set_width(lbl, LV_PCT(100));
        lv_obj_set_height(lbl, LV_SIZE_CONTENT);
        lv_label_set_long_mode(lbl, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_line_space(lbl, 2, 0);
        lv_obj_set_style_text_color(lbl, lv_color_hex(theme->text_sub), 0);
        lv_label_set_text(lbl, copy);
        created = pill;
    } else {
        lv_obj_t *lbl = lv_label_create(parent);
        lv_obj_set_style_text_font(lbl, codex_font_small, 0);
        lv_obj_set_width(lbl, LV_PCT(100));
        lv_obj_set_height(lbl, LV_SIZE_CONTENT);
        lv_label_set_long_mode(lbl, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_line_space(lbl, is_bullet ? 2 : 3, 0);
        if (is_heading) {
            lv_obj_set_style_text_color(lbl, lv_color_hex(accent ? accent : theme->text_strong), 0);
            if (!first_block) lv_obj_set_style_pad_top(lbl, 4, 0);
        } else if (is_bullet) {
            lv_obj_set_style_text_color(lbl, lv_color_hex(theme->text_primary), 0);
            lv_obj_set_style_pad_left(lbl, 8, 0);
        } else {
            lv_obj_set_style_text_color(lbl, lv_color_hex(is_user ? theme->text_strong : theme->text_primary), 0);
        }
        lv_label_set_text(lbl, copy);
        created = lbl;
    }
    lv_free(copy);
    return created;
}

/* 渲染伪富文本正文：
 *   - max_visual_lines > 0：卡片折叠预览模式（超行在安全 UTF-8 边界截断加 "…", 置 *out_truncated = true）
 *   - max_visual_lines == 0：阅读浮层完整渲染模式（最多建 44 个分段对象，超出则合并到最后一段） */
static void render_rich_body(lv_obj_t *parent, const char *text,
                             const codex_theme_t *theme, uint32_t accent,
                             int max_visual_lines, size_t line_units,
                             bool is_user, bool *out_truncated)
{
    if (out_truncated) *out_truncated = false;
    if (!parent || !text || !text[0]) return;
    if (line_units < 32) line_units = 72;

    const char *p = text;
    int used_lines = 0;
    int blocks = 0;
    const int max_blocks = max_visual_lines > 0 ? 6 : 44;

    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        while (len > 0 && (p[len - 1] == '\r' || p[len - 1] == ' ' || p[len - 1] == '\t')) --len;
        const char *next = nl ? nl + 1 : p + strlen(p);
        if (len == 0) {
            p = next;
            continue;
        }

        if (max_visual_lines == 0 && blocks >= max_blocks - 1) {
            /* 阅读浮层对象数保护：剩余内容整体渲染在一个 label 中 */
            rich_add_block(parent, p, strlen(p), theme, accent, blocks == 0, is_user);
            break;
        }

        size_t units = rich_line_halfwidth_units(p, len);
        int est = (int)((units + line_units - 1) / line_units);
        if (est < 1) est = 1;

        if (max_visual_lines > 0 && (used_lines + est > max_visual_lines || blocks >= max_blocks)) {
            int rem_lines = max_visual_lines - used_lines;
            if (rem_lines > 0 && blocks < max_blocks) {
                size_t budget = (size_t)rem_lines * line_units;
                if (budget > 6) budget -= 4;
                char *trunc = rich_truncate_utf8(p, len, budget);
                if (trunc) {
                    rich_add_block(parent, trunc, strlen(trunc), theme, accent, blocks == 0, is_user);
                    lv_free(trunc);
                }
            }
            if (out_truncated) *out_truncated = true;
            return;
        }

        rich_add_block(parent, p, len, theme, accent, blocks == 0, is_user);
        used_lines += est;
        ++blocks;
        p = next;

        /* 恰好占满预览行数且后面还有非空内容 -> 标记已折叠 */
        if (max_visual_lines > 0 && used_lines >= max_visual_lines) {
            const char *q = p;
            while (*q == '\r' || *q == '\n' || *q == ' ' || *q == '\t') ++q;
            if (*q) {
                if (out_truncated) *out_truncated = true;
                return;
            }
        }
    }
}

static void update_jump_btn(feed_ctx_t *ctx);

static void reader_close(lv_event_t *e)
{
    feed_ctx_t *ctx = lv_event_get_user_data(e);
    if (!ctx) return;
    if (ctx->reader_overlay) {
        lv_obj_delete(ctx->reader_overlay);
        ctx->reader_overlay = NULL;
    }
    ctx->reader_owner = NULL;
    update_jump_btn(ctx);
}

static void reader_open(lv_event_t *e)
{
    feed_card_t *row = lv_event_get_user_data(e);
    if (!row || !row->feed || !row->full_body || !row->full_body[0]) return;
    feed_ctx_t *ctx = lv_obj_get_user_data(row->feed);
    if (!ctx) return;

    close_all_overlays(ctx);
    const codex_theme_t *theme = feed_theme(ctx);
    uint32_t accent = row->icon_bg ? row->icon_bg : theme->accent;

    lv_obj_t *root = detail_container(row->feed);
    ctx->reader_overlay = root;
    ctx->reader_owner = row;
    lv_obj_set_pos(root, 0, 0);
    lv_obj_set_size(root, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(root, lv_color_hex(theme->panel_bg), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(root, 0, 0);
    lv_obj_set_style_pad_row(root, 8, 0);
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_add_flag(root, LV_OBJ_FLAG_FLOATING | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_move_foreground(root);

    /* 1. 顶部导航栏：色条 + 角色/项目名 + 完整消息 + 时间 + 右侧「‹ 返回消息」 */
    lv_obj_t *top_bar = detail_container(root);
    lv_obj_set_size(top_bar, LV_PCT(100), 36);
    lv_obj_set_style_pad_hor(top_bar, 2, 0);
    lv_obj_set_style_pad_column(top_bar, 8, 0);
    lv_obj_set_flex_flow(top_bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(top_bar, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *vbar = detail_container(top_bar);
    lv_obj_set_size(vbar, 4, 16);
    lv_obj_set_style_radius(vbar, 2, 0);
    lv_obj_set_style_bg_color(vbar, lv_color_hex(accent), 0);
    lv_obj_set_style_bg_opa(vbar, LV_OPA_COVER, 0);

    const char *title_txt = row->title ? lv_label_get_text(row->title) : "消息";
    lv_obj_t *title_lbl = project_label(top_bar, title_txt, LV_SIZE_CONTENT, accent);
    lv_obj_set_style_max_width(title_lbl, 280, 0);

    project_label(top_bar, "·", LV_SIZE_CONTENT, theme->text_faint);
    project_label(top_bar, row->kind == CODEX_FEED_USER ? "你的提问" : "完整回复",
                  LV_SIZE_CONTENT, theme->text_strong);

    const char *time_txt = row->time ? lv_label_get_text(row->time) : "";
    if (time_txt && time_txt[0]) {
        project_label(top_bar, time_txt, LV_SIZE_CONTENT, theme->text_faint);
    }

    lv_obj_t *spacer = detail_container(top_bar);
    lv_obj_set_size(spacer, 0, 1);
    lv_obj_set_flex_grow(spacer, 1);

    detail_pill_button(top_bar, "‹ 返回消息", 34, 14,
                       theme->card_bg, theme->card_border, theme->pill_pressed, theme->accent,
                       reader_close, ctx);

    /* 2. 整幅纯白阅读大卡（支持顺滑触控上下滚动） */
    lv_obj_t *body_card = detail_container(root);
    lv_obj_set_size(body_card, LV_PCT(100), 0);
    lv_obj_set_flex_grow(body_card, 1);
    lv_obj_set_style_radius(body_card, 12, 0);
    lv_obj_set_style_bg_color(body_card, lv_color_hex(theme->card_bg), 0);
    lv_obj_set_style_bg_opa(body_card, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(body_card, 1, 0);
    lv_obj_set_style_border_color(body_card, lv_color_hex(theme->card_border), 0);
    lv_obj_set_style_pad_left(body_card, 16, 0);
    lv_obj_set_style_pad_right(body_card, 18, 0);
    lv_obj_set_style_pad_ver(body_card, 12, 0);
    lv_obj_set_style_pad_row(body_card, 5, 0);
    lv_obj_set_flex_flow(body_card, LV_FLEX_FLOW_COLUMN);
    lv_obj_add_flag(body_card, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(body_card, LV_DIR_VER);
    style_slim_scrollbar(body_card, theme);

    render_rich_body(body_card, row->full_body, theme, accent, 0, 74,
                     row->kind == CODEX_FEED_USER, NULL);
    update_jump_btn(ctx);
}

static void add_fold_footer(lv_obj_t *card, feed_card_t *row,
                            const codex_theme_t *theme, uint32_t accent)
{
    lv_obj_t *footer = detail_container(card);
    lv_obj_set_size(footer, LV_PCT(100), 32);
    lv_obj_set_style_pad_top(footer, 4, 0);
    lv_obj_set_style_pad_column(footer, 8, 0);
    lv_obj_set_style_border_side(footer, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(footer, 1, 0);
    lv_obj_set_style_border_color(footer, lv_color_hex(theme->sep_col), 0);
    lv_obj_set_flex_flow(footer, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(footer, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *hint = project_label(footer, "长消息已折叠", 0, theme->text_faint);
    lv_obj_set_flex_grow(hint, 1);

    row->expand_btn = detail_pill_button(footer, "展开全文 ›", 28, 11,
                                         theme->pill_bg, theme->pill_border,
                                         theme->pill_pressed, accent ? accent : theme->accent,
                                         reader_open, row);
}
