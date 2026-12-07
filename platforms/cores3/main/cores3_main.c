/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* Kreisel on the M5Stack CoreS3 (ESP32-S3, ESP-IDF): the device layer, and only that. The core, the UI and the audio are
 * compiled as they are for every platform (platforms/platforms.toml, [platform.cores3]); this file gives them the CoreS3
 * (cores3_hw.c: power, LCD, speaker, touch):
 *
 *   screen   320 x 240 ILI9342 (profile "cores3"): the canvas (0xAARRGGBB, in PSRAM) goes out as RGB565 in 16-row bands,
 *            only the bands that changed since they were last sent
 *   touch    the UI's (ui_touch: a tap, a value slid under it); the header's level meter slid along: MASTER (the volume)
 *   keys     the power key, a short press: PLAY / STOP (the CoreS3 has no other key)
 *   audio    k_audio_render at 44642 Hz (the AW88298's PLL locks only on a whole divider: Felucca-Stack's finding), 256 frames
 *            a block, to the speaker in mono; the audio on core 1, the UI on core 0
 *   demo     COLDWIRE (examples/coldwire.krs) is built in: written to song slot 6 while that is empty, and loaded at power-on when
 *            no song was saved
 *   saving   SAVE's song slots, presets and settings as files on the "storage" flash partition (SPIFFS, kreisel_store_file.c)
 *            (a flash write stops both cores' cache for its erase: the sound gaps. SAVE waits for the transport to stop)
 *   log      the USB serial port (115200 is ignored: USB-Serial-JTAG): the load every 2 s, and a bench at power-on
 *
 * The structure (the two tasks, the lock, the speaker's rate) follows Felucca-Stack/main/felucca_m5.c, the author's own code
 * (relicensed MPL-2.0 for Kreisel); the band transfer follows platforms/fm1hw/fm1_main.c. */
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_spiffs.h"
#include "kreisel.h"
#include "kreisel_version.h"
#include "kreisel_audio.h"
#include "kreisel_clock.h"
#include "kreisel_plugin.h"
#include "kreisel_save.h"
#include "kreisel_song.h"
#include "kreisel_store_file.h"
#include "draw.h"
#include "gfx.h"
#include "cores3_hw.h"
#include "coldwire_krs.h"   /* COLDWIRE (examples/coldwire.krs): song slot 6 when empty, and the song at power-on when none was saved */

#define RATE 44642u                     /* 160 MHz / 256 / 14: the speaker's I2S */
#define BLOCK 256u                      /* frames a render: 5.73 ms */
#define BLOCK_US (BLOCK * 1000000u / RATE)
#define BAND 16u                        /* rows a transfer */
#define STORE_DIR "/spiffs"

static const char *TAG = "kreisel";
static KApp app;
static KAudio audio;
static KCursorVisual cursor;
static const KProfile *prof;

/* ------------------------------------------------------------------ the audio (core 1) --- */
static volatile uint32_t audio_on, peak_l, peak_r;
static uint32_t dsp_us, dsp_max_us, blocks, overs;
static int cap_now = K_AUDIO_VOICES;
static float fbuf[2u * BLOCK];
static int16_t obuf[2u * BLOCK];

static int16_t s16(float v)
{
    v *= 32767.f;
    return (int16_t)(v > 32767.f ? 32767 : v < -32768.f ? -32768 : (int)v);
}

/* The load guard, as the FM-1's: a block over 90 % of its time takes one voice a track away (at most every 8 blocks, so the
 * released voices have time to end); 2 s with no block over gives one back. */
static void guard(uint32_t us)
{
    static uint32_t since_over, since_step;
    since_step++;
    if (us > BLOCK_US * 9u / 10u) {
        overs++;
        since_over = 0;
        if (cap_now > 1 && since_step >= 8u) {
            k_audio_voice_cap(--cap_now);
            since_step = 0;
        }
    } else if (++since_over >= 2u * RATE / BLOCK && cap_now < K_AUDIO_VOICES) {
        k_audio_voice_cap(++cap_now);
        since_over = 0;
    }
}

static void audio_task(void)
{
    for (;;) {
        uint32_t k, t, us, pl = peak_l, pr = peak_r;
        hw_lock();
        t = hw_us();
        if (audio_on)
            k_audio_render(&audio, fbuf, BLOCK);
        else
            memset(fbuf, 0, sizeof fbuf);
        us = hw_us() - t;
        hw_unlock();
        dsp_us += us;
        if (us > dsp_max_us)
            dsp_max_us = us;
        blocks++;
        if (audio_on)
            guard(us);
        for (k = 0; k < BLOCK; k++) {          /* the speaker is one: L + R, halved, to both slots */
            const int16_t l = s16(fbuf[2u * k]), r = s16(fbuf[2u * k + 1u]);
            const uint32_t al = (uint32_t)(l < 0 ? -l : l), ar = (uint32_t)(r < 0 ? -r : r);
            if (al > pl) pl = al;
            if (ar > pr) pr = ar;
            obuf[2u * k] = obuf[2u * k + 1u] = (int16_t)(((int32_t)l + r) >> 1);
        }
        peak_l = pl;
        peak_r = pr;
        hw_audio_write(obuf, BLOCK);           /* blocks while the DMA is full: this paces the renders to RATE */
    }
}

/* At power-on, before the UI: every track's voices held at once on its default sound, timed a second. What the CoreS3 has
 * room for, on the log (the owner's first flash measures it). */
static void bench(void)
{
    uint32_t i, t, us, sum = 0, max = 0;
    int tr, v;
    k_audio_init(&audio, RATE);
    k_audio_sync(&audio, &app);
    for (tr = 0; tr < K_TRACKS; tr++)
        for (v = 0; v < K_AUDIO_VOICES; v++)
            k_audio_note(&audio, tr, 48 + v * 5, 100, 1);
    for (i = 0; i < RATE / BLOCK; i++) {
        t = hw_us();
        k_audio_render(&audio, fbuf, BLOCK);
        us = hw_us() - t;
        sum += us;
        if (us > max) max = us;
    }
    ESP_LOGI(TAG, "bench: %d tracks, %d voices held (cap %d): a block %lu us avg, %lu max, of %lu (%lu %%)", K_TRACKS,
             k_audio_voices_on(), K_SYS_VOICES, (unsigned long)(sum / i), (unsigned long)max, (unsigned long)BLOCK_US,
             (unsigned long)(sum / i * 100u / BLOCK_US));
}

/* ------------------------------------------------------------------- the screen --- */
static DMA_ATTR uint16_t band_px[2][HW_LCD_W * BAND];
static uint32_t band_sum[HW_LCD_H / BAND];
static uint8_t band_ok;

static void present(const GCanvas *cv)
{
    uint32_t b, i, buf = 0;
    for (b = 0; b < HW_LCD_H / BAND; b++) {
        const uint32_t *src = cv->px + b * BAND * HW_LCD_W;
        uint32_t s = 0x9E3779B9u, t = 0;
        uint16_t *o;
        for (i = 0; i < HW_LCD_W * BAND; i++) {          /* two sums (by add, and by place): alike changes do not cancel */
            s += src[i];
            t = (t ^ src[i]) * 16777619u + i;
        }
        s ^= t;
        if (band_ok && band_sum[b] == s)
            continue;
        band_sum[b] = s;
        o = band_px[buf];
        for (i = 0; i < HW_LCD_W * BAND; i++) {          /* 0xAARRGGBB -> RGB565, high byte first */
            const uint32_t p = src[i];
            const uint16_t c = (uint16_t)((p >> 8 & 0xF800u) | (p >> 5 & 0x07E0u) | (p >> 3 & 0x001Fu));
            o[i] = (uint16_t)(c >> 8 | c << 8);
        }
        hw_lcd_window(0, b * BAND, HW_LCD_W - 1u, b * BAND + BAND - 1u);
        hw_lcd_pixels(o, HW_LCD_W * BAND * 2u);
        buf ^= 1u;
    }
    band_ok = 1;
}

/* ------------------------------------------------------------------ the store --- */
/* SPIFFS has no clock that outlives a power cycle, and kreisel_store_file.c finds the song written last by its time: the
 * clock starts after the newest file's, so what is written next is newer still. */
static int store_mount(void)
{
    esp_vfs_spiffs_conf_t c = {.base_path = STORE_DIR, .partition_label = "storage", .max_files = 4,
                               .format_if_mount_failed = true};
    struct timeval tv = {0, 0};
    char p[64];
    struct stat st;
    size_t total = 0, used = 0;
    int i;
    const esp_err_t e = esp_vfs_spiffs_register(&c);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "storage: not mounted (%s): SAVE has nowhere to write", esp_err_to_name(e));
        return -1;
    }
    for (i = 0; i < K_SONG_SLOTS + K_USER_PRESETS + 1; i++) {
        if (i < K_SONG_SLOTS) snprintf(p, sizeof p, STORE_DIR "/songs/song%d.krs", i + 1);
        else if (i < K_SONG_SLOTS + K_USER_PRESETS) snprintf(p, sizeof p, STORE_DIR "/presets/preset%02d.krp", i - K_SONG_SLOTS + 1);
        else snprintf(p, sizeof p, STORE_DIR "/settings.krt");
        if (stat(p, &st) == 0 && st.st_mtime >= tv.tv_sec) tv.tv_sec = st.st_mtime + 1;
    }
    settimeofday(&tv, 0);
    esp_spiffs_info("storage", &total, &used);
    ESP_LOGI(TAG, "storage: %u of %u bytes used", (unsigned)used, (unsigned)total);
    return 0;
}

/* -------------------------------------------------------------------- the UI (core 0) --- */
static uint32_t now_ms(void) { return 1000u + hw_ms(); }
static void act(KActionType t, int a, int b, uint32_t now) { k_dispatch(&app, (KAction){t, a, b, now}); }

/* The first finger is the UI's (ui_touch: a tap, a value slid under it; the header's meter slid along: MASTER). A second finger
 * is not used: the panel reports it for ~60 ms only (measured 2026-11-08). */
static struct { uint8_t one; int x, y; } tch;
static int touch(uint32_t now)
{
    HwTouch t;
    if (hw_touch(&t) != 0)
        return 0;
    if (t.n) {
        const int x = (int)(t.x[0] < HW_LCD_W ? t.x[0] : HW_LCD_W - 1u), y = (int)(t.y[0] < HW_LCD_H ? t.y[0] : HW_LCD_H - 1u);
        if (!tch.one) ui_touch(&app, 0, x, y, now);
        else if (x == tch.x && y == tch.y) return 0;
        else ui_touch(&app, 1, x, y, now);
        tch.one = 1; tch.x = x; tch.y = y;
        return 1;
    }
    if (tch.one) {
        ui_touch(&app, 2, tch.x, tch.y, now);
        tch.one = 0;
        return 1;
    }
    return 0;
}

static void ui_task(void)
{
    static const KDeviceCaps caps = {RATE, K_FX_POOL_BYTES, 1000u, K_AUDIO_VOICES, K_NEED_FLOAT};   /* (an FPU: single precision) */
    static uint32_t arp_seen[K_TRACKS];
    uint32_t last_touch = 0, last_key = 0, last_draw = 0, last_stat = 0, frames = 0, draw_us = 0, draw_max = 0, sync_max = 0;
    int busy = 0, dirty = 1;
    prof = k_profile_find("cores3");
    if (!prof || !ui_draw_init(prof, K_THEME_DARK)) {
        ESP_LOGE(TAG, "no room for the canvas");
        for (;;) hw_delay_ms(1000);
    }
    k_init(&app);
    k_set_shown(&app, prof->shown);
    k_set_layout(&app, k_profile_layout(prof));
    k_plugin_set_caps(&caps);
    k_set_battery(&app, -1, 0);
    if (store_mount() == 0) {
        const KStore *st = k_store_file(STORE_DIR);
        uint8_t probe[8];
        if (st && st->read(st->ctx, K_STORE_SONG, K_SONG_SLOTS - 1, probe, sizeof probe) == 0)   /* slot 6 empty: COLDWIRE in it */
            ESP_LOGI(TAG, "COLDWIRE into song slot %d: %s", K_SONG_SLOTS,
                     st->write(st->ctx, K_STORE_SONG, K_SONG_SLOTS - 1, COLDWIRE_KRS, sizeof COLDWIRE_KRS) == 0 ? "written" : "not written");
        k_store_set(st);
    }
    k_settings_load(&app);
#if KREISEL_CORES3_BENCH
    bench();
#endif
    k_audio_init(&audio, RATE);
    if (app.set_v[K_SET_RESTORE] || k_save_boot(&app) != 0) {   /* RESTORE LAST: the song saved last; else COLDWIRE */
        const int e = k_song_load(&app, COLDWIRE_KRS, sizeof COLDWIRE_KRS);
        ESP_LOGI(TAG, "no saved song: COLDWIRE %s (%d)", e ? "not loaded" : "loaded", e);
    } else
        ESP_LOGI(TAG, "the last saved song loaded");
    hw_lock();
    k_audio_sync(&audio, &app);
    audio_on = 1;
    hw_unlock();
    ESP_LOGI(TAG, "%s, profile %s, %d tracks, %d voices a track, %d in all, %u Hz; free: %u internal, %u PSRAM", KREISEL_VERSION,
             prof->name, K_TRACKS, K_AUDIO_VOICES, K_SYS_VOICES, (unsigned)RATE,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    for (;;) {
        const uint32_t now = now_ms();
        KNoteEv ne;
        uint32_t t0;
        int t;
        if (now - last_touch >= 10u) {
            last_touch = now;
            dirty |= touch(now);
        }
        if (now - last_key >= 50u) {
            last_key = now;
            const int k = hw_power_key();
            if (k) ESP_LOGI(TAG, "power key: %s", k == 1 ? "short (play / stop)" : "long");
            if (k == 1) { act(K_ACT_PLAY, 0, 0, now); dirty = 1; }
        }
        k_tick(&app, now);
        t0 = hw_us();
        hw_lock();                             /* the audio renders between, never during */
        k_audio_sync(&audio, &app);
        k_audio_clock_tick(&audio, k_clock_take(&app));
        while (k_take_note(&app, &ne))
            k_audio_note(&audio, ne.track, ne.note, ne.vel, ne.vel > 0);
        for (t = 0; t < K_TRACKS; t++) {
            uint32_t cnt;
            const int an = k_audio_arp_last(&audio, t, &cnt);
            if (an >= 0 && cnt != arp_seen[t]) k_arp_note(&app, t, an, now);
            arp_seen[t] = cnt;
        }
        if (app.playing && audio.current_step >= 0) {   /* the sample clock is the playhead */
            app.step = audio.current_step;
            app.beat = (audio.current_step / 4) & 3;
        }
        hw_unlock();
        t0 = hw_us() - t0;
        if (t0 > sync_max) sync_max = t0;
        if (((dirty || busy == 1 || app.playing) && now - last_draw >= 33u) || now - last_draw >= (busy == 2 ? 100u : 250u)) {
            const uint32_t pl = peak_l, pr = peak_r;
            peak_l = peak_r = 0;
            k_set_out_peak(&app, (int)pl, (int)pr, now);
            last_draw = now;
            dirty = 0;
            t0 = hw_us();
            busy = ui_draw(&app, &cursor, now);
            present(ui_draw_canvas());
            t0 = hw_us() - t0;
            draw_us += t0;
            if (t0 > draw_max) draw_max = t0;
            frames++;
        }
        if (now - last_stat >= 2000u) {        /* the load, on the log */
            ESP_LOGI(TAG, "dsp %lu %% (max %lu us of %lu), voices %d cap %d, overs %lu; frames %lu, draw %lu ms avg / %lu max; sync max %lu us; %s",
                     (unsigned long)(dsp_us / 20000u), (unsigned long)dsp_max_us, (unsigned long)BLOCK_US, k_audio_voices_on(), cap_now,
                     (unsigned long)overs, (unsigned long)frames, (unsigned long)(frames ? draw_us / frames / 1000u : 0u),
                     (unsigned long)(draw_max / 1000u), (unsigned long)sync_max, app.playing ? "playing" : "stopped");
            dsp_us = dsp_max_us = overs = 0;
            frames = draw_us = draw_max = sync_max = 0;
            last_stat = now;
        }
        hw_delay_ms(1);                        /* (the idle task's turn: the watchdog) */
    }
}

void app_main(void)
{
    hw_init();
    hw_audio_init(RATE);
    hw_start(ui_task, audio_task);
}
