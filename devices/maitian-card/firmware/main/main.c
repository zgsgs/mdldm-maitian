// 麦田手持卡：通过 Wi-Fi 读麦田的只读小组件接口，分屏显示自媒体数据
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/event_groups.h"
#include "driver/spi_master.h"
#include "driver/ledc.h"
#include "driver/i2c_master.h"
#include "driver/usb_serial_jtag.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lvgl_port.h"
#include "lvgl_private.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_sleep.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "cJSON.h"
#include "board.h"

static const char *TAG = "maitian";

LV_FONT_DECLARE(f_cn13);
LV_FONT_DECLARE(f_cn16);
LV_FONT_DECLARE(f_cn18b);
LV_FONT_DECLARE(f_num22);
LV_FONT_DECLARE(f_num40);
LV_FONT_DECLARE(f_num30);
LV_IMAGE_DECLARE(img_logo_s);
LV_IMAGE_DECLARE(img_logo_l);
LV_IMAGE_DECLARE(ic_bilibili);
LV_IMAGE_DECLARE(ic_douyin);
LV_IMAGE_DECLARE(ic_xhs);
LV_IMAGE_DECLARE(ic_channels);
LV_IMAGE_DECLARE(ic_youtube);
LV_IMAGE_DECLARE(ic_x);
LV_IMAGE_DECLARE(ic_zsz);

// 线上麦田的配色
#define C_BG 0xf5f5f7
#define C_CARD 0xffffff
#define C_T1 0x1d1d1f
#define C_T2 0x6e6e73
#define C_T3 0xa1a1a6
#define C_LINE 0xececf0
#define C_ACCENT 0x0071e3
#define C_GOOD 0x1f9d4c
#define C_GOOD_BG 0xe7f6ec
#define C_INFO_BG 0xe6f0fc
#define C_CRIT 0xd70015
#define C_CRIT_BG 0xfde8ea

// ---------- 数据 ----------
#define MAX_PLAT 8
typedef struct {
    char id[12];
    char name[20];
    int total, today, week;
} plat_t;
typedef struct {
    uint32_t magic;
    int total, today, week;
    plat_t plat[MAX_PLAT];
    int nplat;
    bool has_latest;
    char title[120];
    int views, inter, hours;
    bool has_site;
    char site_name[28];
    int users, reg, vip;
    int revenue;
    char updated[8];
} data_t;
#define DATA_MAGIC 0x4d543031
static RTC_DATA_ATTR data_t D; // 深睡后保留，唤醒先显示上次的数

static const struct {
    const char *id;
    uint32_t color;
    const lv_image_dsc_t *icon;
} PLATS[] = {
    {"bilibili", 0x00a1d6, &ic_bilibili}, {"douyin", 0x1d1d1f, &ic_douyin}, {"xhs", 0xff2442, &ic_xhs}, {"channels", 0xfa9d3b, &ic_channels},
    {"youtube", 0xff0033, &ic_youtube},   {"x", 0x6e6e73, &ic_x},           {"instagram", 0xd6246e, NULL}, {"threads", 0x101010, NULL},
};
static int plat_meta(const char *id)
{
    for (int i = 0; i < (int)(sizeof(PLATS) / sizeof(PLATS[0])); i++)
        if (!strcmp(PLATS[i].id, id)) return i;
    return -1;
}

// ---------- 配置（NVS，串口写入，不进源码） ----------
#define MAX_WIFI 3
static char cfg_ssid[MAX_WIFI][33], cfg_pass[MAX_WIFI][65];
static char cfg_host[64] = "", cfg_token[96], cfg_pin[10] = "UUDDO"; // host 和 token 用串口写入；pin 是收入页的按键密码，建议改掉
static int cfg_sleep = 1;

static void cfg_load(void)
{
    nvs_handle_t h;
    if (nvs_open("mt", NVS_READONLY, &h) != ESP_OK) return;
    size_t n;
    for (int i = 0; i < MAX_WIFI; i++) {
        char k[8];
        snprintf(k, sizeof k, "ssid%d", i);
        n = sizeof cfg_ssid[i];
        nvs_get_str(h, k, cfg_ssid[i], &n);
        snprintf(k, sizeof k, "pass%d", i);
        n = sizeof cfg_pass[i];
        nvs_get_str(h, k, cfg_pass[i], &n);
    }
    n = sizeof cfg_host;
    nvs_get_str(h, "host", cfg_host, &n);
    n = sizeof cfg_token;
    nvs_get_str(h, "token", cfg_token, &n);
    n = sizeof cfg_pin;
    nvs_get_str(h, "pin", cfg_pin, &n);
    int32_t v;
    if (nvs_get_i32(h, "sleep", &v) == ESP_OK) cfg_sleep = v;
    nvs_close(h);
}
static void cfg_set(const char *k, const char *v)
{
    nvs_handle_t h;
    if (nvs_open("mt", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_str(h, k, v);
    nvs_commit(h);
    nvs_close(h);
}
static void cfg_set_i(const char *k, int v)
{
    nvs_handle_t h;
    if (nvs_open("mt", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_i32(h, k, v);
    nvs_commit(h);
    nvs_close(h);
}

// ---------- 小工具 ----------
static const char *commas(int v, char *buf)
{
    char t[16];
    int n = snprintf(t, sizeof t, "%d", v < 0 ? -v : v), o = 0;
    if (v < 0) buf[o++] = '-';
    for (int i = 0; i < n; i++) {
        buf[o++] = t[i];
        if ((n - i - 1) % 3 == 0 && i != n - 1) buf[o++] = ',';
    }
    buf[o] = 0;
    return buf;
}
static const char *signedc(int v, char *buf)
{
    char t[20];
    snprintf(buf, 24, "%s%s", v > 0 ? "+" : "", commas(v, t));
    return buf;
}

// ---------- 界面 ----------
enum { PG_OVERVIEW, PG_PLATS, PG_LATEST, PG_SITE, PG_REVENUE, PG_COUNT };
static lv_obj_t *pages[PG_COUNT], *dots[PG_COUNT], *lbl_status, *lbl_batt, *batt_fill, *wifi_dot, *splash, *splash_msg;
static int cur_page;
// 各页控件
static lv_obj_t *ov_total, *ov_today, *ov_week, *ov_bar, *ov_legend[4];
static lv_obj_t *pl_card;
static lv_obj_t *la_when, *la_title, *la_views, *la_inter;
static lv_obj_t *st_name, *st_users, *st_reg, *st_vip;
static lv_obj_t *rv_lock, *rv_open, *rv_amount, *rv_dots[8], *rv_hint;
static bool rv_unlocked, rv_input;
static char rv_buf[10];

static lv_obj_t *box(lv_obj_t *p, int x, int y, int w, int h, uint32_t bg, int radius)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}
static lv_obj_t *card(lv_obj_t *p, int y, int h)
{
    lv_obj_t *o = box(p, 0, y, 220, h, C_CARD, 16);
    lv_obj_set_style_border_width(o, 1, 0);
    lv_obj_set_style_border_color(o, lv_color_hex(0xe9e9ee), 0);
    return o;
}
static lv_obj_t *text(lv_obj_t *p, const lv_font_t *f, uint32_t color, int x, int y, const char *s)
{
    lv_obj_t *l = lv_label_create(p);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_pos(l, x, y);
    lv_label_set_text(l, s);
    return l;
}
// 胶囊标签：返回里面的 label
static lv_obj_t *pill(lv_obj_t *p, int x, int y, uint32_t bg, uint32_t fg, const char *s)
{
    lv_obj_t *o = box(p, x, y, LV_SIZE_CONTENT, 26, bg, 13);
    lv_obj_set_style_pad_hor(o, 10, 0);
    lv_obj_t *l = lv_label_create(o);
    lv_obj_set_style_text_font(l, &f_cn13, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(fg), 0);
    lv_label_set_text(l, s);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
    return l;
}

static void build_overview(lv_obj_t *pg)
{
    lv_obj_t *c = card(pg, 0, 140);
    text(c, &f_cn13, C_T2, 16, 14, "全网粉丝");
    ov_total = text(c, &f_num40, C_T1, 15, 36, "--");
    ov_today = pill(c, 16, 98, C_GOOD_BG, C_GOOD, "今日 --");
    ov_week = pill(c, 110, 98, C_INFO_BG, C_ACCENT, "7 天 --");
    c = card(pg, 150, 98);
    text(c, &f_cn13, C_T2, 16, 14, "平台分布");
    ov_bar = box(c, 16, 38, 188, 10, C_LINE, 5);
    lv_obj_set_style_clip_corner(ov_bar, true, 0);
    for (int i = 0; i < 4; i++) {
        ov_legend[i] = box(c, 16 + (i % 2) * 98, 57 + (i / 2) * 19, 94, 16, C_CARD, 0);
        lv_obj_set_style_bg_opa(ov_legend[i], LV_OPA_TRANSP, 0);
    }
}
static void build_plats(lv_obj_t *pg) { pl_card = card(pg, 0, 248); }
static void build_latest(lv_obj_t *pg)
{
    lv_obj_t *c = card(pg, 0, 248);
    la_when = text(c, &f_cn13, C_T2, 16, 14, "最新一期");
    la_title = text(c, &f_cn16, C_T1, 16, 40, "");
    lv_obj_set_size(la_title, 188, 66);
    lv_label_set_long_mode(la_title, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_line_space(la_title, 4, 0);
    lv_obj_t *ln = box(c, 16, 120, 188, 1, C_LINE, 0);
    (void)ln;
    text(c, &f_cn13, C_T2, 16, 134, "全平台播放");
    la_views = text(c, &f_num40, C_T1, 15, 154, "--");
    la_inter = pill(c, 16, 208, C_INFO_BG, C_ACCENT, "互动 --");
}
static void build_site(lv_obj_t *pg)
{
    lv_obj_t *c = card(pg, 0, 248);
    lv_obj_t *ic = lv_image_create(c);
    lv_image_set_src(ic, &ic_zsz);
    lv_obj_set_pos(ic, 16, 16);
    st_name = text(c, &f_cn16, C_T1, 50, 20, "知识站");
    text(c, &f_cn13, C_T2, 16, 66, "注册用户");
    st_users = text(c, &f_num40, C_T1, 15, 88, "--");
    lv_obj_t *ln = box(c, 16, 150, 188, 1, C_LINE, 0);
    (void)ln;
    text(c, &f_cn13, C_T2, 16, 164, "近 7 天");
    st_reg = pill(c, 16, 190, C_GOOD_BG, C_GOOD, "注册 --");
    st_vip = pill(c, 112, 190, 0xeeeefc, 0x5e5ce6, "VIP --");
}
static void build_revenue(lv_obj_t *pg)
{
    lv_obj_t *c = card(pg, 0, 248);
    text(c, &f_cn13, C_T2, 16, 14, "知识站收入");
    // 锁定态
    rv_lock = box(c, 0, 36, 220, 210, C_CARD, 0);
    lv_obj_set_style_bg_opa(rv_lock, LV_OPA_TRANSP, 0);
    lv_obj_t *qr = lv_qrcode_create(rv_lock);
    lv_qrcode_set_size(qr, 108);
    lv_qrcode_set_dark_color(qr, lv_color_hex(C_T1));
    lv_qrcode_set_light_color(qr, lv_color_hex(C_CARD));
    char url[96];
    snprintf(url, sizeof url, "https://%s", cfg_host);
    lv_qrcode_update(qr, url, strlen(url));
    lv_obj_align(qr, LV_ALIGN_TOP_MID, 0, 4);
    lv_obj_t *l = text(rv_lock, &f_cn13, C_T2, 0, 0, "扫码在手机上看");
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 120);
    int n = strlen(cfg_pin);
    for (int i = 0; i < n; i++) rv_dots[i] = box(rv_lock, 110 - (n * 16 - 6) / 2 + i * 16, 152, 10, 10, C_LINE, 5);
    rv_hint = text(rv_lock, &f_cn13, C_T3, 0, 0, "按确认键输入密码");
    lv_obj_set_width(rv_hint, 220);
    lv_obj_set_style_text_align(rv_hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(rv_hint, 0, 176);
    // 解锁态
    rv_open = box(c, 0, 36, 220, 210, C_CARD, 0);
    lv_obj_set_style_bg_opa(rv_open, LV_OPA_TRANSP, 0);
    text(rv_open, &f_cn13, C_T2, 16, 30, "近 7 天收入");
    rv_amount = text(rv_open, &f_num40, C_T1, 15, 54, "--");
    pill(rv_open, 16, 124, C_GOOD_BG, C_GOOD, "已解锁");
    text(rv_open, &f_cn13, C_T3, 16, 176, "离开本页自动上锁");
    lv_obj_add_flag(rv_open, LV_OBJ_FLAG_HIDDEN);
}

static void rv_refresh(void)
{
    int n = strlen(cfg_pin), k = strlen(rv_buf);
    for (int i = 0; i < n; i++) lv_obj_set_style_bg_color(rv_dots[i], lv_color_hex(rv_input && i < k ? C_ACCENT : C_LINE), 0);
    if (rv_unlocked) {
        lv_obj_add_flag(rv_lock, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(rv_open, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(rv_lock, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(rv_open, LV_OBJ_FLAG_HIDDEN);
    }
}
static void rv_relock(void)
{
    rv_unlocked = rv_input = false;
    rv_buf[0] = 0;
    lv_label_set_text(rv_hint, "按确认键输入密码");
    lv_obj_set_style_text_color(rv_hint, lv_color_hex(C_T3), 0);
    rv_refresh();
}

static void show_page(int p)
{
    if (cur_page == PG_REVENUE && p != PG_REVENUE) rv_relock();
    cur_page = p;
    for (int i = 0; i < PG_COUNT; i++) {
        if (i == p) {
            lv_obj_remove_flag(pages[i], LV_OBJ_FLAG_HIDDEN);
            lv_obj_fade_in(pages[i], 140, 0);
        } else
            lv_obj_add_flag(pages[i], LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_width(dots[i], i == p ? 16 : 6);
        lv_obj_set_style_bg_color(dots[i], lv_color_hex(i == p ? C_T1 : 0xc7c7cc), 0);
    }
}

static void build_ui(void)
{
    lv_obj_t *s = lv_screen_active();
    lv_obj_set_style_bg_color(s, lv_color_hex(C_BG), 0);
    lv_obj_remove_flag(s, LV_OBJ_FLAG_SCROLLABLE);
    // 顶栏
    lv_obj_t *lg = lv_image_create(s);
    lv_image_set_src(lg, &img_logo_s);
    lv_obj_set_pos(lg, 12, 7);
    text(s, &f_cn18b, C_T1, 40, 11, "麦田");
    wifi_dot = box(s, 176, 17, 8, 8, 0xc7c7cc, 4);
    lv_obj_t *bt = box(s, 192, 13, 30, 16, C_BG, 5);
    lv_obj_set_style_border_width(bt, 2, 0);
    lv_obj_set_style_border_color(bt, lv_color_hex(0xb4b4bb), 0);
    batt_fill = box(bt, 2, 2, 22, 8, C_GOOD, 2);
    box(s, 223, 18, 3, 6, 0xb4b4bb, 1);
    lbl_batt = NULL;
    // 内容区
    void (*build[PG_COUNT])(lv_obj_t *) = {build_overview, build_plats, build_latest, build_site, build_revenue};
    for (int i = 0; i < PG_COUNT; i++) {
        pages[i] = box(s, 10, 44, 220, 250, C_BG, 0);
        lv_obj_set_style_bg_opa(pages[i], LV_OPA_TRANSP, 0);
        build[i](pages[i]);
    }
    // 底栏：页码点 + 状态
    lv_obj_t *dotrow = lv_obj_create(s);
    lv_obj_remove_style_all(dotrow);
    lv_obj_set_size(dotrow, LV_SIZE_CONTENT, 6);
    lv_obj_set_flex_flow(dotrow, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(dotrow, 5, 0);
    lv_obj_set_pos(dotrow, 12, 304);
    for (int i = 0; i < PG_COUNT; i++) {
        dots[i] = lv_obj_create(dotrow);
        lv_obj_remove_style_all(dots[i]);
        lv_obj_set_size(dots[i], 6, 6);
        lv_obj_set_style_radius(dots[i], 3, 0);
        lv_obj_set_style_bg_opa(dots[i], LV_OPA_COVER, 0);
    }
    lbl_status = text(s, &f_cn13, C_T3, 0, 0, "");
    lv_obj_set_width(lbl_status, 130);
    lv_obj_set_style_text_align(lbl_status, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(lbl_status, 98, 299);
    show_page(0);
}

static void build_splash(const char *msg)
{
    splash = box(lv_screen_active(), 0, 0, LCD_HRES, LCD_VRES, C_BG, 0);
    lv_obj_t *lg = lv_image_create(splash);
    lv_image_set_src(lg, &img_logo_l);
    lv_obj_align(lg, LV_ALIGN_CENTER, 0, -40);
    lv_obj_t *l = text(splash, &f_cn18b, C_T1, 0, 0, "麦田");
    lv_obj_align(l, LV_ALIGN_CENTER, 0, 34);
    splash_msg = text(splash, &f_cn13, C_T2, 0, 0, msg);
    lv_obj_set_width(splash_msg, 220);
    lv_obj_set_style_text_align(splash_msg, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(splash_msg, LV_ALIGN_CENTER, 0, 66);
}

static void set_status(const char *s)
{
    lvgl_port_lock(0);
    lv_label_set_text(lbl_status, s);
    if (splash) lv_label_set_text(splash_msg, s);
    lvgl_port_unlock();
}

static void set_big(lv_obj_t *l, const char *s)
{
    lv_point_t sz;
    lv_text_get_size(&sz, s, &f_num40, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    lv_obj_set_style_text_font(l, sz.x > 190 ? &f_num30 : &f_num40, 0);
    lv_obj_set_style_translate_y(l, sz.x > 190 ? 6 : 0, 0);
    lv_label_set_text(l, s);
}
// 把数据刷到界面（调用方持有 LVGL 锁）
static void render(void)
{
    char a[24], b[24];
    if (D.magic != DATA_MAGIC) return;
    set_big(ov_total, commas(D.total, a));
    lv_label_set_text_fmt(ov_today, "今日 %s", signedc(D.today, a));
    lv_label_set_text_fmt(ov_week, "7 天 %s", signedc(D.week, a));
    lv_obj_update_layout(lv_obj_get_parent(ov_today));
    lv_obj_set_x(lv_obj_get_parent(ov_week), 16 + lv_obj_get_width(lv_obj_get_parent(ov_today)) + 8);

    // 按粉丝数排序
    int idx[MAX_PLAT], n = 0;
    for (int i = 0; i < D.nplat; i++)
        if (D.plat[i].total > 0) idx[n++] = i;
    for (int i = 0; i < n; i++)
        for (int j = i + 1; j < n; j++)
            if (D.plat[idx[j]].total > D.plat[idx[i]].total) {
                int t = idx[i];
                idx[i] = idx[j];
                idx[j] = t;
            }
    // 分布条
    lv_obj_clean(ov_bar);
    int x = 0;
    for (int i = 0; i < n && D.total > 0; i++) {
        plat_t *p = &D.plat[idx[i]];
        int m = plat_meta(p->id), w = (int)((int64_t)188 * p->total / D.total);
        if (i == n - 1) w = 188 - x;
        if (w < 1) continue;
        box(ov_bar, x, 0, w > 1 ? w - 1 : w, 10, m >= 0 ? PLATS[m].color : C_T3, 0);
        x += w;
    }
    for (int i = 0; i < 4; i++) {
        lv_obj_clean(ov_legend[i]);
        if (i >= n || D.total <= 0) continue;
        plat_t *p = &D.plat[idx[i]];
        int m = plat_meta(p->id);
        box(ov_legend[i], 0, 4, 8, 8, m >= 0 ? PLATS[m].color : C_T3, 4);
        lv_obj_t *l = text(ov_legend[i], &f_cn13, C_T2, 12, 0, "");
        lv_label_set_text_fmt(l, "%s %d%%", p->name, (int)((int64_t)100 * p->total / D.total));
    }
    // 平台列表
    lv_obj_clean(pl_card);
    for (int i = 0; i < n && i < 6; i++) {
        plat_t *p = &D.plat[idx[i]];
        int m = plat_meta(p->id), y = 4 + i * 40;
        if (m >= 0 && PLATS[m].icon) {
            lv_obj_t *ic = lv_image_create(pl_card);
            lv_image_set_src(ic, PLATS[m].icon);
            lv_obj_set_pos(ic, 14, y + 7);
        } else {
            lv_obj_t *t = box(pl_card, 14, y + 7, 26, 26, m >= 0 ? PLATS[m].color : C_T3, 7);
            lv_obj_t *l = text(t, &f_cn13, 0xffffff, 0, 0, "");
            char ini[2] = {p->name[0] >= 'a' && p->name[0] <= 'z' ? p->name[0] - 32 : p->name[0], 0};
            lv_label_set_text(l, (unsigned char)p->name[0] < 128 ? ini : "");
            lv_obj_center(l);
        }
        text(pl_card, &f_cn16, C_T1, 50, y + 3, p->name);
        lv_obj_t *d = text(pl_card, &f_cn13, p->today > 0 ? C_GOOD : p->today < 0 ? C_CRIT : C_T3, 50, y + 22, "");
        lv_label_set_text_fmt(d, "今日 %s", signedc(p->today, a));
        lv_obj_t *t = text(pl_card, &f_num22, C_T1, 0, 0, commas(p->total, b));
        lv_obj_align(t, LV_ALIGN_TOP_RIGHT, -14, y + 9);
        if (i < n - 1 && i < 5) box(pl_card, 50, y + 39, 156, 1, C_LINE, 0);
    }
    // 最新一期
    if (D.has_latest) {
        if (D.hours < 1)
            lv_label_set_text(la_when, "最新一期 · 刚刚发布");
        else if (D.hours < 48)
            lv_label_set_text_fmt(la_when, "最新一期 · %d 小时前", D.hours);
        else
            lv_label_set_text_fmt(la_when, "最新一期 · %d 天前", D.hours / 24);
        lv_label_set_text(la_title, D.title);
        set_big(la_views, commas(D.views, a));
        lv_label_set_text_fmt(la_inter, "互动 %s", commas(D.inter, a));
    } else {
        lv_label_set_text(la_title, "还没有已发布的内容");
    }
    // 知识站
    if (D.has_site) {
        lv_label_set_text(st_name, D.site_name);
        set_big(st_users, commas(D.users, a));
        lv_label_set_text_fmt(st_reg, "注册 %s", signedc(D.reg, a));
        lv_label_set_text_fmt(st_vip, "VIP %s", signedc(D.vip, a));
        lv_obj_update_layout(lv_obj_get_parent(st_reg));
        lv_obj_set_x(lv_obj_get_parent(st_vip), 16 + lv_obj_get_width(lv_obj_get_parent(st_reg)) + 8);
        snprintf(b, sizeof b, "¥%s", commas(D.revenue, a));
        set_big(rv_amount, b);
    }
    lv_label_set_text_fmt(lbl_status, "%s 更新", D.updated);
    if (splash) {
        lv_obj_delete(splash);
        splash = NULL;
    }
}

// ---------- 屏幕与截图 ----------
static lv_display_flush_cb_t orig_flush;
static volatile bool shot_on;
static void flush_wrap(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
    if (shot_on) {
        int n = lv_area_get_width(a) * lv_area_get_height(a) * 2;
        printf("\n#SHOT %d %d %d %d ", (int)a->x1, (int)a->y1, (int)a->x2, (int)a->y2);
        for (int i = 0; i < n; i++) printf("%02x", px[i]);
        printf("\n");
        if (a->y2 >= LCD_VRES - 1) {
            shot_on = false;
            printf("#SHOTEND\n");
        }
    }
    orig_flush(d, a, px);
}
static void backlight(int pct)
{
    static bool inited;
    if (!inited) {
        ledc_timer_config_t t = {.speed_mode = LEDC_LOW_SPEED_MODE, .timer_num = LEDC_TIMER_0, .duty_resolution = LEDC_TIMER_10_BIT, .freq_hz = 5000, .clk_cfg = LEDC_AUTO_CLK};
        ledc_timer_config(&t);
        ledc_channel_config_t c = {.gpio_num = PIN_LCD_BL, .speed_mode = LEDC_LOW_SPEED_MODE, .channel = LEDC_CHANNEL_0, .timer_sel = LEDC_TIMER_0, .duty = 0};
        ledc_channel_config(&c);
        inited = true;
    }
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, 1023 * pct / 100);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}
static void display_init(void)
{
    spi_bus_config_t bus = {.mosi_io_num = PIN_LCD_MOSI, .miso_io_num = -1, .sclk_io_num = PIN_LCD_SCLK, .quadwp_io_num = -1, .quadhd_io_num = -1, .max_transfer_sz = LCD_HRES * 40 * 2};
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO));
    esp_lcd_panel_io_handle_t io;
    esp_lcd_panel_io_spi_config_t ioc = {.cs_gpio_num = PIN_LCD_CS, .dc_gpio_num = PIN_LCD_DC, .spi_mode = 0, .pclk_hz = LCD_PCLK_HZ, .trans_queue_depth = 10, .lcd_cmd_bits = 8, .lcd_param_bits = 8};
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI2_HOST, &ioc, &io));
    esp_lcd_panel_handle_t panel;
    esp_lcd_panel_dev_config_t pc = {.reset_gpio_num = -1, .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB, .bits_per_pixel = 16};
    ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(io, &pc, &panel));
    esp_lcd_panel_reset(panel);
    esp_lcd_panel_init(panel);
    esp_lcd_panel_invert_color(panel, true);
    esp_lcd_panel_disp_on_off(panel, true);
    lvgl_port_cfg_t lc = ESP_LVGL_PORT_INIT_CONFIG();
    lc.task_stack = 8192;
    lvgl_port_init(&lc);
    lvgl_port_display_cfg_t dc = {.io_handle = io, .panel_handle = panel, .buffer_size = LCD_HRES * 40, .double_buffer = false, .hres = LCD_HRES, .vres = LCD_VRES,
                                  .color_format = LV_COLOR_FORMAT_RGB565, .flags = {.swap_bytes = true}};
    lv_display_t *d = lvgl_port_add_disp(&dc);
    orig_flush = d->flush_cb;
    lv_display_set_flush_cb(d, flush_wrap);
}

// ---------- 电量（CW2017） ----------
static i2c_master_dev_handle_t cw;
static void battery_init(void)
{
    i2c_master_bus_config_t bc = {.i2c_port = 0, .sda_io_num = PIN_I2C_SDA, .scl_io_num = PIN_I2C_SCL, .clk_source = I2C_CLK_SRC_DEFAULT, .glitch_ignore_cnt = 7, .flags.enable_internal_pullup = true};
    i2c_master_bus_handle_t bus;
    if (i2c_new_master_bus(&bc, &bus) != ESP_OK) return;
    i2c_device_config_t dv = {.dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = 0x63, .scl_speed_hz = 100000};
    i2c_master_bus_add_device(bus, &dv, &cw);
}
static int battery_soc(void)
{
    uint8_t reg = 0x04, v = 0;
    if (!cw || i2c_master_transmit_receive(cw, &reg, 1, &v, 1, 100) != ESP_OK) return -1;
    return v > 100 ? 100 : v;
}

// ---------- Wi-Fi 与取数 ----------
static EventGroupHandle_t wifi_ev;
#define EV_GOT_IP BIT0
#define EV_FAIL BIT1
static volatile bool wifi_up;
static void on_wifi(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_up = false;
        xEventGroupSetBits(wifi_ev, EV_FAIL);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        wifi_up = true;
        xEventGroupSetBits(wifi_ev, EV_GOT_IP);
    }
}
static void wifi_init(void)
{
    wifi_ev = xEventGroupCreate();
    esp_netif_init();
    esp_event_loop_create_default();
    esp_netif_create_default_wifi_sta();
    wifi_init_config_t ic = WIFI_INIT_CONFIG_DEFAULT();
    esp_wifi_init(&ic);
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_wifi, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_wifi, NULL);
    esp_wifi_set_mode(WIFI_MODE_STA);
    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    esp_wifi_start();
}
static bool wifi_connect(void)
{
    if (wifi_up) return true;
    for (int i = 0; i < MAX_WIFI; i++) {
        if (!cfg_ssid[i][0]) continue;
        wifi_config_t wc = {0};
        strlcpy((char *)wc.sta.ssid, cfg_ssid[i], sizeof wc.sta.ssid);
        strlcpy((char *)wc.sta.password, cfg_pass[i], sizeof wc.sta.password);
        esp_wifi_disconnect();
        vTaskDelay(pdMS_TO_TICKS(100));
        xEventGroupClearBits(wifi_ev, EV_GOT_IP | EV_FAIL);
        esp_wifi_set_config(WIFI_IF_STA, &wc);
        esp_wifi_connect();
        EventBits_t b = xEventGroupWaitBits(wifi_ev, EV_GOT_IP | EV_FAIL, pdFALSE, pdFALSE, pdMS_TO_TICKS(12000));
        if (b & EV_GOT_IP) return true;
    }
    return false;
}

static char *http_buf;
static int http_len;
#define HTTP_MAX 6144
static esp_err_t on_http(esp_http_client_event_t *e)
{
    if (e->event_id == HTTP_EVENT_ON_DATA && http_len + e->data_len < HTTP_MAX) {
        memcpy(http_buf + http_len, e->data, e->data_len);
        http_len += e->data_len;
    }
    return ESP_OK;
}
static int jint(cJSON *o, const char *k)
{
    cJSON *v = cJSON_GetObjectItem(o, k);
    return cJSON_IsNumber(v) ? (int)(v->valuedouble + (v->valuedouble >= 0 ? 0.5 : -0.5)) : 0;
}
static void jstr(cJSON *o, const char *k, char *dst, size_t n)
{
    cJSON *v = cJSON_GetObjectItem(o, k);
    if (cJSON_IsString(v)) strlcpy(dst, v->valuestring, n);
}
// 返回 NULL 表示成功，否则是给人看的原因
static const char *fetch(void)
{
    if (!cfg_host[0]) return "未设置麦田 host";
    if (!cfg_token[0]) return "未设置口令";
    char url[128];
    // host 可以只写域名（默认 https），也可以写完整地址，比如 http://192.168.1.10:8787
    snprintf(url, sizeof url, "%s%s/api/widget", strstr(cfg_host, "://") ? "" : "https://", cfg_host);
    http_buf = malloc(HTTP_MAX);
    if (!http_buf) return "内存不足";
    http_len = 0;
    esp_http_client_config_t hc = {.url = url, .event_handler = on_http, .crt_bundle_attach = esp_crt_bundle_attach, .timeout_ms = 15000};
    esp_http_client_handle_t c = esp_http_client_init(&hc);
    esp_http_client_set_header(c, "x-widget-token", cfg_token);
    esp_err_t err = esp_http_client_perform(c);
    int code = esp_http_client_get_status_code(c);
    esp_http_client_cleanup(c);
    const char *why = NULL;
    if (err != ESP_OK)
        why = "连不上麦田";
    else if (code == 401)
        why = "口令不对";
    else if (code != 200)
        why = "麦田返回异常";
    cJSON *j = NULL;
    if (!why) {
        http_buf[http_len] = 0;
        j = cJSON_Parse(http_buf);
        if (!j) why = "数据解析失败";
    }
    free(http_buf);
    if (why) {
        ESP_LOGW(TAG, "fetch err=%s code=%d", esp_err_to_name(err), code);
        return why;
    }
    data_t *n = calloc(1, sizeof(data_t));
    cJSON *f = cJSON_GetObjectItem(j, "fans");
    n->total = jint(f, "total");
    n->today = jint(f, "today");
    n->week = jint(f, "week");
    cJSON *p;
    cJSON_ArrayForEach(p, cJSON_GetObjectItem(j, "platforms"))
    {
        if (n->nplat >= MAX_PLAT) break;
        plat_t *q = &n->plat[n->nplat++];
        jstr(p, "id", q->id, sizeof q->id);
        jstr(p, "name", q->name, sizeof q->name);
        q->total = jint(p, "total");
        q->today = jint(p, "today");
        q->week = jint(p, "week");
    }
    cJSON *l = cJSON_GetObjectItem(j, "latest");
    if (cJSON_IsObject(l)) {
        n->has_latest = true;
        jstr(l, "title", n->title, sizeof n->title);
        n->views = jint(l, "views");
        n->inter = jint(l, "inter");
        n->hours = jint(l, "hours");
    }
    cJSON *s = cJSON_GetObjectItem(j, "site");
    if (cJSON_IsObject(s)) {
        n->has_site = true;
        strcpy(n->site_name, "知识站");
        jstr(s, "name", n->site_name, sizeof n->site_name);
        n->users = jint(s, "users");
        n->reg = jint(s, "reg");
        n->vip = jint(s, "vip");
        n->revenue = jint(s, "revenue");
    }
    // now 是 UTC 的 ISO 时间，换成北京时间的 HH:MM
    char now[32] = "";
    jstr(j, "now", now, sizeof now);
    if (strlen(now) >= 16) snprintf(n->updated, sizeof n->updated, "%02d:%c%c", (atoi(now + 11) + 8) % 24, now[14], now[15]);
    n->magic = DATA_MAGIC;
    cJSON_Delete(j);
    lvgl_port_lock(0);
    D = *n;
    render();
    lvgl_port_unlock();
    free(n);
    return NULL;
}

static volatile bool want_refresh = true;
static volatile int64_t last_input_us;
static void net_task(void *arg)
{
    int64_t last_ok = 0;
    while (1) {
        int64_t now = esp_timer_get_time();
        if (want_refresh || now - last_ok > 600LL * 1000000) {
            want_refresh = false;
            if (!cfg_ssid[0][0]) {
                set_status("未设置 Wi-Fi");
            } else {
                set_status("正在更新…");
                bool ok = wifi_connect();
                lvgl_port_lock(0);
                lv_obj_set_style_bg_color(wifi_dot, lv_color_hex(ok ? 0x30d158 : 0xc7c7cc), 0);
                lvgl_port_unlock();
                const char *why = ok ? fetch() : "Wi-Fi 连不上";
                if (why) set_status(why);
            }
            last_ok = esp_timer_get_time();
        }
        int soc = battery_soc();
        if (soc >= 0) {
            lvgl_port_lock(0);
            lv_obj_set_width(batt_fill, 2 + 20 * soc / 100);
            lv_obj_set_style_bg_color(batt_fill, lv_color_hex(soc <= 15 ? C_CRIT : soc <= 30 ? 0xff9f0a : C_GOOD), 0);
            lvgl_port_unlock();
        }
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

// ---------- 按键 ----------
enum { K_NONE, K_UP, K_DOWN, K_OK, K_OK_LONG };
static bool screen_on = true;
static void wake_screen(void)
{
    last_input_us = esp_timer_get_time();
    if (!screen_on) {
        screen_on = true;
        backlight(85);
    }
}
static void on_key(int k)
{
    lvgl_port_lock(0);
    if (cur_page == PG_REVENUE && rv_input) {
        int n = strlen(cfg_pin), len = strlen(rv_buf);
        rv_buf[len] = k == K_UP ? 'U' : k == K_DOWN ? 'D' : 'O';
        rv_buf[len + 1] = 0;
        if (len + 1 >= n) {
            rv_input = false;
            if (!strcmp(rv_buf, cfg_pin)) {
                rv_unlocked = true;
            } else {
                lv_label_set_text(rv_hint, "密码不对，按确认键重试");
                lv_obj_set_style_text_color(rv_hint, lv_color_hex(C_CRIT), 0);
            }
            rv_buf[0] = 0;
        }
        rv_refresh();
    } else if (k == K_UP) {
        show_page((cur_page + PG_COUNT - 1) % PG_COUNT);
    } else if (k == K_DOWN) {
        show_page((cur_page + 1) % PG_COUNT);
    } else if (k == K_OK && cur_page == PG_REVENUE && !rv_unlocked) {
        rv_input = true;
        rv_buf[0] = 0;
        lv_label_set_text(rv_hint, "请按键输入密码");
        lv_obj_set_style_text_color(rv_hint, lv_color_hex(C_ACCENT), 0);
        rv_refresh();
    } else if (k == K_OK || k == K_OK_LONG) {
        want_refresh = true;
    }
    lvgl_port_unlock();
}
static int key_of(int mv) { return mv < 150 ? K_UP : mv < 450 ? K_DOWN : mv < 900 ? K_OK : K_NONE; }
static void key_task(void *arg)
{
    adc_oneshot_unit_handle_t adc;
    adc_oneshot_unit_init_cfg_t uc = {.unit_id = ADC_UNIT_1};
    adc_oneshot_new_unit(&uc, &adc);
    adc_oneshot_chan_cfg_t cc = {.atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_DEFAULT};
    adc_oneshot_config_channel(adc, BTN_ADC_CHANNEL, &cc);
    adc_cali_handle_t cali = NULL;
    adc_cali_curve_fitting_config_t cf = {.unit_id = ADC_UNIT_1, .chan = BTN_ADC_CHANNEL, .atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_DEFAULT};
    adc_cali_create_scheme_curve_fitting(&cf, &cali);
    int prev = K_NONE, stable = 0, held = K_NONE;
    while (1) {
        int raw = 0, mv = 3000;
        adc_oneshot_read(adc, BTN_ADC_CHANNEL, &raw);
        adc_cali_raw_to_voltage(cali, raw, &mv);
        int k = key_of(mv);
        stable = k == prev ? stable + 1 : 0;
        prev = k;
        if (stable == 2 && k != held) { // 连续三次一致才算
            held = k;
            if (k != K_NONE) {
                bool was_on = screen_on;
                wake_screen();
                if (was_on) on_key(k); // 熄屏时第一下只点亮
            }
        }
        // 自动熄屏与深睡
        int64_t idle = esp_timer_get_time() - last_input_us;
        if (screen_on && idle > 60LL * 1000000) {
            screen_on = false;
            backlight(0);
            lvgl_port_lock(0);
            if (cur_page == PG_REVENUE) rv_relock();
            lvgl_port_unlock();
        }
        if (cfg_sleep && idle > 300LL * 1000000) {
            ESP_LOGI(TAG, "deep sleep");
            esp_wifi_stop();
            esp_deep_sleep_enable_gpio_wakeup(BIT(0), ESP_GPIO_WAKEUP_GPIO_LOW);
            esp_deep_sleep_start();
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

// ---------- 串口指令（配置与调试） ----------
static void handle_line(char *s)
{
    char *a = strchr(s, ' ');
    if (a) *a++ = 0;
    if (!strcmp(s, "wifi") && a) { // wifi <序号0-2> <ssid> <密码>
        int i = atoi(a);
        char *ssid = strchr(a, ' ');
        if (!ssid || i < 0 || i >= MAX_WIFI) {
            printf("#ERR usage: wifi <0-2> <ssid> <pass>\n");
            return;
        }
        *ssid++ = 0;
        char *pass = strchr(ssid, ' ');
        if (pass) *pass++ = 0;
        char k[8];
        snprintf(k, sizeof k, "ssid%d", i);
        cfg_set(k, ssid);
        snprintf(k, sizeof k, "pass%d", i);
        cfg_set(k, pass ? pass : "");
        strlcpy(cfg_ssid[i], ssid, sizeof cfg_ssid[i]);
        strlcpy(cfg_pass[i], pass ? pass : "", sizeof cfg_pass[i]);
        printf("#OK wifi%d\n", i);
        want_refresh = true;
    } else if (!strcmp(s, "token") && a) {
        cfg_set("token", a);
        strlcpy(cfg_token, a, sizeof cfg_token);
        printf("#OK token\n");
        want_refresh = true;
    } else if (!strcmp(s, "host") && a) {
        cfg_set("host", a);
        printf("#OK host (reboot)\n");
    } else if (!strcmp(s, "pin") && a) {
        size_t n = strlen(a);
        if (n < 3 || n > 8 || strspn(a, "UDO") != n) {
            printf("#ERR pin: 3-8 chars of U/D/O\n");
            return;
        }
        cfg_set("pin", a);
        printf("#OK pin (reboot)\n");
    } else if (!strcmp(s, "sleep") && a) {
        cfg_sleep = atoi(a);
        cfg_set_i("sleep", cfg_sleep);
        printf("#OK sleep=%d\n", cfg_sleep);
    } else if (!strcmp(s, "key") && a) {
        wake_screen();
        on_key(a[0] == 'u' ? K_UP : a[0] == 'd' ? K_DOWN : K_OK);
        printf("#OK key\n");
    } else if (!strcmp(s, "page") && a) {
        wake_screen();
        lvgl_port_lock(0);
        show_page(atoi(a) % PG_COUNT);
        lvgl_port_unlock();
        printf("#OK page\n");
    } else if (!strcmp(s, "shot")) {
        lvgl_port_lock(0);
        shot_on = true;
        lv_obj_invalidate(lv_screen_active());
        lvgl_port_unlock();
    } else if (!strcmp(s, "refresh")) {
        want_refresh = true;
        printf("#OK refresh\n");
    } else if (!strcmp(s, "info")) {
        printf("#INFO wifi0=%s host=%s token=%s pinlen=%d sleep=%d heap=%u min=%u up=%d\n", cfg_ssid[0], cfg_host, cfg_token[0] ? "set" : "unset", (int)strlen(cfg_pin), cfg_sleep,
               (unsigned)esp_get_free_heap_size(), (unsigned)esp_get_minimum_free_heap_size(), wifi_up);
    } else if (!strcmp(s, "reboot")) {
        esp_restart();
    }
}
static void console_task(void *arg)
{
    usb_serial_jtag_driver_config_t uc = {.rx_buffer_size = 512, .tx_buffer_size = 4096};
    usb_serial_jtag_driver_install(&uc);
    static char line[256];
    int n = 0;
    while (1) {
        uint8_t c;
        if (usb_serial_jtag_read_bytes(&c, 1, pdMS_TO_TICKS(200)) != 1) continue;
        if (c == '\n' || c == '\r') {
            line[n] = 0;
            if (n) handle_line(line);
            n = 0;
        } else if (n < (int)sizeof(line) - 1)
            line[n++] = c;
    }
}

void app_main(void)
{
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }
    cfg_load();
    display_init();
    lvgl_port_lock(0);
    build_ui();
    if (D.magic == DATA_MAGIC)
        render();
    else
        build_splash("正在连接…");
    lvgl_port_unlock();
    backlight(85);
    last_input_us = esp_timer_get_time();
    battery_init();
    wifi_init();
    xTaskCreate(console_task, "console", 4096, NULL, 4, NULL);
    xTaskCreate(key_task, "keys", 4096, NULL, 6, NULL);
    xTaskCreate(net_task, "net", 8192, NULL, 5, NULL);
}
