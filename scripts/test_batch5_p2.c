// Host unit tests for Batch 5 P2 features:
//   1. Non-blocking Audio Cues & Morse encoder/queue/shutdown safety
//   2. 3-slot Custom Theme Editor palette derivation & NVS blob codec
//   3. Compact 6 built-in mini-games VM (< 2 KB RAM, state machines & reset)
//   4. Touch virtual 3x4 numeric keypad hit testing
#include "ui_audiocues.h"
#include "ui_games.h"
#include "ui_gfx.h"
#include "ui_layout.h"
#include "ui_presenter.h"
#include "ui_storage.h"
#include "ui_touch.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

_Static_assert(sizeof(ui_games_vm_t) < 2048U, "ui_games_vm_t must stay under 2 KB RAM");

static int s_passed;
static int s_failed;

#define CHECK(cond) do { \
    if (cond) { \
        s_passed++; \
    } else { \
        s_failed++; \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
    } \
} while (0)

typedef struct {
    int on_calls;
    int off_calls;
    bool last_on;
    int16_t last_amp;
    uint16_t last_freq;
    bool last_muted;
    int mute_calls;
    bool slept;
} mock_tone_t;

static bool mock_set_mute(void *ctx, bool muted)
{
    mock_tone_t *m = (mock_tone_t *)ctx;
    m->last_muted = muted;
    m->mute_calls++;
    return true;
}

static void mock_display_sleep(void *ctx)
{
    mock_tone_t *m = (mock_tone_t *)ctx;
    m->slept = true;
}

static void mock_tone_cb(void *ctx, bool on, int16_t amp, uint16_t freq_hz)
{
    mock_tone_t *m = (mock_tone_t *)ctx;
    m->last_on = on;
    m->last_amp = amp;
    m->last_freq = freq_hz;
    if (on) {
        m->on_calls++;
    } else {
        m->off_calls++;
    }
}

static void test_audiocues(void)
{
    ui_audiocues_t ac;
    mock_tone_t mt;
    memset(&mt, 0, sizeof(mt));

    ui_audiocues_init(&ac, UI_AUDIOCUES_OFF);
    ui_audiocues_open(&ac);
    ui_audiocues_tick(&ac, 100U, mock_tone_cb, &mt);
    CHECK(mt.on_calls == 0);
    CHECK(!ui_audiocues_is_busy(&ac));

    // Mode transition to Cues emits audible confirmation tick
    ui_audiocues_set_mode(&ac, UI_AUDIOCUES_BEEP, mock_tone_cb, &mt);
    ui_audiocues_tick(&ac, 100U, mock_tone_cb, &mt);
    CHECK(mt.last_on && mt.last_freq == 1200U);
    ui_audiocues_tick(&ac, 130U, mock_tone_cb, &mt);
    CHECK(!mt.last_on && !ui_audiocues_is_busy(&ac));

    // Two-tone open cue sequences cleanly and ends silenced
    memset(&mt, 0, sizeof(mt));
    ui_audiocues_open(&ac);
    ui_audiocues_tick(&ac, 200U, mock_tone_cb, &mt);
    CHECK(mt.last_on && mt.last_freq == 800U);
    ui_audiocues_tick(&ac, 240U, mock_tone_cb, &mt); // gap starts
    CHECK(!mt.last_on);
    ui_audiocues_tick(&ac, 260U, mock_tone_cb, &mt); // silence step ends
    ui_audiocues_tick(&ac, 265U, mock_tone_cb, &mt); // second tone starts
    CHECK(mt.last_on && mt.last_freq == 1200U);
    ui_audiocues_tick(&ac, 320U, mock_tone_cb, &mt); // finished
    CHECK(!mt.last_on && !ui_audiocues_is_busy(&ac));

    // Morse lookup sanity
    CHECK(strcmp(ui_audiocues_morse_pattern('A'), ".-") == 0);
    CHECK(strcmp(ui_audiocues_morse_pattern('S'), "...") == 0);
    CHECK(strcmp(ui_audiocues_morse_pattern('O'), "---") == 0);
    CHECK(strcmp(ui_audiocues_morse_pattern('9'), "----.") == 0);
    CHECK(strcmp(ui_audiocues_morse_pattern('.'), ".-.-.-") == 0);
    CHECK(strcmp(ui_audiocues_morse_pattern(' '), "") == 0);

    // Morse playback across 32-bit tick wrap boundary
    memset(&mt, 0, sizeof(mt));
    ui_audiocues_set_mode(&ac, UI_AUDIOCUES_MORSE, mock_tone_cb, &mt);
    ui_audiocues_stop_all(&ac, mock_tone_cb, &mt);
    ui_audiocues_speak_freq_morse(&ac, 0U, 98500U);
    uint32_t t = 0xFFFFFF00U;
    for (int i = 0; i < 400; i++) {
        ui_audiocues_tick(&ac, t, mock_tone_cb, &mt);
        t += 15U;
    }
    CHECK(mt.on_calls > 5);
    CHECK(!mt.last_on && !ui_audiocues_is_busy(&ac));

    // Switching off clears pending Morse immediately and shuts tone off
    ui_audiocues_speak_morse(&ac, "TEST 123");
    ui_audiocues_tick(&ac, 1000U, mock_tone_cb, &mt);
    CHECK(mt.last_on);
    ui_audiocues_set_mode(&ac, UI_AUDIOCUES_OFF, mock_tone_cb, &mt);
    CHECK(!mt.last_on);
    ui_audiocues_tick(&ac, 1001U, mock_tone_cb, &mt);
    ui_audiocues_tick(&ac, 1050U, mock_tone_cb, &mt);
    CHECK(!mt.last_on && !ui_audiocues_is_busy(&ac));
}

static void test_custom_themes(void)
{
    CHECK(UI_THEME_COUNT == 9U);
    ui_custom_themes_t bank;
    ui_storage_default_custom_themes(&bank);
    CHECK(bank.version == UI_STORAGE_CTHEME_VERSION);

    // Roundtrip RGB8 -> RGB565 -> RGB8
    uint16_t raw = ui_gfx_rgb565_from_rgb8(248U, 128U, 64U);
    uint8_t r = 0, g = 0, b = 0;
    ui_gfx_rgb565_to_rgb8(raw, &r, &g, &b);
    CHECK(r >= 240U && g >= 120U && g <= 136U && b >= 60U && b <= 72U);

    // Edit slot 2 and verify live palette derivation & storage blob decode
    bank.slots[1].bg = ui_gfx_rgb565_from_rgb8(240U, 240U, 245U); // light theme
    bank.slots[1].accent = ui_gfx_rgb565_from_rgb8(220U, 38U, 38U);
    ui_custom_themes_t decoded;
    CHECK(ui_storage_decode_custom_themes_blob(&bank, sizeof(bank), &decoded));
    CHECK(decoded.slots[1].bg == bank.slots[1].bg);

    ui_custom_themes_t bad = bank;
    bad.version = 99U;
    CHECK(!ui_storage_decode_custom_themes_blob(&bad, sizeof(bad), &decoded));

    ui_gfx_set_custom_slot(1U, &decoded.slots[1]);
    ui_gfx_set_theme(UI_THEME_CUSTOM_2);
    CHECK(strcmp(ui_gfx_theme_name(UI_THEME_CUSTOM_2), "Custom 2") == 0);
    CHECK(ui_gfx_palette()->bg == ui_gfx_swap565(decoded.slots[1].bg));
    CHECK(ui_gfx_palette()->accent == ui_gfx_swap565(decoded.slots[1].accent));
    ui_gfx_set_theme(UI_THEME_DARK_INSTRUMENT);

    // Ensure cfg v2 keeps exact 12-byte size with audio_cues_mode reuse
    CHECK(sizeof(ui_display_cfg_t) == 12U);
    ui_display_cfg_t cfg;
    ui_storage_default_cfg(&cfg);
    cfg.audio_cues_mode = 99U;
    cfg.theme_idx = 20U;
    ui_storage_sanitize_cfg(&cfg);
    CHECK(cfg.audio_cues_mode == 0U);
    CHECK(cfg.theme_idx == 0U);
}

static void test_games(void)
{
    ui_games_vm_t gm;
    ui_games_init(&gm);
    CHECK(sizeof(gm) < 2048U);

    // 1. Snake: eating food increases score & length; hitting wall ends game
    ui_games_start(&gm, UI_GAME_SNAKE, 100U);
    gm.st.snake.food_x = (int8_t)(gm.st.snake.body_x[0] + 1);
    gm.st.snake.food_y = gm.st.snake.body_y[0];
    uint8_t prev_len = gm.st.snake.len;
    ui_games_tick(&gm, 400U);
    CHECK(gm.st.snake.len == (uint8_t)(prev_len + 1U));
    CHECK(gm.score == 10U);
    // Reverse direction must be ignored
    ui_games_input(&gm, UI_GAME_BTN_LEFT, 410U);
    CHECK(gm.st.snake.next_dx == 1);
    // Drive into right wall
    uint32_t t = 700U;
    for (int i = 0; i < 20 && !gm.game_over; i++) {
        ui_games_tick(&gm, t);
        t += 300U;
    }
    CHECK(gm.game_over);
    CHECK(gm.best_score[UI_GAME_SNAKE] >= 10U);

    // 2. TEFris: spawn, move, rotate, pause & exit
    ui_games_start(&gm, UI_GAME_TEFRIS, 100U);
    int8_t start_x = gm.st.tefris.cur_x;
    ui_games_input(&gm, UI_GAME_BTN_RIGHT, 110U);
    CHECK(gm.st.tefris.cur_x == start_x + 1);
    ui_games_input(&gm, UI_GAME_BTN_FIRE, 120U);
    ui_games_input(&gm, UI_GAME_BTN_PAUSE, 130U);
    CHECK(gm.paused);
    ui_games_input(&gm, UI_GAME_BTN_PAUSE, 140U);
    CHECK(!gm.paused);
    CHECK(!ui_games_input(&gm, UI_GAME_BTN_EXIT, 150U));

    // 3. TEF-Man: initializes dots & 2 ghosts
    ui_games_start(&gm, UI_GAME_TEFMAN, 200U);
    CHECK(gm.st.tefman.dots_left > 50U);
    CHECK(gm.lives == 3U);
    ui_games_tick(&gm, 600U);

    // 4. Space Invaders: bullet fires & ticks cleanly
    ui_games_start(&gm, UI_GAME_INVADERS, 300U);
    CHECK(gm.st.invaders.enemies_left == UI_INV_ROWS * UI_INV_COLS);
    ui_games_input(&gm, UI_GAME_BTN_FIRE, 310U);
    CHECK(gm.st.invaders.bullet_active);
    ui_games_tick(&gm, 500U);

    // 5. TEF Brothers: jump applies negative vy then lands back on ground
    ui_games_start(&gm, UI_GAME_BROTHERS, 400U);
    ui_games_input(&gm, UI_GAME_BTN_FIRE, 410U);
    CHECK(gm.st.brothers.vy < 0 && !gm.st.brothers.on_ground);
    for (int i = 0; i < 20; i++) {
        ui_games_tick(&gm, (uint32_t)(500 + i * 100));
    }
    CHECK(gm.st.brothers.on_ground);

    // 6. RDS Quiz: answer all 12 correctly -> 1200 pts & finished
    ui_games_start(&gm, UI_GAME_RDS_QUIZ, 500U);
    for (uint8_t q = 0U; q < UI_QUIZ_TOTAL_Q; q++) {
        const ui_quiz_question_t *qq = ui_quiz_get_question(q);
        gm.st.quiz.cursor = qq->answer_idx;
        ui_games_input(&gm, UI_GAME_BTN_FIRE, 600U + q * 10U);
        CHECK(gm.st.quiz.last_correct);
        ui_games_input(&gm, UI_GAME_BTN_FIRE, 605U + q * 10U);
    }
    CHECK(gm.st.quiz.finished && gm.game_over);
    CHECK(gm.score == UI_QUIZ_TOTAL_Q * 100U);
    CHECK(gm.st.quiz.correct_count == UI_QUIZ_TOTAL_Q);

    // Band-buffer render smoke test across all 6 games + menu
    uint16_t strip[UI_GFX_SCREEN_W * UI_GFX_BAND_H];
    ui_gfx_t g;
    for (uint8_t gid = 0U; gid < UI_GAME_COUNT; gid++) {
        ui_games_start(&gm, gid, 900U + gid);
        for (int16_t y = 0; y < UI_GFX_SCREEN_H; y = (int16_t)(y + UI_GFX_BAND_H)) {
            ui_gfx_begin_band(&g, strip, UI_GFX_SCREEN_W, y, UI_GFX_BAND_H);
            ui_games_render_band(&gm, &g);
        }
    }
    for (int16_t y = 0; y < UI_GFX_SCREEN_H; y = (int16_t)(y + UI_GFX_BAND_H)) {
        ui_gfx_begin_band(&g, strip, UI_GFX_SCREEN_W, y, UI_GFX_BAND_H);
        ui_games_render_menu_band(&gm, 2U, &g);
    }
}

static void test_touch_numpad(void)
{
    CHECK(ui_touch_map_numpad(30U, 60U) == UI_TOUCH_KEY_1);
    CHECK(ui_touch_map_numpad(130U, 60U) == UI_TOUCH_KEY_2);
    CHECK(ui_touch_map_numpad(230U, 60U) == UI_TOUCH_KEY_3);
    CHECK(ui_touch_map_numpad(30U, 200U) == UI_TOUCH_KEY_BACK);
    CHECK(ui_touch_map_numpad(130U, 200U) == UI_TOUCH_KEY_0);
    CHECK(ui_touch_map_numpad(230U, 200U) == UI_TOUCH_KEY_OK);
    // Outside / in gap
    CHECK(ui_touch_map_numpad(5U, 5U) == UI_TOUCH_KEY_NONE);
    CHECK(ui_touch_map_numpad(113U, 60U) == UI_TOUCH_KEY_NONE);
}

static void test_l2_regressions(void)
{
    ui_vm_t *vm = (ui_vm_t *)calloc(1, sizeof(ui_vm_t));
    CHECK(vm != NULL);
    if (vm == NULL) {
        return;
    }
    ui_display_cfg_t cfg;
    ui_preset_bank_t presets;
    ui_storage_default_cfg(&cfg);
    ui_storage_default_presets(&presets);
    cfg.sleep_timeout_idx = 1U; // 30s
    cfg.audio_cues_mode = UI_AUDIOCUES_MORSE;

    mock_tone_t mt;
    memset(&mt, 0, sizeof(mt));
    ui_radio_backend_t be;
    memset(&be, 0, sizeof(be));
    be.ctx = &mt;
    be.set_tone = mock_tone_cb;
    be.set_mute = mock_set_mute;
    be.display_sleep = mock_display_sleep;

    ui_presenter_init(vm, &cfg, &presets, 1000U);

    // P1-1: Auto-sleep stops active Morse/wavegen tone immediately.
    ui_audiocues_speak_morse(&vm->cues, "CQ DX");
    ui_presenter_tick(vm, &be, 1010U);
    CHECK(mt.last_on && ui_audiocues_is_busy(&vm->cues));
    ui_presenter_tick(vm, &be, 32000U); // triggers 30s auto-sleep
    CHECK(vm->sleeping && mt.slept);
    CHECK(!mt.last_on && !ui_audiocues_is_busy(&vm->cues));

    // Wake back up and start a game while radio is unmuted.
    ui_presenter_handle_action(vm, &be, UI_ACT_WAKE, 0, 33000U);
    vm->radio.muted = false;
    vm->view = UI_VIEW_GAMES_MENU;
    vm->games_cursor = UI_GAME_SNAKE;
    ui_presenter_handle_action(vm, &be, UI_ACT_CONFIRM, 0, 33100U);
    CHECK(vm->view == UI_VIEW_GAME_PLAY && vm->games.running);
    CHECK(vm->radio.muted && !vm->game_saved_muted);

    // P1-2: Global UI_ACT_MPX_TOGGLE exits game cleanly and restores saved mute.
    ui_presenter_handle_action(vm, &be, UI_ACT_MPX_TOGGLE, 0, 33200U);
    CHECK(vm->view == UI_VIEW_MPX);
    CHECK(!vm->games.running);
    CHECK(!vm->radio.muted && !mt.last_muted);

    // Defensive theme_ed.slot clamp under ASan/UBSan.
    vm->view = UI_VIEW_THEME_EDITOR;
    vm->theme_ed.slot = 99U;
    ui_presenter_handle_action(vm, &be, UI_ACT_NAV_DELTA, 1, 33300U);
    CHECK(vm->theme_ed.slot == 0U);
    vm->theme_ed.slot = 250U;
    uint16_t strip[UI_GFX_SCREEN_W * UI_GFX_BAND_H];
    ui_gfx_t g;
    for (int16_t y = 0; y < UI_GFX_SCREEN_H; y = (int16_t)(y + UI_GFX_BAND_H)) {
        ui_gfx_begin_band(&g, strip, UI_GFX_SCREEN_W, y, UI_GFX_BAND_H);
        ui_layout_render_band(vm, &g, 33400U);
    }

    free(vm);
}

int main(void)
{
    test_audiocues();
    test_custom_themes();
    test_games();
    test_touch_numpad();
    test_l2_regressions();

    printf("test_batch5_p2: %d passed, %d failed (sizeof(ui_games_vm_t)=%zu B)\n",
           s_passed, s_failed, sizeof(ui_games_vm_t));
    return s_failed == 0 ? 0 : 1;
}
