#include "ui_games.h"

#include <stdio.h>
#include <string.h>

static const char *const s_game_names[UI_GAME_COUNT] = {
    "Snake",
    "TEFris",
    "TEF-Man",
    "Space Invaders",
    "TEF Brothers",
    "RDS Quiz",
};

static const char *const s_game_subtitles[UI_GAME_COUNT] = {
    "Classic grid game",
    "7-piece blocks",
    "Maze & 2 ghosts",
    "Alien shooter",
    "Jump platformer",
    "12 radio trivia Qs",
};

static const ui_quiz_question_t s_quiz_questions[UI_QUIZ_TOTAL_Q] = {
    { "RDS PI code length?",
      { "8 bits", "12 bits", "16 bits", "24 bits" }, 2U },
    { "FM stereo pilot tone?",
      { "15 kHz", "19 kHz", "38 kHz", "57 kHz" }, 1U },
    { "RDS subcarrier freq?",
      { "19 kHz", "38 kHz", "57 kHz", "67 kHz" }, 2U },
    { "Europe FM de-emphasis?",
      { "25 us", "50 us", "75 us", "100 us" }, 1U },
    { "Americas FM de-emphasis?",
      { "25 us", "50 us", "75 us", "100 us" }, 2U },
    { "Airband AM channel step?",
      { "5 kHz", "8.33 kHz", "9 kHz", "100 kHz" }, 1U },
    { "MW channel step in EU?",
      { "5 kHz", "9 kHz", "10 kHz", "20 kHz" }, 1U },
    { "OIRT FM band starts at?",
      { "65.8 MHz", "76.0 MHz", "87.5 MHz", "108 MHz" }, 0U },
    { "RDS Long PS max chars?",
      { "8 chars", "16 chars", "32 chars", "64 chars" }, 2U },
    { "49m SW broadcast band?",
      { "3.9 MHz", "5.9-6.2M", "9.4-9.9M", "15.1 MHz" }, 1U },
    { "TEF6686 USN indicates?",
      { "Battery", "Audio vol", "Noise", "Stereo" }, 2U },
    { "AF list in RDS means?",
      { "Audio Freq", "Alt Freq", "Auto Filter", "AM Flag" }, 1U },
};

// 7 tetrominoes x 4 rotations x 4 cells (x, y packed as uint8_t in 0..3)
static const int8_t s_tetro[7][4][4][2] = {
    // I
    { {{0,1},{1,1},{2,1},{3,1}}, {{2,0},{2,1},{2,2},{2,3}},
      {{0,2},{1,2},{2,2},{3,2}}, {{1,0},{1,1},{1,2},{1,3}} },
    // O
    { {{1,0},{2,0},{1,1},{2,1}}, {{1,0},{2,0},{1,1},{2,1}},
      {{1,0},{2,0},{1,1},{2,1}}, {{1,0},{2,0},{1,1},{2,1}} },
    // T
    { {{1,0},{0,1},{1,1},{2,1}}, {{1,0},{1,1},{2,1},{1,2}},
      {{0,1},{1,1},{2,1},{1,2}}, {{1,0},{0,1},{1,1},{1,2}} },
    // S
    { {{1,0},{2,0},{0,1},{1,1}}, {{1,0},{1,1},{2,1},{2,2}},
      {{1,1},{2,1},{0,2},{1,2}}, {{0,0},{0,1},{1,1},{1,2}} },
    // Z
    { {{0,0},{1,0},{1,1},{2,1}}, {{2,0},{1,1},{2,1},{1,2}},
      {{0,1},{1,1},{1,2},{2,2}}, {{1,0},{0,1},{1,1},{0,2}} },
    // J
    { {{0,0},{0,1},{1,1},{2,1}}, {{1,0},{2,0},{1,1},{1,2}},
      {{0,1},{1,1},{2,1},{2,2}}, {{1,0},{1,1},{0,2},{1,2}} },
    // L
    { {{2,0},{0,1},{1,1},{2,1}}, {{1,0},{1,1},{1,2},{2,2}},
      {{0,1},{1,1},{2,1},{0,2}}, {{0,0},{1,0},{1,1},{1,2}} },
};

// TEF-Man base maze (15x11): 1=wall, 2=dot, 3=power, 0=empty
static const uint8_t s_tefman_maze[UI_TEFMAN_H][UI_TEFMAN_W] = {
    {1,1,1,1,1,1,1,1,1,1,1,1,1,1,1},
    {1,3,2,2,2,2,2,1,2,2,2,2,2,3,1},
    {1,2,1,1,2,1,2,1,2,1,2,1,1,2,1},
    {1,2,2,2,2,2,2,2,2,2,2,2,2,2,1},
    {1,2,1,1,2,1,1,0,1,1,2,1,1,2,1},
    {1,2,2,2,2,1,0,0,0,1,2,2,2,2,1},
    {1,2,1,1,2,1,1,1,1,1,2,1,1,2,1},
    {1,2,2,2,2,2,2,2,2,2,2,2,2,2,1},
    {1,2,1,1,2,1,2,1,2,1,2,1,1,2,1},
    {1,3,2,2,2,2,2,1,2,2,2,2,2,3,1},
    {1,1,1,1,1,1,1,1,1,1,1,1,1,1,1},
};

// TEF Brothers platforms (x0, y, w) in world space (0..520)
typedef struct {
    int16_t x;
    int16_t y;
    int16_t w;
} bro_plat_t;

static const bro_plat_t s_bro_plats[] = {
    {   0, 180, 130 },
    { 152, 162,  76 },
    { 246, 144,  84 },
    { 350, 164,  76 },
    { 442, 180, 110 },
    {  90, 136,  52 },
};

static const int16_t s_bro_coins[][2] = {
    { 170, 144 }, { 196, 144 }, { 268, 126 },
    { 294, 126 }, { 112, 118 }, { 378, 146 },
};

static uint32_t next_rng(ui_games_vm_t *gm)
{
    uint32_t x = gm->rng_state;
    if (x == 0U) {
        x = 0x6D2B79F5U;
    }
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    gm->rng_state = x;
    return x;
}

static bool time_reached_ms(uint32_t now_ms, uint32_t deadline_ms)
{
    return (int32_t)(now_ms - deadline_ms) >= 0;
}

static void record_best(ui_games_vm_t *gm)
{
    if (gm->active_game < UI_GAME_COUNT && gm->score > gm->best_score[gm->active_game]) {
        gm->best_score[gm->active_game] = gm->score;
    }
}

const char *ui_game_name(uint8_t game_id)
{
    if (game_id >= UI_GAME_COUNT) {
        game_id = 0U;
    }
    return s_game_names[game_id];
}

const char *ui_game_subtitle(uint8_t game_id)
{
    if (game_id >= UI_GAME_COUNT) {
        game_id = 0U;
    }
    return s_game_subtitles[game_id];
}

const ui_quiz_question_t *ui_quiz_get_question(uint8_t idx)
{
    if (idx >= UI_QUIZ_TOTAL_Q) {
        idx = 0U;
    }
    return &s_quiz_questions[idx];
}

// ---- Snake -----------------------------------------------------------------

static void snake_spawn_food(ui_games_vm_t *gm)
{
    ui_snake_state_t *s = &gm->st.snake;
    for (int tries = 0; tries < 64; tries++) {
        int8_t fx = (int8_t)(next_rng(gm) % UI_SNAKE_W);
        int8_t fy = (int8_t)(next_rng(gm) % UI_SNAKE_H);
        bool hit = false;
        for (uint8_t i = 0U; i < s->len; i++) {
            if (s->body_x[i] == fx && s->body_y[i] == fy) {
                hit = true;
                break;
            }
        }
        if (!hit) {
            s->food_x = fx;
            s->food_y = fy;
            return;
        }
    }
    s->food_x = 0;
    s->food_y = 0;
}

static void snake_init(ui_games_vm_t *gm)
{
    ui_snake_state_t *s = &gm->st.snake;
    memset(s, 0, sizeof(*s));
    s->len = 3U;
    s->body_x[0] = 6; s->body_y[0] = 5;
    s->body_x[1] = 5; s->body_y[1] = 5;
    s->body_x[2] = 4; s->body_y[2] = 5;
    s->dir_x = 1; s->dir_y = 0;
    s->next_dx = 1; s->next_dy = 0;
    snake_spawn_food(gm);
}

static void snake_step(ui_games_vm_t *gm)
{
    ui_snake_state_t *s = &gm->st.snake;
    s->dir_x = s->next_dx;
    s->dir_y = s->next_dy;
    int8_t nx = (int8_t)(s->body_x[0] + s->dir_x);
    int8_t ny = (int8_t)(s->body_y[0] + s->dir_y);

    if (nx < 0 || nx >= UI_SNAKE_W || ny < 0 || ny >= UI_SNAKE_H) {
        gm->game_over = true;
        record_best(gm);
        return;
    }
    for (uint8_t i = 0U; i < s->len; i++) {
        if (s->body_x[i] == nx && s->body_y[i] == ny) {
            gm->game_over = true;
            record_best(gm);
            return;
        }
    }

    bool ate = (nx == s->food_x && ny == s->food_y);
    uint8_t new_len = (ate && s->len < UI_SNAKE_MAX_LEN) ? (uint8_t)(s->len + 1U) : s->len;
    for (uint8_t i = (uint8_t)(new_len - 1U); i > 0U; i--) {
        s->body_x[i] = s->body_x[i - 1U];
        s->body_y[i] = s->body_y[i - 1U];
    }
    s->body_x[0] = nx;
    s->body_y[0] = ny;
    s->len = new_len;

    if (ate) {
        gm->score += 10U;
        gm->level = (uint8_t)(1U + gm->score / 50U);
        record_best(gm);
        snake_spawn_food(gm);
    }
}

// ---- TEFris ----------------------------------------------------------------

static bool tefris_collides(const ui_tefris_state_t *t, uint8_t type, uint8_t rot, int8_t px, int8_t py)
{
    for (int i = 0; i < 4; i++) {
        int x = px + s_tetro[type][rot][i][0];
        int y = py + s_tetro[type][rot][i][1];
        if (x < 0 || x >= UI_TEFRIS_W || y >= UI_TEFRIS_H) {
            return true;
        }
        if (y >= 0 && t->board[y][x] != 0U) {
            return true;
        }
    }
    return false;
}

static void tefris_spawn(ui_games_vm_t *gm)
{
    ui_tefris_state_t *t = &gm->st.tefris;
    t->cur_type = t->next_type;
    t->next_type = (uint8_t)(next_rng(gm) % 7U);
    t->cur_rot = 0U;
    t->cur_x = 3;
    t->cur_y = 0;
    if (tefris_collides(t, t->cur_type, t->cur_rot, t->cur_x, t->cur_y)) {
        gm->game_over = true;
        record_best(gm);
    }
}

static void tefris_init(ui_games_vm_t *gm)
{
    ui_tefris_state_t *t = &gm->st.tefris;
    memset(t, 0, sizeof(*t));
    t->next_type = (uint8_t)(next_rng(gm) % 7U);
    tefris_spawn(gm);
}

static void tefris_lock_and_clear(ui_games_vm_t *gm)
{
    ui_tefris_state_t *t = &gm->st.tefris;
    for (int i = 0; i < 4; i++) {
        int x = t->cur_x + s_tetro[t->cur_type][t->cur_rot][i][0];
        int y = t->cur_y + s_tetro[t->cur_type][t->cur_rot][i][1];
        if (y >= 0 && y < UI_TEFRIS_H && x >= 0 && x < UI_TEFRIS_W) {
            t->board[y][x] = (uint8_t)(t->cur_type + 1U);
        }
    }

    uint8_t cleared = 0U;
    for (int y = UI_TEFRIS_H - 1; y >= 0; y--) {
        bool full = true;
        for (int x = 0; x < UI_TEFRIS_W; x++) {
            if (t->board[y][x] == 0U) {
                full = false;
                break;
            }
        }
        if (full) {
            cleared++;
            for (int ry = y; ry > 0; ry--) {
                memcpy(t->board[ry], t->board[ry - 1], UI_TEFRIS_W);
            }
            memset(t->board[0], 0, UI_TEFRIS_W);
            y++; // Re-check shifted row
        }
    }

    if (cleared > 0U) {
        static const uint16_t s_pts[5] = { 0U, 100U, 300U, 500U, 800U };
        gm->score += (uint32_t)s_pts[cleared <= 4U ? cleared : 4U] * gm->level;
        t->lines = (uint16_t)(t->lines + cleared);
        gm->level = (uint8_t)(1U + t->lines / 5U);
        record_best(gm);
    }
    tefris_spawn(gm);
}

static void tefris_step(ui_games_vm_t *gm)
{
    ui_tefris_state_t *t = &gm->st.tefris;
    if (!tefris_collides(t, t->cur_type, t->cur_rot, t->cur_x, (int8_t)(t->cur_y + 1))) {
        t->cur_y++;
    } else {
        tefris_lock_and_clear(gm);
    }
}

// ---- TEF-Man ---------------------------------------------------------------

static void tefman_load_level(ui_games_vm_t *gm)
{
    ui_tefman_state_t *m = &gm->st.tefman;
    m->dots_left = 0U;
    for (int y = 0; y < UI_TEFMAN_H; y++) {
        for (int x = 0; x < UI_TEFMAN_W; x++) {
            m->dots[y][x] = s_tefman_maze[y][x];
            if (m->dots[y][x] == 2U || m->dots[y][x] == 3U) {
                m->dots_left++;
            }
        }
    }
    m->px = 7; m->py = 7;
    m->pdx = 1; m->pdy = 0;
    m->gx[0] = 6; m->gy[0] = 5; m->gdx[0] = 1; m->gdy[0] = 0;
    m->gx[1] = 8; m->gy[1] = 5; m->gdx[1] = -1; m->gdy[1] = 0;
    m->power_ticks = 0U;
}

static void tefman_init(ui_games_vm_t *gm)
{
    memset(&gm->st.tefman, 0, sizeof(gm->st.tefman));
    gm->lives = 3U;
    tefman_load_level(gm);
}

static void tefman_step(ui_games_vm_t *gm)
{
    ui_tefman_state_t *m = &gm->st.tefman;
    int nx = m->px + m->pdx;
    int ny = m->py + m->pdy;
    if (nx >= 0 && nx < UI_TEFMAN_W && ny >= 0 && ny < UI_TEFMAN_H && m->dots[ny][nx] != 1U) {
        m->px = (int8_t)nx;
        m->py = (int8_t)ny;
    }

    uint8_t cell = m->dots[m->py][m->px];
    if (cell == 2U || cell == 3U) {
        m->dots[m->py][m->px] = 0U;
        if (m->dots_left > 0U) {
            m->dots_left--;
        }
        gm->score += (cell == 3U) ? 50U : 10U;
        if (cell == 3U) {
            m->power_ticks = 20U;
        }
        record_best(gm);
        if (m->dots_left == 0U) {
            gm->level++;
            tefman_load_level(gm);
            return;
        }
    }

    if (m->power_ticks > 0U) {
        m->power_ticks--;
    }

    static const int8_t s_dirs[4][2] = { {1,0}, {-1,0}, {0,1}, {0,-1} };
    for (int i = 0; i < 2; i++) {
        int gx = m->gx[i] + m->gdx[i];
        int gy = m->gy[i] + m->gdy[i];
        if (gx < 0 || gx >= UI_TEFMAN_W || gy < 0 || gy >= UI_TEFMAN_H || m->dots[gy][gx] == 1U) {
            uint8_t start = (uint8_t)(next_rng(gm) % 4U);
            for (int k = 0; k < 4; k++) {
                uint8_t d = (uint8_t)((start + k) % 4U);
                int tx = m->gx[i] + s_dirs[d][0];
                int ty = m->gy[i] + s_dirs[d][1];
                if (tx >= 0 && tx < UI_TEFMAN_W && ty >= 0 && ty < UI_TEFMAN_H && m->dots[ty][tx] != 1U) {
                    m->gdx[i] = s_dirs[d][0];
                    m->gdy[i] = s_dirs[d][1];
                    gx = tx;
                    gy = ty;
                    break;
                }
            }
        }
        m->gx[i] = (int8_t)gx;
        m->gy[i] = (int8_t)gy;

        if (m->gx[i] == m->px && m->gy[i] == m->py) {
            if (m->power_ticks > 0U) {
                gm->score += 100U;
                record_best(gm);
                m->gx[i] = 7; m->gy[i] = 5;
            } else {
                if (gm->lives > 1U) {
                    gm->lives--;
                    m->px = 7; m->py = 7;
                } else {
                    gm->lives = 0U;
                    gm->game_over = true;
                    record_best(gm);
                }
                return;
            }
        }
    }
}

// ---- Space Invaders --------------------------------------------------------

static void invaders_spawn_wave(ui_games_vm_t *gm)
{
    ui_invaders_state_t *iv = &gm->st.invaders;
    for (int r = 0; r < UI_INV_ROWS; r++) {
        for (int c = 0; c < UI_INV_COLS; c++) {
            iv->alive[r][c] = 1U;
        }
    }
    iv->enemies_left = (uint8_t)(UI_INV_ROWS * UI_INV_COLS);
    iv->fleet_x = 34;
    iv->fleet_y = 48;
    iv->fleet_dir = 1;
}

static void invaders_init(ui_games_vm_t *gm)
{
    ui_invaders_state_t *iv = &gm->st.invaders;
    memset(iv, 0, sizeof(*iv));
    gm->lives = 3U;
    iv->ship_x = 152;
    invaders_spawn_wave(gm);
}

static void invaders_step(ui_games_vm_t *gm)
{
    ui_invaders_state_t *iv = &gm->st.invaders;

    // Move player bullet
    if (iv->bullet_active) {
        iv->bullet_y = (int16_t)(iv->bullet_y - 10);
        if (iv->bullet_y < 32) {
            iv->bullet_active = false;
        } else {
            for (int r = 0; r < UI_INV_ROWS && iv->bullet_active; r++) {
                for (int c = 0; c < UI_INV_COLS && iv->bullet_active; c++) {
                    if (!iv->alive[r][c]) {
                        continue;
                    }
                    int16_t ex = (int16_t)(iv->fleet_x + c * 32);
                    int16_t ey = (int16_t)(iv->fleet_y + r * 22);
                    if (iv->bullet_x >= ex && iv->bullet_x <= ex + 20 &&
                        iv->bullet_y >= ey && iv->bullet_y <= ey + 12) {
                        iv->alive[r][c] = 0U;
                        iv->bullet_active = false;
                        if (iv->enemies_left > 0U) {
                            iv->enemies_left--;
                        }
                        gm->score += (uint32_t)(UI_INV_ROWS - r) * 20U;
                        record_best(gm);
                        if (iv->enemies_left == 0U) {
                            gm->level++;
                            invaders_spawn_wave(gm);
                            return;
                        }
                    }
                }
            }
        }
    }

    // Move alien fleet
    iv->fleet_x = (int16_t)(iv->fleet_x + iv->fleet_dir * (3 + (int16_t)gm->level));
    int16_t max_x = 320 - (UI_INV_COLS * 32) - 8;
    if (iv->fleet_x < 12) {
        iv->fleet_x = 12;
        iv->fleet_dir = 1;
        iv->fleet_y = (int16_t)(iv->fleet_y + 8);
    } else if (iv->fleet_x > max_x) {
        iv->fleet_x = max_x;
        iv->fleet_dir = -1;
        iv->fleet_y = (int16_t)(iv->fleet_y + 8);
    }
    if (iv->fleet_y + UI_INV_ROWS * 22 >= 186) {
        gm->game_over = true;
        record_best(gm);
        return;
    }

    // Randomly spawn enemy bullet
    if ((next_rng(gm) % 10U) == 0U) {
        for (int b = 0; b < UI_INV_MAX_EBULLETS; b++) {
            if (!iv->ebul_active[b]) {
                int c = (int)(next_rng(gm) % UI_INV_COLS);
                for (int r = UI_INV_ROWS - 1; r >= 0; r--) {
                    if (iv->alive[r][c]) {
                        iv->ebul_active[b] = true;
                        iv->ebul_x[b] = (int16_t)(iv->fleet_x + c * 32 + 10);
                        iv->ebul_y[b] = (int16_t)(iv->fleet_y + r * 22 + 12);
                        break;
                    }
                }
                break;
            }
        }
    }

    // Move enemy bullets
    for (int b = 0; b < UI_INV_MAX_EBULLETS; b++) {
        if (!iv->ebul_active[b]) {
            continue;
        }
        iv->ebul_y[b] = (int16_t)(iv->ebul_y[b] + 6);
        if (iv->ebul_y[b] > 210) {
            iv->ebul_active[b] = false;
        } else if (iv->ebul_y[b] >= 188 && iv->ebul_y[b] <= 202 &&
                   iv->ebul_x[b] >= iv->ship_x && iv->ebul_x[b] <= iv->ship_x + 24) {
            iv->ebul_active[b] = false;
            if (gm->lives > 1U) {
                gm->lives--;
            } else {
                gm->lives = 0U;
                gm->game_over = true;
                record_best(gm);
            }
            return;
        }
    }
}

// ---- TEF Brothers ----------------------------------------------------------

static void brothers_init(ui_games_vm_t *gm)
{
    ui_brothers_state_t *br = &gm->st.brothers;
    memset(br, 0, sizeof(*br));
    gm->lives = 3U;
    br->player_x = 24;
    br->player_y = 164;
    br->on_ground = true;
    br->enemy_x[0] = 270; br->enemy_dir[0] = -1;
    br->enemy_x[1] = 380; br->enemy_dir[1] = 1;
}

static void brothers_step(ui_games_vm_t *gm)
{
    ui_brothers_state_t *br = &gm->st.brothers;
    int16_t prev_y = br->player_y;
    br->vy = (int16_t)(br->vy + 3);
    br->player_y = (int16_t)(br->player_y + br->vy);
    br->on_ground = false;

    for (size_t i = 0; i < sizeof(s_bro_plats) / sizeof(s_bro_plats[0]); i++) {
        const bro_plat_t *p = &s_bro_plats[i];
        if (br->player_x + 12 > p->x && br->player_x < p->x + p->w &&
            br->vy >= 0 && prev_y + 16 <= p->y + 4 && br->player_y + 16 >= p->y) {
            br->player_y = (int16_t)(p->y - 16);
            br->vy = 0;
            br->on_ground = true;
            break;
        }
    }

    // Coins
    for (size_t i = 0; i < sizeof(s_bro_coins) / sizeof(s_bro_coins[0]); i++) {
        if ((br->coin_mask & (1U << i)) != 0U) {
            continue;
        }
        int16_t cx = s_bro_coins[i][0];
        int16_t cy = s_bro_coins[i][1];
        if (br->player_x + 12 >= cx && br->player_x <= cx + 8 &&
            br->player_y + 16 >= cy && br->player_y <= cy + 8) {
            br->coin_mask |= (uint16_t)(1U << i);
            gm->score += 50U;
            record_best(gm);
        }
    }

    // Simple patrol enemies
    br->enemy_x[0] = (int16_t)(br->enemy_x[0] + br->enemy_dir[0] * 2);
    if (br->enemy_x[0] < 250 || br->enemy_x[0] > 316) {
        br->enemy_dir[0] = (int8_t)-br->enemy_dir[0];
    }
    br->enemy_x[1] = (int16_t)(br->enemy_x[1] + br->enemy_dir[1] * 2);
    if (br->enemy_x[1] < 354 || br->enemy_x[1] > 410) {
        br->enemy_dir[1] = (int8_t)-br->enemy_dir[1];
    }

    // Pit fall
    if (br->player_y > 220) {
        if (gm->lives > 1U) {
            gm->lives--;
            br->player_x = 24;
            br->player_y = 164;
            br->vy = 0;
            br->cam_x = 0;
        } else {
            gm->lives = 0U;
            gm->game_over = true;
            record_best(gm);
        }
        return;
    }

    // Flagpole goal at x=512
    if (br->player_x >= 504) {
        gm->score += 200U;
        gm->level++;
        record_best(gm);
        br->player_x = 24;
        br->player_y = 164;
        br->cam_x = 0;
        br->coin_mask = 0U;
        return;
    }

    // Camera follows player
    int16_t target_cam = (int16_t)(br->player_x - 100);
    if (target_cam < 0) {
        target_cam = 0;
    } else if (target_cam > 232) {
        target_cam = 232;
    }
    br->cam_x = target_cam;
}

// ---- RDS Quiz --------------------------------------------------------------

static void quiz_init(ui_games_vm_t *gm)
{
    memset(&gm->st.quiz, 0, sizeof(gm->st.quiz));
    gm->lives = 1U;
}

// ---- Public API ------------------------------------------------------------

void ui_games_init(ui_games_vm_t *gm)
{
    if (gm == NULL) {
        return;
    }
    memset(gm, 0, sizeof(*gm));
    gm->rng_state = 0x13579BDFU;
}

void ui_games_start(ui_games_vm_t *gm, uint8_t game_id, uint32_t now_ms)
{
    if (gm == NULL) {
        return;
    }
    if (game_id >= UI_GAME_COUNT) {
        game_id = UI_GAME_SNAKE;
    }
    gm->active_game = game_id;
    gm->running = true;
    gm->paused = false;
    gm->game_over = false;
    gm->score = 0U;
    gm->level = 1U;
    gm->lives = 1U;
    gm->last_tick_ms = now_ms;
    gm->rng_state ^= (now_ms * 2654435761U) ^ ((uint32_t)game_id << 16);

    switch (game_id) {
    case UI_GAME_SNAKE:    snake_init(gm); break;
    case UI_GAME_TEFRIS:   tefris_init(gm); break;
    case UI_GAME_TEFMAN:   tefman_init(gm); break;
    case UI_GAME_INVADERS: invaders_init(gm); break;
    case UI_GAME_BROTHERS: brothers_init(gm); break;
    case UI_GAME_RDS_QUIZ: quiz_init(gm); break;
    default: break;
    }
}

void ui_games_stop(ui_games_vm_t *gm)
{
    if (gm == NULL) {
        return;
    }
    record_best(gm);
    gm->running = false;
    gm->paused = false;
}

bool ui_games_input(ui_games_vm_t *gm, ui_game_btn_t btn, uint32_t now_ms)
{
    if (gm == NULL || !gm->running) {
        return false;
    }
    if (btn == UI_GAME_BTN_EXIT) {
        ui_games_stop(gm);
        return false;
    }
    if (btn == UI_GAME_BTN_PAUSE && !gm->game_over) {
        gm->paused = !gm->paused;
        return true;
    }
    if (gm->game_over) {
        if (btn == UI_GAME_BTN_FIRE) {
            ui_games_start(gm, gm->active_game, now_ms);
        }
        return true;
    }
    if (gm->paused) {
        return true;
    }

    switch (gm->active_game) {
    case UI_GAME_SNAKE: {
        ui_snake_state_t *s = &gm->st.snake;
        if (btn == UI_GAME_BTN_LEFT && s->dir_x != 1) {
            s->next_dx = -1; s->next_dy = 0;
        } else if (btn == UI_GAME_BTN_RIGHT && s->dir_x != -1) {
            s->next_dx = 1; s->next_dy = 0;
        } else if (btn == UI_GAME_BTN_UP && s->dir_y != 1) {
            s->next_dx = 0; s->next_dy = -1;
        } else if (btn == UI_GAME_BTN_DOWN && s->dir_y != -1) {
            s->next_dx = 0; s->next_dy = 1;
        } else if (btn == UI_GAME_BTN_FIRE) {
            // Rotate direction clockwise (single-button/encoder friendly).
            int8_t dx = s->dir_x;
            int8_t dy = s->dir_y;
            s->next_dx = (int8_t)(-dy);
            s->next_dy = dx;
        }
        break;
    }
    case UI_GAME_TEFRIS: {
        ui_tefris_state_t *t = &gm->st.tefris;
        if (btn == UI_GAME_BTN_LEFT && !tefris_collides(t, t->cur_type, t->cur_rot, (int8_t)(t->cur_x - 1), t->cur_y)) {
            t->cur_x--;
        } else if (btn == UI_GAME_BTN_RIGHT && !tefris_collides(t, t->cur_type, t->cur_rot, (int8_t)(t->cur_x + 1), t->cur_y)) {
            t->cur_x++;
        } else if (btn == UI_GAME_BTN_UP || btn == UI_GAME_BTN_FIRE) {
            uint8_t nr = (uint8_t)((t->cur_rot + 1U) & 3U);
            if (!tefris_collides(t, t->cur_type, nr, t->cur_x, t->cur_y)) {
                t->cur_rot = nr;
            } else if (!tefris_collides(t, t->cur_type, nr, (int8_t)(t->cur_x - 1), t->cur_y)) {
                t->cur_x--; t->cur_rot = nr;
            } else if (!tefris_collides(t, t->cur_type, nr, (int8_t)(t->cur_x + 1), t->cur_y)) {
                t->cur_x++; t->cur_rot = nr;
            }
        } else if (btn == UI_GAME_BTN_DOWN) {
            tefris_step(gm);
        }
        break;
    }
    case UI_GAME_TEFMAN: {
        ui_tefman_state_t *m = &gm->st.tefman;
        if (btn == UI_GAME_BTN_LEFT)  { m->pdx = -1; m->pdy = 0; }
        if (btn == UI_GAME_BTN_RIGHT) { m->pdx = 1;  m->pdy = 0; }
        if (btn == UI_GAME_BTN_UP)    { m->pdx = 0;  m->pdy = -1; }
        if (btn == UI_GAME_BTN_DOWN)  { m->pdx = 0;  m->pdy = 1; }
        break;
    }
    case UI_GAME_INVADERS: {
        ui_invaders_state_t *iv = &gm->st.invaders;
        if (btn == UI_GAME_BTN_LEFT && iv->ship_x > 12) {
            iv->ship_x = (int16_t)(iv->ship_x - 14);
        } else if (btn == UI_GAME_BTN_RIGHT && iv->ship_x < 284) {
            iv->ship_x = (int16_t)(iv->ship_x + 14);
        } else if (btn == UI_GAME_BTN_FIRE || btn == UI_GAME_BTN_UP) {
            if (!iv->bullet_active) {
                iv->bullet_active = true;
                iv->bullet_x = (int16_t)(iv->ship_x + 11);
                iv->bullet_y = 186;
            }
        }
        break;
    }
    case UI_GAME_BROTHERS: {
        ui_brothers_state_t *br = &gm->st.brothers;
        if (btn == UI_GAME_BTN_LEFT && br->player_x > 4) {
            br->player_x = (int16_t)(br->player_x - 10);
        } else if (btn == UI_GAME_BTN_RIGHT && br->player_x < 520) {
            br->player_x = (int16_t)(br->player_x + 10);
        } else if ((btn == UI_GAME_BTN_FIRE || btn == UI_GAME_BTN_UP) && br->on_ground) {
            br->vy = -18;
            br->on_ground = false;
        }
        break;
    }
    case UI_GAME_RDS_QUIZ: {
        ui_quiz_state_t *q = &gm->st.quiz;
        if (q->finished) {
            if (btn == UI_GAME_BTN_FIRE) {
                ui_games_start(gm, UI_GAME_RDS_QUIZ, now_ms);
            }
            break;
        }
        if (q->answered) {
            if (btn == UI_GAME_BTN_FIRE || btn == UI_GAME_BTN_RIGHT || btn == UI_GAME_BTN_DOWN) {
                q->answered = false;
                q->cursor = 0U;
                q->q_idx++;
                if (q->q_idx >= UI_QUIZ_TOTAL_Q) {
                    q->finished = true;
                    gm->game_over = true;
                    record_best(gm);
                }
            }
            break;
        }
        if (btn == UI_GAME_BTN_UP || btn == UI_GAME_BTN_LEFT) {
            q->cursor = (uint8_t)((q->cursor + 3U) & 3U);
        } else if (btn == UI_GAME_BTN_DOWN || btn == UI_GAME_BTN_RIGHT) {
            q->cursor = (uint8_t)((q->cursor + 1U) & 3U);
        } else if (btn == UI_GAME_BTN_FIRE) {
            q->answered = true;
            q->last_correct = (q->cursor == s_quiz_questions[q->q_idx].answer_idx);
            if (q->last_correct) {
                q->correct_count++;
                gm->score += 100U;
                record_best(gm);
            }
        }
        break;
    }
    default:
        break;
    }
    return true;
}

void ui_games_tick(ui_games_vm_t *gm, uint32_t now_ms)
{
    if (gm == NULL || !gm->running || gm->paused || gm->game_over) {
        return;
    }
    uint32_t interval_ms = 220U;
    switch (gm->active_game) {
    case UI_GAME_SNAKE:
        interval_ms = (gm->level < 8U) ? (uint32_t)(240U - gm->level * 18U) : 100U;
        break;
    case UI_GAME_TEFRIS:
        interval_ms = (gm->level < 8U) ? (uint32_t)(520U - gm->level * 48U) : 140U;
        break;
    case UI_GAME_TEFMAN:
        interval_ms = 260U;
        break;
    case UI_GAME_INVADERS:
        interval_ms = 120U;
        break;
    case UI_GAME_BROTHERS:
        interval_ms = 90U;
        break;
    case UI_GAME_RDS_QUIZ:
    default:
        return; // Turn-based
    }
    if (!time_reached_ms(now_ms, gm->last_tick_ms + interval_ms)) {
        return;
    }
    gm->last_tick_ms = now_ms;

    switch (gm->active_game) {
    case UI_GAME_SNAKE:    snake_step(gm); break;
    case UI_GAME_TEFRIS:   tefris_step(gm); break;
    case UI_GAME_TEFMAN:   tefman_step(gm); break;
    case UI_GAME_INVADERS: invaders_step(gm); break;
    case UI_GAME_BROTHERS: brothers_step(gm); break;
    default: break;
    }
}

// ---- Band-Buffered 320x240 Rendering ---------------------------------------

static void draw_game_header_footer(const ui_games_vm_t *gm, ui_gfx_t *g)
{
    // Top bar (0..26)
    ui_gfx_fill_rect(g, 0, 0, 320, 26, UI_COL_CARD);
    ui_gfx_hline(g, 0, 26, 320, UI_COL_BORDER);
    ui_gfx_draw_text(g, 10, 9, ui_game_name(gm->active_game), UI_COL_ACCENT, 1);

    char hud[48];
    if (gm->active_game == UI_GAME_RDS_QUIZ) {
        uint8_t cur_q = (gm->st.quiz.q_idx < UI_QUIZ_TOTAL_Q)
                        ? (uint8_t)(gm->st.quiz.q_idx + 1U) : UI_QUIZ_TOTAL_Q;
        snprintf(hud, sizeof(hud), "Q %u/%u  SC %lu",
                 (unsigned)cur_q, (unsigned)UI_QUIZ_TOTAL_Q, (unsigned long)gm->score);
    } else if (gm->lives > 1U) {
        snprintf(hud, sizeof(hud), "L%u LV%u SC %lu",
                 (unsigned)gm->lives, (unsigned)gm->level, (unsigned long)gm->score);
    } else {
        snprintf(hud, sizeof(hud), "LV%u  SC %lu",
                 (unsigned)gm->level, (unsigned long)gm->score);
    }
    ui_gfx_draw_text_clipped(g, 165, 9, 148, hud, UI_COL_FREQ, 1);

    // Bottom bar (218..240)
    ui_gfx_fill_rect(g, 0, 218, 320, 22, UI_COL_CARD);
    ui_gfx_hline(g, 0, 218, 320, UI_COL_BORDER);
    const char *hint = gm->game_over
                       ? "OK: Restart   LONG/MODE: Back"
                       : (gm->paused ? "PAUSED  MODE: Resume  LONG: Exit"
                                     : "TURN/2468: Move  OK: Act  MODE: Pause");
    ui_gfx_draw_text_clipped(g, 10, 225, 300, hint, UI_COL_MUTED, 1);
}

static void render_game_overlay(const ui_games_vm_t *gm, ui_gfx_t *g)
{
    if (!gm->paused && !gm->game_over) {
        return;
    }
    ui_gfx_fill_rect(g, 66, 86, 188, 66, UI_COL_CARD);
    ui_gfx_draw_rect(g, 66, 86, 188, 66, gm->game_over ? UI_COL_RED : UI_COL_AMBER);
    const char *title = gm->game_over ? "GAME OVER" : "PAUSED";
    ui_gfx_draw_text(g, gm->game_over ? 106 : 124, 98, title,
                     gm->game_over ? UI_COL_RED : UI_COL_AMBER, 2);
    char buf[40];
    snprintf(buf, sizeof(buf), "Score:%lu  Best:%lu",
             (unsigned long)gm->score,
             (unsigned long)gm->best_score[gm->active_game < UI_GAME_COUNT ? gm->active_game : 0U]);
    ui_gfx_draw_text_clipped(g, 82, 126, 158, buf, UI_COL_TEXT, 1);
}

static uint16_t tetro_color(uint8_t id)
{
    switch (id) {
    case 1: return UI_COL_ACCENT;
    case 2: return UI_COL_YELLOW;
    case 3: return UI_COL_INDIGO;
    case 4: return UI_COL_GREEN;
    case 5: return UI_COL_RED;
    case 6: return UI_COL_ORANGE;
    case 7: return UI_COL_AMBER;
    default: return UI_COL_ACCENT;
    }
}

void ui_games_render_band(const ui_games_vm_t *gm, ui_gfx_t *g)
{
    if (gm == NULL || g == NULL) {
        return;
    }
    ui_gfx_clear(g, UI_COL_BG);
    draw_game_header_footer(gm, g);

    switch (gm->active_game) {
    case UI_GAME_SNAKE: {
        const ui_snake_state_t *s = &gm->st.snake;
        const int16_t cs = 16;
        const int16_t ox = (320 - UI_SNAKE_W * cs) / 2;
        const int16_t oy = 42;
        ui_gfx_fill_rect(g, ox, oy, UI_SNAKE_W * cs, UI_SNAKE_H * cs, UI_COL_CARD);
        ui_gfx_draw_rect(g, ox - 1, oy - 1, UI_SNAKE_W * cs + 2, UI_SNAKE_H * cs + 2, UI_COL_BORDER);
        // Subtle grid dots
        for (int r = 0; r < UI_SNAKE_H; r++) {
            for (int c = 0; c < UI_SNAKE_W; c++) {
                ui_gfx_pixel(g, (int16_t)(ox + c * cs + 8), (int16_t)(oy + r * cs + 8), UI_COL_BAR_OFF);
            }
        }
        // Food
        ui_gfx_fill_rect(g, (int16_t)(ox + s->food_x * cs + 2),
                         (int16_t)(oy + s->food_y * cs + 2), cs - 4, cs - 4, UI_COL_RED);
        // Snake body
        for (uint8_t i = 0U; i < s->len; i++) {
            uint16_t col = (i == 0U) ? UI_COL_FREQ : UI_COL_GREEN;
            ui_gfx_fill_rect(g, (int16_t)(ox + s->body_x[i] * cs + 1),
                             (int16_t)(oy + s->body_y[i] * cs + 1), cs - 2, cs - 2, col);
        }
        break;
    }
    case UI_GAME_TEFRIS: {
        const ui_tefris_state_t *t = &gm->st.tefris;
        const int16_t cs = 10;
        const int16_t ox = 86;
        const int16_t oy = 32;
        ui_gfx_fill_rect(g, ox, oy, UI_TEFRIS_W * cs, UI_TEFRIS_H * cs, UI_COL_CARD);
        ui_gfx_draw_rect(g, ox - 1, oy - 1, UI_TEFRIS_W * cs + 2, UI_TEFRIS_H * cs + 2, UI_COL_BORDER);
        for (int y = 0; y < UI_TEFRIS_H; y++) {
            for (int x = 0; x < UI_TEFRIS_W; x++) {
                if (t->board[y][x] != 0U) {
                    ui_gfx_fill_rect(g, (int16_t)(ox + x * cs + 1),
                                     (int16_t)(oy + y * cs + 1), cs - 2, cs - 2,
                                     tetro_color(t->board[y][x]));
                }
            }
        }
        // Active piece
        for (int i = 0; i < 4; i++) {
            int px = t->cur_x + s_tetro[t->cur_type][t->cur_rot][i][0];
            int py = t->cur_y + s_tetro[t->cur_type][t->cur_rot][i][1];
            if (py >= 0 && py < UI_TEFRIS_H && px >= 0 && px < UI_TEFRIS_W) {
                ui_gfx_fill_rect(g, (int16_t)(ox + px * cs + 1),
                                 (int16_t)(oy + py * cs + 1), cs - 2, cs - 2,
                                 tetro_color((uint8_t)(t->cur_type + 1U)));
            }
        }
        // Side panel: NEXT + Lines/Best
        ui_gfx_fill_rect(g, 206, 32, 92, 180, UI_COL_CARD);
        ui_gfx_draw_rect(g, 206, 32, 92, 180, UI_COL_BORDER);
        ui_gfx_draw_text(g, 218, 42, "NEXT", UI_COL_MUTED, 1);
        for (int i = 0; i < 4; i++) {
            int nx = s_tetro[t->next_type][0][i][0];
            int ny = s_tetro[t->next_type][0][i][1];
            ui_gfx_fill_rect(g, (int16_t)(226 + nx * 12), (int16_t)(58 + ny * 12),
                             10, 10, tetro_color((uint8_t)(t->next_type + 1U)));
        }
        char buf[24];
        snprintf(buf, sizeof(buf), "LINES %u", (unsigned)t->lines);
        ui_gfx_draw_text(g, 216, 122, buf, UI_COL_TEXT, 1);
        snprintf(buf, sizeof(buf), "LVL   %u", (unsigned)gm->level);
        ui_gfx_draw_text(g, 216, 140, buf, UI_COL_ACCENT, 1);
        snprintf(buf, sizeof(buf), "BEST  %lu", (unsigned long)gm->best_score[UI_GAME_TEFRIS]);
        ui_gfx_draw_text_clipped(g, 216, 158, 76, buf, UI_COL_AMBER, 1);
        break;
    }
    case UI_GAME_TEFMAN: {
        const ui_tefman_state_t *m = &gm->st.tefman;
        const int16_t cs = 16;
        const int16_t ox = (320 - UI_TEFMAN_W * cs) / 2;
        const int16_t oy = 34;
        for (int y = 0; y < UI_TEFMAN_H; y++) {
            for (int x = 0; x < UI_TEFMAN_W; x++) {
                int16_t px = (int16_t)(ox + x * cs);
                int16_t py = (int16_t)(oy + y * cs);
                if (m->dots[y][x] == 1U) {
                    ui_gfx_fill_rect(g, px + 1, py + 1, cs - 2, cs - 2, UI_COL_INDIGO);
                } else if (m->dots[y][x] == 2U) {
                    ui_gfx_fill_rect(g, px + 6, py + 6, 4, 4, UI_COL_TEXT);
                } else if (m->dots[y][x] == 3U) {
                    ui_gfx_fill_rect(g, px + 4, py + 4, 8, 8, UI_COL_AMBER);
                }
            }
        }
        // Player
        ui_gfx_fill_rect(g, (int16_t)(ox + m->px * cs + 2),
                         (int16_t)(oy + m->py * cs + 2), cs - 4, cs - 4, UI_COL_YELLOW);
        // Ghosts
        for (int i = 0; i < 2; i++) {
            uint16_t gc = (m->power_ticks > 0U) ? UI_COL_ACCENT : (i == 0 ? UI_COL_RED : UI_COL_ORANGE);
            ui_gfx_fill_rect(g, (int16_t)(ox + m->gx[i] * cs + 2),
                             (int16_t)(oy + m->gy[i] * cs + 2), cs - 4, cs - 4, gc);
        }
        break;
    }
    case UI_GAME_INVADERS: {
        const ui_invaders_state_t *iv = &gm->st.invaders;
        for (int r = 0; r < UI_INV_ROWS; r++) {
            uint16_t col = (r == 0) ? UI_COL_RED : (r == 1 ? UI_COL_AMBER : UI_COL_GREEN);
            for (int c = 0; c < UI_INV_COLS; c++) {
                if (!iv->alive[r][c]) {
                    continue;
                }
                int16_t ex = (int16_t)(iv->fleet_x + c * 32);
                int16_t ey = (int16_t)(iv->fleet_y + r * 22);
                ui_gfx_fill_rect(g, ex, ey, 20, 10, col);
                ui_gfx_fill_rect(g, ex + 4, ey + 10, 4, 3, col);
                ui_gfx_fill_rect(g, ex + 12, ey + 10, 4, 3, col);
            }
        }
        // Ship
        ui_gfx_fill_rect(g, iv->ship_x, 194, 24, 8, UI_COL_ACCENT);
        ui_gfx_fill_rect(g, iv->ship_x + 9, 188, 6, 6, UI_COL_FREQ);
        if (iv->bullet_active) {
            ui_gfx_fill_rect(g, iv->bullet_x, iv->bullet_y, 3, 8, UI_COL_YELLOW);
        }
        for (int b = 0; b < UI_INV_MAX_EBULLETS; b++) {
            if (iv->ebul_active[b]) {
                ui_gfx_fill_rect(g, iv->ebul_x[b], iv->ebul_y[b], 3, 8, UI_COL_ORANGE);
            }
        }
        break;
    }
    case UI_GAME_BROTHERS: {
        const ui_brothers_state_t *br = &gm->st.brothers;
        for (size_t i = 0; i < sizeof(s_bro_plats) / sizeof(s_bro_plats[0]); i++) {
            const bro_plat_t *p = &s_bro_plats[i];
            int16_t sx = (int16_t)(p->x - br->cam_x);
            ui_gfx_fill_rect(g, sx, p->y, p->w, 10, UI_COL_GREEN);
            ui_gfx_fill_rect(g, sx, p->y + 10, p->w, 12, UI_COL_CARD_ALT);
        }
        for (size_t i = 0; i < sizeof(s_bro_coins) / sizeof(s_bro_coins[0]); i++) {
            if ((br->coin_mask & (1U << i)) != 0U) {
                continue;
            }
            ui_gfx_fill_rect(g, (int16_t)(s_bro_coins[i][0] - br->cam_x),
                             s_bro_coins[i][1], 8, 8, UI_COL_YELLOW);
        }
        // Enemies
        for (int i = 0; i < 2; i++) {
            ui_gfx_fill_rect(g, (int16_t)(br->enemy_x[i] - br->cam_x),
                             (i == 0 ? 132 : 152), 12, 12, UI_COL_ORANGE);
        }
        // Flagpole
        ui_gfx_vline(g, (int16_t)(512 - br->cam_x), 112, 68, UI_COL_FREQ);
        ui_gfx_fill_rect(g, (int16_t)(513 - br->cam_x), 114, 16, 10, UI_COL_RED);
        // Player
        ui_gfx_fill_rect(g, (int16_t)(br->player_x - br->cam_x), br->player_y, 12, 16, UI_COL_ACCENT);
        break;
    }
    case UI_GAME_RDS_QUIZ: {
        const ui_quiz_state_t *q = &gm->st.quiz;
        if (q->finished) {
            ui_gfx_fill_rect(g, 36, 62, 248, 114, UI_COL_CARD);
            ui_gfx_draw_rect(g, 36, 62, 248, 114, UI_COL_ACCENT);
            ui_gfx_draw_text(g, 82, 82, "QUIZ COMPLETE", UI_COL_ACCENT, 2);
            char res[40];
            snprintf(res, sizeof(res), "Correct: %u / %u",
                     (unsigned)q->correct_count, (unsigned)UI_QUIZ_TOTAL_Q);
            ui_gfx_draw_text(g, 104, 118, res, UI_COL_GREEN, 1);
            snprintf(res, sizeof(res), "Total Score: %lu", (unsigned long)gm->score);
            ui_gfx_draw_text(g, 100, 140, res, UI_COL_FREQ, 1);
            return;
        }
        const ui_quiz_question_t *qq = &s_quiz_questions[q->q_idx];
        ui_gfx_fill_rect(g, 12, 36, 296, 40, UI_COL_CARD);
        ui_gfx_draw_rect(g, 12, 36, 296, 40, UI_COL_BORDER);
        ui_gfx_draw_text_clipped(g, 22, 52, 276, qq->question, UI_COL_FREQ, 1);

        for (uint8_t i = 0U; i < 4U; i++) {
            int16_t oy = (int16_t)(86 + i * 28);
            bool sel = (i == q->cursor);
            uint16_t bg = sel ? UI_COL_CARD_ALT : UI_COL_CARD;
            uint16_t bd = sel ? UI_COL_ACCENT : UI_COL_BORDER;
            uint16_t fg = sel ? UI_COL_FREQ : UI_COL_TEXT;
            if (q->answered) {
                if (i == qq->answer_idx) {
                    bg = UI_COL_CARD_ALT;
                    bd = UI_COL_GREEN;
                    fg = UI_COL_GREEN;
                } else if (sel && !q->last_correct) {
                    bd = UI_COL_RED;
                    fg = UI_COL_RED;
                }
            }
            ui_gfx_fill_rect(g, 20, oy, 280, 22, bg);
            ui_gfx_draw_rect(g, 20, oy, 280, 22, bd);
            char opt[40];
            snprintf(opt, sizeof(opt), "%c) %s", (char)('A' + i), qq->options[i]);
            ui_gfx_draw_text_clipped(g, 32, oy + 7, 256, opt, fg, 1);
        }

        if (q->answered) {
            const char *msg = q->last_correct ? "CORRECT! Press OK for next" : "WRONG! Green = Answer (OK next)";
            ui_gfx_draw_text_clipped(g, 24, 202, 276, msg,
                                     q->last_correct ? UI_COL_GREEN : UI_COL_RED, 1);
        }
        return;
    }
    default:
        break;
    }

    render_game_overlay(gm, g);
}

void ui_games_render_menu_band(const ui_games_vm_t *gm, uint8_t cursor, ui_gfx_t *g)
{
    if (g == NULL) {
        return;
    }
    ui_gfx_clear(g, UI_COL_BG);
    ui_gfx_fill_rect(g, 0, 0, 320, 26, UI_COL_CARD);
    ui_gfx_hline(g, 0, 26, 320, UI_COL_BORDER);
    ui_gfx_draw_text(g, 10, 9, "GAMES (6 BUILT-IN)", UI_COL_ACCENT, 1);
    ui_gfx_draw_text(g, 222, 9, "LONG: Back", UI_COL_MUTED, 1);

    for (uint8_t i = 0U; i < UI_GAME_COUNT; i++) {
        int16_t ry = (int16_t)(34 + i * 30);
        bool sel = (i == cursor);
        ui_gfx_fill_rect(g, 10, ry, 300, 25, sel ? UI_COL_CARD_ALT : UI_COL_CARD);
        ui_gfx_draw_rect(g, 10, ry, 300, 25, sel ? UI_COL_ACCENT : UI_COL_BORDER);
        if (sel) {
            ui_gfx_fill_rect(g, 10, ry, 4, 25, UI_COL_ACCENT);
        }
        ui_gfx_draw_text(g, 20, ry + 8, s_game_names[i], sel ? UI_COL_FREQ : UI_COL_TEXT, 1);
        ui_gfx_draw_text_clipped(g, 128, ry + 8, 122, s_game_subtitles[i], UI_COL_MUTED, 1);
        char best_buf[20];
        uint32_t best = (gm != NULL) ? gm->best_score[i] : 0U;
        snprintf(best_buf, sizeof(best_buf), "HI:%lu", (unsigned long)best);
        ui_gfx_draw_text_clipped(g, 254, ry + 8, 52, best_buf, UI_COL_AMBER, 1);
    }

    ui_gfx_fill_rect(g, 0, 218, 320, 22, UI_COL_CARD);
    ui_gfx_hline(g, 0, 218, 320, UI_COL_BORDER);
    ui_gfx_draw_text(g, 10, 225, "TURN: Select  OK: Play  MODE: Back", UI_COL_MUTED, 1);
}
