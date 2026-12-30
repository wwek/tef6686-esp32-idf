// Compact pure-C built-in mini-games suite for 320x240 UI boards.
// Compiled ONLY when CONFIG_TEF_UI_ENABLED=y so headless_esp32s3 stays at 0 bytes.
// Uses a union to keep total VM state under 2 KB RAM.
#pragma once

#include "ui_gfx.h"
#include <stdbool.h>
#include <stdint.h>

#define UI_GAME_COUNT 6U

typedef enum {
    UI_GAME_SNAKE = 0,
    UI_GAME_TEFRIS = 1,
    UI_GAME_TEFMAN = 2,
    UI_GAME_INVADERS = 3,
    UI_GAME_BROTHERS = 4,
    UI_GAME_RDS_QUIZ = 5,
} ui_game_id_t;

typedef enum {
    UI_GAME_BTN_NONE = 0,
    UI_GAME_BTN_LEFT,
    UI_GAME_BTN_RIGHT,
    UI_GAME_BTN_UP,
    UI_GAME_BTN_DOWN,
    UI_GAME_BTN_FIRE,     // Rotate / Shoot / Jump / Answer / Restart on Game Over
    UI_GAME_BTN_PAUSE,
    UI_GAME_BTN_EXIT,
} ui_game_btn_t;

// Snake constants
#define UI_SNAKE_W          16
#define UI_SNAKE_H          10
#define UI_SNAKE_MAX_LEN    120

// TEFris constants
#define UI_TEFRIS_W         10
#define UI_TEFRIS_H         18

// TEF-Man constants
#define UI_TEFMAN_W         15
#define UI_TEFMAN_H         11

// Space Invaders constants
#define UI_INV_ROWS         3
#define UI_INV_COLS         7
#define UI_INV_MAX_EBULLETS 4

// RDS Quiz constants
#define UI_QUIZ_TOTAL_Q     12U

typedef struct {
    int8_t body_x[UI_SNAKE_MAX_LEN];
    int8_t body_y[UI_SNAKE_MAX_LEN];
    uint8_t len;
    int8_t dir_x;
    int8_t dir_y;
    int8_t next_dx;
    int8_t next_dy;
    int8_t food_x;
    int8_t food_y;
} ui_snake_state_t;

typedef struct {
    uint8_t board[UI_TEFRIS_H][UI_TEFRIS_W];
    uint8_t cur_type;   // 0..6
    uint8_t cur_rot;    // 0..3
    int8_t cur_x;
    int8_t cur_y;
    uint8_t next_type;
    uint16_t lines;
} ui_tefris_state_t;

typedef struct {
    uint8_t dots[UI_TEFMAN_H][UI_TEFMAN_W]; // 0=empty, 1=wall, 2=dot, 3=power
    int8_t px;
    int8_t py;
    int8_t pdx;
    int8_t pdy;
    int8_t gx[2];
    int8_t gy[2];
    int8_t gdx[2];
    int8_t gdy[2];
    uint16_t dots_left;
    uint8_t power_ticks;
} ui_tefman_state_t;

typedef struct {
    uint8_t alive[UI_INV_ROWS][UI_INV_COLS];
    int16_t fleet_x;
    int16_t fleet_y;
    int8_t fleet_dir;
    int16_t ship_x;
    bool bullet_active;
    int16_t bullet_x;
    int16_t bullet_y;
    bool ebul_active[UI_INV_MAX_EBULLETS];
    int16_t ebul_x[UI_INV_MAX_EBULLETS];
    int16_t ebul_y[UI_INV_MAX_EBULLETS];
    uint8_t enemies_left;
} ui_invaders_state_t;

typedef struct {
    int16_t player_x;
    int16_t player_y;
    int16_t vy;
    bool on_ground;
    int16_t cam_x;
    uint16_t coin_mask;
    int16_t enemy_x[2];
    int8_t enemy_dir[2];
} ui_brothers_state_t;

typedef struct {
    uint8_t q_idx;
    uint8_t cursor;        // 0..3
    uint8_t correct_count;
    bool answered;
    bool last_correct;
    bool finished;
} ui_quiz_state_t;

typedef struct {
    uint8_t active_game;   // ui_game_id_t
    bool running;
    bool paused;
    bool game_over;
    uint32_t score;
    uint32_t best_score[UI_GAME_COUNT];
    uint8_t level;
    uint8_t lives;
    uint32_t rng_state;
    uint32_t last_tick_ms;
    union {
        ui_snake_state_t snake;
        ui_tefris_state_t tefris;
        ui_tefman_state_t tefman;
        ui_invaders_state_t invaders;
        ui_brothers_state_t brothers;
        ui_quiz_state_t quiz;
    } st;
} ui_games_vm_t;

typedef struct {
    const char *question;
    const char *options[4];
    uint8_t answer_idx;
} ui_quiz_question_t;

const char *ui_game_name(uint8_t game_id);
const char *ui_game_subtitle(uint8_t game_id);
const ui_quiz_question_t *ui_quiz_get_question(uint8_t idx);

void ui_games_init(ui_games_vm_t *gm);
void ui_games_start(ui_games_vm_t *gm, uint8_t game_id, uint32_t now_ms);
void ui_games_stop(ui_games_vm_t *gm);
// Returns false if the game requests exit back to menu.
bool ui_games_input(ui_games_vm_t *gm, ui_game_btn_t btn, uint32_t now_ms);
void ui_games_tick(ui_games_vm_t *gm, uint32_t now_ms);

// Renders the active game screen into a 320x240 band buffer (zero heap allocation).
void ui_games_render_band(const ui_games_vm_t *gm, ui_gfx_t *g);
// Renders the Games launcher menu into a 320x240 band buffer.
void ui_games_render_menu_band(const ui_games_vm_t *gm, uint8_t cursor, ui_gfx_t *g);
