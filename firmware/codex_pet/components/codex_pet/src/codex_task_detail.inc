/* Gemini detail rows are a bounded snapshot for one task. The wire format uses
 * tab-separated fields; the host normalizes whitespace in user-visible names. */
static char *detail_next(char **cursor, char delimiter)
{
    char *field = *cursor;
    if (field) {
        char *end = strchr(field, delimiter);
        if (end) *end++ = 0;
        *cursor = end;
    }
    return field;
}

static lv_obj_t *detail_container(lv_obj_t *parent)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return obj;
}

static lv_obj_t *detail_pill_button(lv_obj_t *parent, const char *text, int height, int pad_hor,
                                    uint32_t bg, uint32_t border, uint32_t pressed, uint32_t ink,
                                    lv_event_cb_t cb, void *data)
{
    lv_obj_t *button = lv_button_create(parent);
    lv_obj_remove_style_all(button);
    lv_obj_set_size(button, LV_SIZE_CONTENT, height);
    lv_obj_set_style_radius(button, height >= 34 ? 10 : 8, 0);
    lv_obj_set_style_pad_hor(button, pad_hor, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(pressed), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
    if (border) {
        lv_obj_set_style_border_width(button, 1, 0);
        lv_obj_set_style_border_color(button, lv_color_hex(border), 0);
    }
    lv_obj_set_flex_flow(button, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(button, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(button, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(button, cb, LV_EVENT_CLICKED, data);

    lv_obj_t *label = project_label(button, text, LV_SIZE_CONTENT, ink);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    return button;
}

static void detail_render(feed_card_t *row, int left_scroll, int right_scroll);

static void detail_close(lv_event_t *e)
{
    feed_card_t *row = lv_event_get_user_data(e);
    if (!row || !row->overlay) return;
    feed_ctx_t *ctx = row->feed ? lv_obj_get_user_data(row->feed) : NULL;
    if (ctx && ctx->overlay_owner == row) ctx->overlay_owner = NULL;
    lv_obj_delete(row->overlay);
    row->overlay = NULL;
    row->steps_view = NULL;
    row->files_view = NULL;
    row->detail_timer = NULL;
    row->file_key[0] = 0;
    if (ctx) update_jump_btn(ctx);
}

static void detail_files(lv_event_t *e)
{
    feed_card_t *row = lv_event_get_user_data(e);
    if (!row) return;
    row->file_key[0] = 0;
    detail_render(row, row->steps_view ? lv_obj_get_scroll_y(row->steps_view) : 0, 0);
}

static void detail_choose_file(lv_event_t *e)
{
    feed_card_t *row = lv_event_get_user_data(e);
    const char *key = lv_obj_get_user_data(lv_event_get_target_obj(e));
    if (!row || !key) return;
    snprintf(row->file_key, sizeof(row->file_key), "%s", key);
    detail_render(row, row->steps_view ? lv_obj_get_scroll_y(row->steps_view) : 0, 0);
}

static void detail_free_key(lv_event_t *e)
{
    lv_free(lv_obj_get_user_data(lv_event_get_target_obj(e)));
}

static void detail_numbers_row(lv_obj_t *parent, const char *plus, const char *minus,
                               int min_col_w, uint32_t unknown_ink)
{
    if (plus[0] == '?' || minus[0] == '?') {
        lv_obj_t *lbl = project_label(parent, "行数未知", LV_SIZE_CONTENT, unknown_ink);
        lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_RIGHT, 0);
        return;
    }
    char value[32];
    snprintf(value, sizeof(value), "+%s", plus);
    lv_obj_t *p = project_label(parent, value, LV_SIZE_CONTENT, DIFF_PLUS_HEX);
    if (min_col_w > 0) lv_obj_set_style_min_width(p, min_col_w, 0);
    lv_obj_set_style_text_align(p, LV_TEXT_ALIGN_RIGHT, 0);

    snprintf(value, sizeof(value), "−%s", minus);
    lv_obj_t *m = project_label(parent, value, LV_SIZE_CONTENT, DIFF_MINUS_HEX);
    if (min_col_w > 0) lv_obj_set_style_min_width(m, min_col_w, 0);
    lv_obj_set_style_text_align(m, LV_TEXT_ALIGN_RIGHT, 0);
}

static void detail_render(feed_card_t *row, int left_scroll, int right_scroll)
{
    if (!row || !row->detail_rows || !row->feed) return;
    char *data = lv_strdup(row->detail_rows);
    if (!data) return;

    feed_ctx_t *ctx = lv_obj_get_user_data(row->feed);
    const codex_theme_t *theme = feed_theme(ctx);
    uint32_t accent = row->icon_bg ? row->icon_bg : theme->accent;
    int32_t lh = lv_font_get_line_height(codex_font_small);

    /* 确保同时只打开一个全屏浮层（关闭其它任务详情或消息阅读浮层） */
    if (ctx && ctx->reader_overlay) {
        lv_obj_delete(ctx->reader_overlay);
        ctx->reader_overlay = NULL;
        ctx->reader_owner = NULL;
    }
    if (ctx && ctx->overlay_owner && ctx->overlay_owner != row) {
        feed_card_t *prev = ctx->overlay_owner;
        if (prev->overlay) lv_obj_delete(prev->overlay);
        prev->overlay = NULL;
        prev->steps_view = NULL;
        prev->files_view = NULL;
        prev->detail_timer = NULL;
        prev->file_key[0] = 0;
        ctx->overlay_owner = NULL;
    }

    if (!row->overlay) {
        row->overlay = detail_container(row->feed);
        lv_obj_set_pos(row->overlay, 0, 0);
        lv_obj_set_size(row->overlay, LV_PCT(100), LV_PCT(100));
        lv_obj_set_style_bg_color(row->overlay, lv_color_hex(theme->panel_bg), 0);
        lv_obj_set_style_bg_opa(row->overlay, LV_OPA_COVER, 0);
        lv_obj_set_style_pad_all(row->overlay, 0, 0);
        lv_obj_set_style_pad_row(row->overlay, 8, 0);
        lv_obj_set_flex_flow(row->overlay, LV_FLEX_FLOW_COLUMN);
        lv_obj_add_flag(row->overlay, LV_OBJ_FLAG_FLOATING | LV_OBJ_FLAG_CLICKABLE);
    } else {
        lv_obj_clean(row->overlay);
        lv_obj_set_style_bg_color(row->overlay, lv_color_hex(theme->panel_bg), 0);
    }
    lv_obj_move_foreground(row->overlay);
    if (ctx) {
        ctx->overlay_owner = row;
        update_jump_btn(ctx);
    }
    row->steps_view = NULL;
    row->files_view = NULL;
    row->detail_timer = NULL;

    /* 先统计步骤总数与当前阶段，方便左栏头直接显示进度徽章 */
    unsigned total_steps = 0, done_steps = 0, active_idx = 0;
    for (const char *p = row->detail_rows; p && *p; ) {
        const char *nl = strchr(p, '\n');
        if (p[0] == 'S' && p[1] == '\t' && p[2] && p[3] == '\t') {
            ++total_steps;
            if (p[2] == 'D') ++done_steps;
            else if (p[2] == 'A' && !active_idx) active_idx = total_steps;
        }
        p = nl ? nl + 1 : NULL;
    }

    lv_obj_t *root = row->overlay;

    /* 1. 顶部统一导航栏：左侧项目身份 + 任务详情，右侧唯一主返回键「‹ 返回消息」 */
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

    const char *proj_txt = row->title ? lv_label_get_text(row->title) : "";
    lv_obj_t *proj_lbl = project_label(top_bar, proj_txt, LV_SIZE_CONTENT, accent);
    lv_obj_set_style_max_width(proj_lbl, 260, 0);

    project_label(top_bar, "·", LV_SIZE_CONTENT, theme->text_faint);
    project_label(top_bar, "任务详情", LV_SIZE_CONTENT, theme->text_strong);

    lv_obj_t *top_spacer = detail_container(top_bar);
    lv_obj_set_size(top_spacer, 0, 1);
    lv_obj_set_flex_grow(top_spacer, 1);

    detail_pill_button(top_bar, "‹ 返回消息", 34, 14,
                       theme->card_bg, theme->card_border, theme->pill_pressed, theme->accent,
                       detail_close, row);

    /* 2. 主体双栏卡片：左栏 464px (任务计划，减少换行)，右栏弹性 366px (文件改动/编辑明细) */
    lv_obj_t *cols = detail_container(root);
    lv_obj_set_size(cols, LV_PCT(100), 0);
    lv_obj_set_flex_grow(cols, 1);
    lv_obj_set_style_pad_column(cols, 10, 0);
    lv_obj_set_flex_flow(cols, LV_FLEX_FLOW_ROW);

    lv_obj_t *left_card = detail_container(cols);
    lv_obj_set_size(left_card, 464, LV_PCT(100));
    lv_obj_set_style_radius(left_card, 12, 0);
    lv_obj_set_style_bg_color(left_card, lv_color_hex(theme->card_bg), 0);
    lv_obj_set_style_bg_opa(left_card, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(left_card, 1, 0);
    lv_obj_set_style_border_color(left_card, lv_color_hex(theme->card_border), 0);
    lv_obj_set_style_pad_hor(left_card, 10, 0);
    lv_obj_set_style_pad_ver(left_card, 8, 0);
    lv_obj_set_style_pad_row(left_card, 6, 0);
    lv_obj_set_flex_flow(left_card, LV_FLEX_FLOW_COLUMN);

    lv_obj_t *right_card = detail_container(cols);
    lv_obj_set_size(right_card, 0, LV_PCT(100));
    lv_obj_set_flex_grow(right_card, 1);
    lv_obj_set_style_radius(right_card, 12, 0);
    lv_obj_set_style_bg_color(right_card, lv_color_hex(theme->card_bg), 0);
    lv_obj_set_style_bg_opa(right_card, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(right_card, 1, 0);
    lv_obj_set_style_border_color(right_card, lv_color_hex(theme->card_border), 0);
    lv_obj_set_style_pad_hor(right_card, 10, 0);
    lv_obj_set_style_pad_ver(right_card, 8, 0);
    lv_obj_set_style_pad_row(right_card, 6, 0);
    lv_obj_set_flex_flow(right_card, LV_FLEX_FLOW_COLUMN);

    /* 左栏头：任务计划 + 步数徽章 + 严格右对齐计时器 */
    lv_obj_t *left_hdr = detail_container(left_card);
    lv_obj_set_size(left_hdr, LV_PCT(100), 34);
    lv_obj_set_style_pad_bottom(left_hdr, 5, 0);
    lv_obj_set_style_pad_column(left_hdr, 8, 0);
    lv_obj_set_style_border_side(left_hdr, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(left_hdr, 1, 0);
    lv_obj_set_style_border_color(left_hdr, lv_color_hex(theme->sep_col), 0);
    lv_obj_set_flex_flow(left_hdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(left_hdr, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    project_label(left_hdr, "任务计划", LV_SIZE_CONTENT, theme->text_strong);
    if (total_steps > 0) {
        char prog[24];
        snprintf(prog, sizeof(prog), "%u/%u", active_idx ? active_idx : done_steps, total_steps);
        lv_obj_t *chip = detail_container(left_hdr);
        lv_obj_set_size(chip, LV_SIZE_CONTENT, 24);
        lv_obj_set_style_radius(chip, 6, 0);
        lv_obj_set_style_pad_hor(chip, 7, 0);
        lv_obj_set_style_bg_color(chip, lv_color_hex(theme->pill_bg), 0);
        lv_obj_set_style_bg_opa(chip, LV_OPA_COVER, 0);
        lv_obj_set_flex_flow(chip, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(chip, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        project_label(chip, prog, LV_SIZE_CONTENT, theme->pill_text);
    }
    lv_obj_t *lh_spacer = detail_container(left_hdr);
    lv_obj_set_size(lh_spacer, 0, 1);
    lv_obj_set_flex_grow(lh_spacer, 1);

    const char *timer_txt = row->time ? lv_label_get_text(row->time) : "";
    row->detail_timer = project_label(left_hdr, timer_txt, LV_SIZE_CONTENT, theme->text_muted);
    lv_obj_set_style_min_width(row->detail_timer, 58, 0);
    lv_obj_set_style_text_align(row->detail_timer, LV_TEXT_ALIGN_RIGHT, 0);

    /* 右栏头：一级显示「文件改动 + 按次累计」，二级左置轻量「‹ 文件」按钮 + 文件名，彻底与右上「‹ 返回消息」隔离防误触 */
    lv_obj_t *right_hdr = detail_container(right_card);
    lv_obj_set_size(right_hdr, LV_PCT(100), 34);
    lv_obj_set_style_pad_bottom(right_hdr, 5, 0);
    lv_obj_set_style_pad_column(right_hdr, 8, 0);
    lv_obj_set_style_border_side(right_hdr, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(right_hdr, 1, 0);
    lv_obj_set_style_border_color(right_hdr, lv_color_hex(theme->sep_col), 0);
    lv_obj_set_flex_flow(right_hdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(right_hdr, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *right_heading = NULL;
    lv_obj_t *right_note = NULL;
    if (!row->file_key[0]) {
        right_heading = project_label(right_hdr, "文件改动", 0, theme->text_strong);
        lv_obj_set_flex_grow(right_heading, 1);
        right_note = project_label(right_hdr, "按次累计", LV_SIZE_CONTENT, theme->text_faint);
    } else {
        detail_pill_button(right_hdr, "‹ 文件", 28, 9,
                           theme->pill_bg, 0, theme->pill_pressed, theme->accent,
                           detail_files, row);
        right_heading = project_label(right_hdr, "", 0, theme->text_strong);
        lv_obj_set_flex_grow(right_heading, 1);
    }

    /* 左右滚动内容区 */
    row->steps_view = detail_container(left_card);
    lv_obj_set_size(row->steps_view, LV_PCT(100), 0);
    lv_obj_set_flex_grow(row->steps_view, 1);
    lv_obj_set_style_pad_right(row->steps_view, 6, 0);
    lv_obj_set_style_pad_row(row->steps_view, 2, 0);
    lv_obj_set_flex_flow(row->steps_view, LV_FLEX_FLOW_COLUMN);
    lv_obj_add_flag(row->steps_view, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(row->steps_view, LV_DIR_VER);
    style_slim_scrollbar(row->steps_view, theme);

    row->files_view = detail_container(right_card);
    lv_obj_set_size(row->files_view, LV_PCT(100), 0);
    lv_obj_set_flex_grow(row->files_view, 1);
    lv_obj_set_style_pad_right(row->files_view, 6, 0);
    lv_obj_set_style_pad_row(row->files_view, row->file_key[0] ? 1 : 6, 0);
    lv_obj_set_flex_flow(row->files_view, LV_FLEX_FLOW_COLUMN);
    lv_obj_add_flag(row->files_view, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(row->files_view, LV_DIR_VER);
    style_slim_scrollbar(row->files_view, theme);

    lv_obj_t *steps = row->steps_view, *files = row->files_view;
    char *cursor = data, *line;
    int step_rows = 0, file_rows = 0;
    bool selected = false;

    while ((line = detail_next(&cursor, '\n')) != NULL) {
        char *fields = line;
        char *kind = detail_next(&fields, '\t');
        char *key = detail_next(&fields, '\t');
        char *name = detail_next(&fields, '\t');
        if (!key || !name) continue;

        if (!strcmp(kind, "S")) {
            bool active = !strcmp(key, "A");
            bool done = !strcmp(key, "D");
            lv_obj_t *item = detail_container(steps);
            lv_obj_set_size(item, LV_PCT(100), LV_SIZE_CONTENT);
            lv_obj_set_style_radius(item, 8, 0);
            lv_obj_set_style_pad_hor(item, 6, 0);
            lv_obj_set_style_pad_ver(item, 3, 0);
            lv_obj_set_style_pad_column(item, 8, 0);
            lv_obj_set_style_bg_color(item, lv_color_hex(active ? theme->pill_bg : theme->card_bg), 0);
            lv_obj_set_style_bg_opa(item, active ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
            lv_obj_set_flex_flow(item, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(item, LV_FLEX_ALIGN_START,
                                  LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

            /* 图标固定与首行文字严格垂直居中对齐 */
            lv_obj_t *icon_box = detail_container(item);
            lv_obj_set_size(icon_box, 20, lh);
            lv_obj_set_flex_flow(icon_box, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(icon_box, LV_FLEX_ALIGN_CENTER,
                                  LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            if (active) {
                lv_obj_t *spin = lv_spinner_create(icon_box);
                lv_obj_set_size(spin, 16, 16);
                lv_spinner_set_anim_params(spin, 950, 110);
                lv_obj_set_style_arc_width(spin, 2, LV_PART_MAIN);
                lv_obj_set_style_arc_color(spin, lv_color_hex(theme->pill_border), LV_PART_MAIN);
                lv_obj_set_style_arc_width(spin, 2, LV_PART_INDICATOR);
                lv_obj_set_style_arc_color(spin, lv_color_hex(accent), LV_PART_INDICATOR);
            } else {
                project_label(icon_box, done ? "✓" : "○", LV_SIZE_CONTENT,
                              done ? DIFF_PLUS_HEX : theme->text_faint);
            }

            lv_obj_t *label = lv_label_create(item);
            lv_obj_set_style_text_font(label, codex_font_small, 0);
            lv_obj_set_width(label, 0);
            lv_obj_set_height(label, LV_SIZE_CONTENT);
            lv_obj_set_flex_grow(label, 1);
            lv_obj_set_style_text_line_space(label, 2, 0);
            lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
            lv_obj_set_style_text_color(label, lv_color_hex(active ? theme->text_primary
                                                           : done ? theme->text_sub
                                                                  : theme->text_sub), 0);
            lv_label_set_text(label, name);
            ++step_rows;
        } else if (!strcmp(kind, "F")) {
            char *count = detail_next(&fields, '\t'), *plus = detail_next(&fields, '\t');
            char *minus = detail_next(&fields, '\t');
            if (!count || !plus || !minus || !fields) continue;

            if (!row->file_key[0]) {
                lv_obj_t *item = lv_button_create(files);
                lv_obj_remove_style_all(item);
                lv_obj_set_size(item, LV_PCT(100), LV_SIZE_CONTENT);
                lv_obj_set_style_radius(item, 9, 0);
                lv_obj_set_style_bg_color(item, lv_color_hex(theme->btn_bg), 0);
                lv_obj_set_style_bg_color(item, lv_color_hex(theme->btn_pressed), LV_STATE_PRESSED);
                lv_obj_set_style_bg_opa(item, LV_OPA_COVER, 0);
                lv_obj_set_style_border_width(item, 1, 0);
                lv_obj_set_style_border_color(item, lv_color_hex(theme->pill_border), 0);
                lv_obj_set_style_pad_hor(item, 10, 0);
                lv_obj_set_style_pad_ver(item, 7, 0);
                lv_obj_set_style_pad_row(item, 2, 0);
                lv_obj_set_flex_flow(item, LV_FLEX_FLOW_COLUMN);
                lv_obj_remove_flag(item, LV_OBJ_FLAG_SCROLLABLE);

                lv_obj_t *r1 = detail_container(item);
                lv_obj_set_size(r1, LV_PCT(100), lh);
                lv_obj_set_style_pad_column(r1, 6, 0);
                lv_obj_set_flex_flow(r1, LV_FLEX_FLOW_ROW);
                lv_obj_set_flex_align(r1, LV_FLEX_ALIGN_START,
                                      LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
                lv_obj_t *fname = project_label(r1, name, 0, theme->text_strong);
                lv_obj_set_flex_grow(fname, 1);
                project_label(r1, "›", LV_SIZE_CONTENT, accent);

                lv_obj_t *r2 = detail_container(item);
                lv_obj_set_size(r2, LV_PCT(100), lh);
                lv_obj_set_style_pad_column(r2, 8, 0);
                lv_obj_set_flex_flow(r2, LV_FLEX_FLOW_ROW);
                lv_obj_set_flex_align(r2, LV_FLEX_ALIGN_START,
                                      LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
                char hits[48];
                snprintf(hits, sizeof(hits), "%s 次编辑", count);
                lv_obj_t *hlbl = project_label(r2, hits, 0, theme->text_sub);
                lv_obj_set_flex_grow(hlbl, 1);
                detail_numbers_row(r2, plus, minus, 0, theme->text_faint);

                lv_obj_set_user_data(item, lv_strdup(key));
                lv_obj_add_event_cb(item, detail_choose_file, LV_EVENT_CLICKED, row);
                lv_obj_add_event_cb(item, detail_free_key, LV_EVENT_DELETE, NULL);
                ++file_rows;
            } else if (!strcmp(row->file_key, key)) {
                selected = true;
                lv_label_set_text(right_heading, name);
                int seq = atoi(count);
                char *edit;
                while ((edit = detail_next(&fields, ',')) != NULL) {
                    char *plus_edit = detail_next(&edit, '/');
                    if (!edit) continue;
                    lv_obj_t *erow = detail_container(files);
                    lv_obj_set_size(erow, LV_PCT(100), 31);
                    lv_obj_set_style_radius(erow, 6, 0);
                    lv_obj_set_style_pad_hor(erow, 8, 0);
                    lv_obj_set_style_pad_column(erow, 8, 0);
                    lv_obj_set_style_bg_color(erow, lv_color_hex(theme->btn_bg), 0);
                    lv_obj_set_style_bg_opa(erow, (file_rows % 2 == 0) ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
                    lv_obj_set_flex_flow(erow, LV_FLEX_FLOW_ROW);
                    lv_obj_set_flex_align(erow, LV_FLEX_ALIGN_START,
                                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

                    char title[48];
                    snprintf(title, sizeof(title), "第 %d 次编辑", seq--);
                    lv_obj_t *tlbl = project_label(erow, title, 0, theme->text_sub);
                    lv_obj_set_flex_grow(tlbl, 1);
                    detail_numbers_row(erow, plus_edit, edit, 54, theme->text_faint);
                    ++file_rows;
                }
            }
        }
    }
    lv_free(data);

    if (!selected && row->file_key[0]) {
        row->file_key[0] = 0;
        detail_render(row, left_scroll, 0);
        return;
    }
    if (right_note && !file_rows) lv_obj_add_flag(right_note, LV_OBJ_FLAG_HIDDEN);
    if (!step_rows) project_label(steps, "本轮暂无任务清单", LV_PCT(100), theme->text_faint);
    if (!file_rows) project_label(files, "本轮暂无已确认的文件编辑", LV_PCT(100), theme->text_faint);
    lv_obj_update_layout(root);
    lv_obj_scroll_to_y(steps, left_scroll, LV_ANIM_OFF);
    lv_obj_scroll_to_y(files, right_scroll, LV_ANIM_OFF);
}

static void detail_open(lv_event_t *e)
{
    feed_card_t *row = lv_event_get_user_data(e);
    detail_render(row, 0, 0);
}

static void ensure_detail_footer(lv_obj_t *card, feed_card_t *row, const codex_theme_t *theme)
{
    if (row->footer_row) return;
    uint32_t accent = row->icon_bg ? row->icon_bg : theme->accent;
    lv_obj_t *footer = detail_container(card);
    row->footer_row = footer;
    lv_obj_set_size(footer, LV_PCT(100), 33);
    lv_obj_set_style_pad_top(footer, 3, 0);
    lv_obj_set_style_pad_column(footer, 8, 0);
    lv_obj_set_style_border_side(footer, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(footer, 1, 0);
    lv_obj_set_style_border_color(footer, lv_color_hex(theme->sep_col), 0);
    lv_obj_set_flex_flow(footer, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(footer, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    row->detail_hint = project_label(footer, "", 0, theme->text_sub);
    lv_obj_set_flex_grow(row->detail_hint, 1);

    row->plus_label = project_label(footer, "", LV_SIZE_CONTENT, DIFF_PLUS_HEX);
    lv_obj_add_flag(row->plus_label, LV_OBJ_FLAG_HIDDEN);

    row->minus_label = project_label(footer, "", LV_SIZE_CONTENT, DIFF_MINUS_HEX);
    lv_obj_add_flag(row->minus_label, LV_OBJ_FLAG_HIDDEN);

    detail_pill_button(footer, "查看详情 ›", 30, 12,
                       theme->pill_bg, theme->pill_border, theme->pill_pressed, accent,
                       detail_open, row);
}

static lv_obj_t *find_detail_target(feed_ctx_t *ctx, const char *key)
{
    lv_obj_t *containers[2] = { ctx->active_list, ctx->list };
    for (int c = 0; c < 2; ++c) {
        lv_obj_t *box = containers[c];
        if (!box) continue;
        uint32_t n = lv_obj_get_child_count(box);
        for (uint32_t i = 0; i < n; ++i) {
            lv_obj_t *card = lv_obj_get_child(box, i);
            feed_card_t *row = lv_obj_get_user_data(card);
            if (row && strcmp(row->task_id, key) == 0) return card;
        }
    }
    return NULL;
}

void codex_feed_set_task_detail(lv_obj_t *feed, const char *key, const char *summary, const char *rows)
{
    feed_ctx_t *ctx = feed ? lv_obj_get_user_data(feed) : NULL;
    if (!ctx || !key || !*key || !rows || !*rows) return;
    lv_obj_t *card = find_detail_target(ctx, key);
    if (!card) return;
    feed_card_t *row = lv_obj_get_user_data(card);
    if (!row) return;

    char *new_rows = lv_strdup(rows);
    if (!new_rows) return;
    lv_free(row->detail_rows);
    row->detail_rows = new_rows;
    row->feed = feed;

    const codex_theme_t *theme = feed_theme(ctx);
    ensure_detail_footer(card, row, theme);
    if (row->running && row->step_track) {
        update_step_track_from_detail(row, rows);
    }

    char *caption = lv_strdup(summary ? summary : "");
    if (caption) {
        char *action = caption;
        if (row->stage_label) {
            if (!strncmp(caption, "阶段 ", strlen("阶段 "))) {
                char *sep = strstr(caption, "   ·   ");
                action = sep ? sep + strlen("   ·   ") : caption + strlen(caption);
                if (sep) *sep = 0;
                lv_label_set_text(row->stage_label, caption);
                lv_obj_clear_flag(row->stage_label, LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_add_flag(row->stage_label, LV_OBJ_FLAG_HIDDEN);
            }
        }
        char *plus = strstr(action, "   +");
        if (!plus) plus = strstr(action, "  +");
        char *minus = plus ? strstr(plus, "  −") : NULL;
        size_t minus_skip = 2;
        if (plus && !minus) { minus = strstr(plus, "  -"); minus_skip = 2; }
        if (plus && minus) {
            char *cut = plus;
            while (cut > action && cut[-1] == ' ') --cut;
            while (*plus == ' ') ++plus;
            *cut = 0;
            *minus = 0;
            lv_label_set_text(row->plus_label, plus);
            lv_label_set_text(row->minus_label, minus + minus_skip);
            lv_obj_clear_flag(row->plus_label, LV_OBJ_FLAG_HIDDEN);
            lv_obj_clear_flag(row->minus_label, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(row->plus_label, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(row->minus_label, LV_OBJ_FLAG_HIDDEN);
        }
        lv_label_set_text(row->detail_hint, action);
        lv_free(caption);
    }

    if (row->overlay) {
        detail_render(row,
                      row->steps_view ? lv_obj_get_scroll_y(row->steps_view) : 0,
                      row->files_view ? lv_obj_get_scroll_y(row->files_view) : 0);
    }
    update_project_summary(feed);
    ESP_LOGI(TAG, "Gemini task details id=%s bytes=%u", key, (unsigned)strlen(rows));
}
