#include <pspkernel.h>
#include <pspdisplay.h>
#include <pspctrl.h>
#include <pspdebug.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

PSP_MODULE_INFO("StarDefender", 0, 1, 0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER);

#define W        480
#define H        272
#define BUF_W    512
#define FRAME_SZ (BUF_W * H * 4)
#define VRAM     0x04000000
#define VRAM_UC  0x44000000

#define RGB(r, g, b) (0xFF000000u | ((unsigned)(b) << 16) | ((unsigned)(g) << 8) | (unsigned)(r))

#define PW 24
#define PH 20
#define EW 20
#define EH 16
#define BOSS_W 80
#define BOSS_H 40

#define MAXB   24
#define MAXE   12
#define MAXEB  32
#define MAXI   4
#define MAXP   160
#define NSTARS 60

enum { ST_TITLE, ST_PLAY, ST_PAUSE, ST_OVER };

typedef struct { int x, y, vx, active; } Bullet;
typedef struct { int x, y, vx, vy, active; } EBullet;
typedef struct { int x, y, bx, t, hp, kind, cool, active; } Enemy;
typedef struct { int x, y, active; } Item;
typedef struct { int x, y, vx, vy, life, active; unsigned color; } Particle;
typedef struct { int x, y, speed; } Star;
typedef struct { int x, y, hp, maxhp, dir, cool, active; } Boss;

static Bullet   bullets[MAXB];
static EBullet  ebullets[MAXEB];
static Enemy    enemies[MAXE];
static Item     items[MAXI];
static Particle parts[MAXP];
static Star     stars[NSTARS];
static Boss     boss;

static int px, py, lives, score, best = 0, level, kills, weapon;
static int shoot_cd, invuln, spawn_t, state = ST_TITLE, tick, lvl_msg;
static int boss_done_level;
static int draw_off = 0;

/* ---------- callbacks do botao HOME ---------- */
static int exit_callback(int arg1, int arg2, void *common) {
    sceKernelExitGame();
    return 0;
}

static int callback_thread(SceSize args, void *argp) {
    int cbid = sceKernelCreateCallback("Exit Callback", exit_callback, NULL);
    sceKernelRegisterExitCallback(cbid);
    sceKernelSleepThreadCB();
    return 0;
}

static void setup_callbacks(void) {
    int thid = sceKernelCreateThread("update_thread", callback_thread, 0x11, 0xFA0, 0, 0);
    if (thid >= 0) sceKernelStartThread(thid, 0, 0);
}

/* ---------- desenho basico ---------- */
static void rect(int x, int y, int w, int h, unsigned color) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > W) w = W - x;
    if (y + h > H) h = H - y;
    if (w <= 0 || h <= 0) return;
    unsigned int *p = (unsigned int *)(VRAM_UC + draw_off) + y * BUF_W + x;
    for (int j = 0; j < h; j++) {
        for (int i = 0; i < w; i++) p[i] = color;
        p += BUF_W;
    }
}

static void swap_buffers(void) {
    sceDisplayWaitVblankStart();
    sceDisplaySetFrameBuf((void *)(VRAM + draw_off), BUF_W,
                          PSP_DISPLAY_PIXEL_FORMAT_8888, PSP_DISPLAY_SETBUF_NEXTFRAME);
    draw_off = draw_off ? 0 : FRAME_SZ;
    pspDebugScreenSetOffset(draw_off);
}

static void center_text(int row, const char *s, unsigned color) {
    int x = (68 - (int)strlen(s)) / 2;
    if (x < 0) x = 0;
    pspDebugScreenSetTextColor(color);
    pspDebugScreenSetXY(x, row);
    pspDebugScreenPrintf("%s", s);
}

/* ---------- utilidades ---------- */
static int overlap(int ax, int ay, int aw, int ah, int bx, int by, int bw, int bh) {
    return ax < bx + bw && ax + aw > bx && ay < by + bh && ay + ah > by;
}

static int tri(int t) {            /* onda triangular de -30 a 30 */
    int w = t % 120;
    if (w > 60) w = 120 - w;
    return w - 30;
}

static void explode(int x, int y, int n, unsigned color) {
    for (int i = 0; i < MAXP && n > 0; i++) {
        if (parts[i].active) continue;
        parts[i].active = 1;
        parts[i].x = x;
        parts[i].y = y;
        parts[i].vx = rand() % 9 - 4;
        parts[i].vy = rand() % 9 - 4;
        parts[i].life = 15 + rand() % 25;
        parts[i].color = (rand() % 3 == 0) ? RGB(255, 255, 255) : color;
        n--;
    }
}

static void add_bullet(int x, int y, int vx) {
    for (int i = 0; i < MAXB; i++) {
        if (bullets[i].active) continue;
        bullets[i].active = 1;
        bullets[i].x = x;
        bullets[i].y = y;
        bullets[i].vx = vx;
        return;
    }
}

static void add_ebullet(int x, int y, int vx, int vy) {
    for (int i = 0; i < MAXEB; i++) {
        if (ebullets[i].active) continue;
        ebullets[i].active = 1;
        ebullets[i].x = x;
        ebullets[i].y = y;
        ebullets[i].vx = vx;
        ebullets[i].vy = vy;
        return;
    }
}

static void fire(void) {
    if (weapon == 1) {
        add_bullet(px + 10, py, 0);
    } else if (weapon == 2) {
        add_bullet(px + 4, py, 0);
        add_bullet(px + 16, py, 0);
    } else {
        add_bullet(px + 10, py, 0);
        add_bullet(px + 2, py + 4, -1);
        add_bullet(px + 18, py + 4, 1);
    }
}

static void spawn_enemy(void) {
    for (int i = 0; i < MAXE; i++) {
        if (enemies[i].active) continue;
        enemies[i].active = 1;
        enemies[i].bx = 40 + rand() % (W - 100);
        enemies[i].x = enemies[i].bx;
        enemies[i].y = -EH;
        enemies[i].t = rand() % 120;
        enemies[i].kind = (level >= 2 && rand() % 3 == 0) ? 1 : 0;
        enemies[i].hp = enemies[i].kind ? 3 : 1;
        enemies[i].cool = 60 + rand() % 60;
        return;
    }
}

static void drop_item(int x, int y) {
    for (int i = 0; i < MAXI; i++) {
        if (items[i].active) continue;
        items[i].active = 1;
        items[i].x = x;
        items[i].y = y;
        return;
    }
}

static void add_score(int pts) {
    score += pts;
    if (score > best) best = score;
}

static void kill_enemy(Enemy *e) {
    e->active = 0;
    explode(e->x + 10, e->y + 8, 18, e->kind ? RGB(255, 80, 200) : RGB(255, 160, 0));
    add_score(e->kind ? 250 : 100);
    kills++;
    int newlevel = 1 + kills / 10;
    if (newlevel > level) {
        level = newlevel;
        lvl_msg = 120;
    }
    if (rand() % 100 < 14) drop_item(e->x + 4, e->y);
}

static void hit_player(void) {
    if (invuln > 0) return;
    lives--;
    explode(px + 12, py + 10, 35, RGB(255, 160, 0));
    invuln = 120;
    if (weapon > 1) weapon--;
    if (lives <= 0) {
        explode(px + 12, py + 10, 60, RGB(255, 80, 40));
        state = ST_OVER;
    }
}

/* ---------- estado do jogo ---------- */
static void init_stars(void) {
    for (int i = 0; i < NSTARS; i++) {
        stars[i].x = rand() % W;
        stars[i].y = rand() % H;
        stars[i].speed = 1 + rand() % 3;
    }
}

static void update_stars(void) {
    for (int i = 0; i < NSTARS; i++) {
        stars[i].y += stars[i].speed;
        if (stars[i].y >= H) {
            stars[i].y = 0;
            stars[i].x = rand() % W;
        }
    }
}

static void reset_game(void) {
    memset(bullets, 0, sizeof(bullets));
    memset(ebullets, 0, sizeof(ebullets));
    memset(enemies, 0, sizeof(enemies));
    memset(items, 0, sizeof(items));
    memset(parts, 0, sizeof(parts));
    memset(&boss, 0, sizeof(boss));
    px = W / 2 - PW / 2;
    py = H - 50;
    lives = 3;
    score = 0;
    level = 1;
    kills = 0;
    weapon = 1;
    shoot_cd = 0;
    invuln = 90;
    spawn_t = 30;
    lvl_msg = 90;
    boss_done_level = 0;
}

static void spawn_boss(void) {
    boss.active = 1;
    boss.x = W / 2 - BOSS_W / 2;
    boss.y = -BOSS_H;
    boss.maxhp = 40 + level * 10;
    boss.hp = boss.maxhp;
    boss.dir = 1;
    boss.cool = 60;
}

static void update_particles(void) {
    for (int i = 0; i < MAXP; i++) {
        if (!parts[i].active) continue;
        parts[i].x += parts[i].vx;
        parts[i].y += parts[i].vy;
        if (--parts[i].life <= 0) parts[i].active = 0;
    }
}

static void update_play(SceCtrlData *pad) {
    int mx = 0, my = 0;
    if (pad->Buttons & PSP_CTRL_LEFT)  mx = -1;
    if (pad->Buttons & PSP_CTRL_RIGHT) mx = 1;
    if (pad->Buttons & PSP_CTRL_UP)    my = -1;
    if (pad->Buttons & PSP_CTRL_DOWN)  my = 1;
    if (pad->Lx < 70) mx = -1; else if (pad->Lx > 186) mx = 1;
    if (pad->Ly < 70) my = -1; else if (pad->Ly > 186) my = 1;

    px += mx * 4;
    py += my * 4;
    if (px < 0) px = 0;
    if (px > W - PW) px = W - PW;
    if (py < 100) py = 100;
    if (py > H - PH - 4) py = H - PH - 4;

    if (invuln > 0) invuln--;
    if (shoot_cd > 0) shoot_cd--;
    if (lvl_msg > 0) lvl_msg--;
    if ((pad->Buttons & PSP_CTRL_CROSS) && shoot_cd == 0) {
        fire();
        shoot_cd = 8;
    }

    /* chefe a cada 5 niveis */
    if (level % 5 == 0 && boss_done_level != level && !boss.active) {
        spawn_boss();
    }

    /* inimigos normais (nao aparecem durante o chefe) */
    if (!boss.active) {
        if (--spawn_t <= 0) {
            spawn_t = 60 - level * 4;
            if (spawn_t < 18) spawn_t = 18;
            spawn_enemy();
        }
    }

    /* tiros do jogador */
    for (int i = 0; i < MAXB; i++) {
        Bullet *b = &bullets[i];
        if (!b->active) continue;
        b->y -= 8;
        b->x += b->vx * 2;
        if (b->y < -12 || b->x < -4 || b->x > W) b->active = 0;
    }

    /* inimigos */
    for (int i = 0; i < MAXE; i++) {
        Enemy *e = &enemies[i];
        if (!e->active) continue;
        e->t++;
        int sp = 1 + level / 4;
        if (sp > 3) sp = 3;
        e->y += e->kind ? 1 : sp;
        e->x = e->bx + tri(e->t) * (e->kind ? 15 : 30) / 30;
        if (e->y > H) { e->active = 0; continue; }
        if (e->kind) {
            if (--e->cool <= 0) {
                add_ebullet(e->x + 8, e->y + EH, 0, 3);
                e->cool = 90 - level * 5;
                if (e->cool < 40) e->cool = 40;
            }
        }
        if (invuln == 0 && overlap(e->x, e->y, EW, EH, px, py, PW, PH)) {
            e->active = 0;
            explode(e->x + 10, e->y + 8, 15, RGB(255, 160, 0));
            hit_player();
        }
    }

    /* chefe */
    if (boss.active) {
        if (boss.y < 20) boss.y += 1;
        boss.x += boss.dir * 2;
        if (boss.x < 10) boss.dir = 1;
        if (boss.x > W - BOSS_W - 10) boss.dir = -1;
        if (--boss.cool <= 0) {
            add_ebullet(boss.x + 10, boss.y + BOSS_H, -1, 3);
            add_ebullet(boss.x + BOSS_W / 2, boss.y + BOSS_H, 0, 4);
            add_ebullet(boss.x + BOSS_W - 14, boss.y + BOSS_H, 1, 3);
            boss.cool = 50;
        }
        if (invuln == 0 && overlap(boss.x, boss.y, BOSS_W, BOSS_H, px, py, PW, PH)) {
            hit_player();
        }
    }

    /* tiros do jogador acertando */
    for (int i = 0; i < MAXB; i++) {
        Bullet *b = &bullets[i];
        if (!b->active) continue;
        for (int j = 0; j < MAXE; j++) {
            Enemy *e = &enemies[j];
            if (!e->active) continue;
            if (overlap(b->x, b->y, 4, 10, e->x, e->y, EW, EH)) {
                b->active = 0;
                e->hp--;
                if (e->hp <= 0) kill_enemy(e);
                else explode(b->x, b->y, 4, RGB(255, 255, 120));
                break;
            }
        }
        if (b->active && boss.active &&
            overlap(b->x, b->y, 4, 10, boss.x, boss.y, BOSS_W, BOSS_H)) {
            b->active = 0;
            boss.hp--;
            explode(b->x, b->y, 3, RGB(255, 255, 120));
            if (boss.hp <= 0) {
                boss.active = 0;
                boss_done_level = level;
                explode(boss.x + BOSS_W / 2, boss.y + BOSS_H / 2, 100, RGB(255, 120, 0));
                add_score(2000);
                kills += 10;
                level = 1 + kills / 10;
                lvl_msg = 120;
                lives = lives < 5 ? lives + 1 : lives;
                drop_item(boss.x + BOSS_W / 2, boss.y + BOSS_H);
            }
        }
    }

    /* tiros inimigos */
    for (int i = 0; i < MAXEB; i++) {
        EBullet *b = &ebullets[i];
        if (!b->active) continue;
        b->x += b->vx;
        b->y += b->vy;
        if (b->y > H || b->x < -6 || b->x > W) { b->active = 0; continue; }
        if (overlap(b->x, b->y, 5, 5, px + 4, py + 2, PW - 8, PH - 4)) {
            b->active = 0;
            hit_player();
        }
    }

    /* itens */
    for (int i = 0; i < MAXI; i++) {
        Item *it = &items[i];
        if (!it->active) continue;
        it->y += 2;
        if (it->y > H) { it->active = 0; continue; }
        if (overlap(it->x, it->y, 12, 12, px, py, PW, PH)) {
            it->active = 0;
            if (weapon < 3) { weapon++; add_score(50); }
            else add_score(200);
        }
    }

    update_particles();
}

/* ---------- sprites ---------- */
static void draw_player(int x, int y) {
    rect(x + 10, y,      4,  4, RGB(255, 255, 255));
    rect(x + 8,  y + 4,  8,  8, RGB(80, 220, 255));
    rect(x + 4,  y + 10, 16, 6, RGB(40, 120, 255));
    rect(x,      y + 12, 6,  8, RGB(40, 80, 220));
    rect(x + 18, y + 12, 6,  8, RGB(40, 80, 220));
    rect(x + 10, y + 6,  4,  4, RGB(255, 255, 120));
    rect(x + 9,  y + 16, 6,  4 + (tick / 3) % 4, RGB(255, 150, 0));
}

static void draw_enemy(int x, int y, int kind) {
    unsigned c1 = kind ? RGB(200, 60, 200) : RGB(230, 50, 50);
    unsigned c2 = kind ? RGB(140, 30, 150) : RGB(160, 30, 30);
    rect(x + 4,  y,      12, 4, c1);
    rect(x,      y + 4,  20, 8, c2);
    rect(x + 3,  y + 12, 4,  4, c1);
    rect(x + 13, y + 12, 4,  4, c1);
    rect(x + 5,  y + 6,  3,  3, RGB(255, 255, 0));
    rect(x + 12, y + 6,  3,  3, RGB(255, 255, 0));
}

static void draw_boss(int x, int y) {
    rect(x + 20, y,      40, 8,  RGB(180, 180, 200));
    rect(x,      y + 8,  80, 16, RGB(120, 120, 160));
    rect(x + 10, y + 24, 60, 8,  RGB(90, 90, 130));
    rect(x + 4,  y + 32, 12, 8,  RGB(255, 80, 40));
    rect(x + 34, y + 32, 12, 8,  RGB(255, 80, 40));
    rect(x + 64, y + 32, 12, 8,  RGB(255, 80, 40));
    rect(x + 22, y + 12, 8,  6,  RGB(255, 255, 0));
    rect(x + 50, y + 12, 8,  6,  RGB(255, 255, 0));
}

static void draw_stars(void) {
    for (int i = 0; i < NSTARS; i++) {
        int v = 60 + stars[i].speed * 60;
        rect(stars[i].x, stars[i].y, stars[i].speed > 2 ? 2 : 1, stars[i].speed > 2 ? 2 : 1, RGB(v, v, v));
    }
}

static void draw_game(void) {
    char buf[64];

    rect(0, 0, W, H, RGB(4, 4, 24));
    draw_stars();

    for (int i = 0; i < MAXI; i++) {
        if (!items[i].active) continue;
        rect(items[i].x, items[i].y, 12, 12, RGB(0, 200, 60));
        rect(items[i].x + 2, items[i].y + 2, 8, 8, RGB(180, 255, 180));
    }
    for (int i = 0; i < MAXB; i++) {
        if (!bullets[i].active) continue;
        rect(bullets[i].x, bullets[i].y, 4, 10, RGB(255, 230, 60));
        rect(bullets[i].x + 1, bullets[i].y, 2, 10, RGB(255, 255, 255));
    }
    for (int i = 0; i < MAXE; i++) {
        if (enemies[i].active) draw_enemy(enemies[i].x, enemies[i].y, enemies[i].kind);
    }
    if (boss.active) {
        draw_boss(boss.x, boss.y);
        rect(100, 22 + 0, 280, 6, RGB(60, 0, 0));
        rect(100, 22, 280 * boss.hp / boss.maxhp, 6, RGB(255, 50, 50));
    }
    for (int i = 0; i < MAXEB; i++) {
        if (!ebullets[i].active) continue;
        rect(ebullets[i].x, ebullets[i].y, 5, 5, RGB(255, 100, 200));
    }
    if (state != ST_OVER && (invuln == 0 || (invuln / 4) % 2 == 0)) draw_player(px, py);
    for (int i = 0; i < MAXP; i++) {
        if (parts[i].active) rect(parts[i].x, parts[i].y, 2, 2, parts[i].color);
    }

    /* vidas */
    for (int i = 0; i < lives; i++) rect(W - 20 - i * 16, 4, 12, 10, RGB(80, 220, 255));

    pspDebugScreenSetTextColor(RGB(255, 255, 255));
    pspDebugScreenSetXY(1, 0);
    pspDebugScreenPrintf("PONTOS %06d  NIVEL %d  ARMA %d", score, level, weapon);
    pspDebugScreenSetXY(1, 33);
    pspDebugScreenPrintf("RECORDE %06d", best);

    if (lvl_msg > 0 && state == ST_PLAY) {
        snprintf(buf, sizeof(buf), "NIVEL %d", level);
        center_text(10, buf, RGB(255, 255, 0));
        if (level % 5 == 0 && boss.active) center_text(12, "CUIDADO: CHEFE!", RGB(255, 80, 80));
    }
}

int main(void) {
    SceCtrlData pad;
    unsigned int prev = 0;
    char buf[64];

    setup_callbacks();
    pspDebugScreenInit();
    pspDebugScreenEnableBackColor(0);
    pspDebugScreenSetOffset(draw_off);

    sceCtrlSetSamplingCycle(0);
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);

    srand((unsigned int)time(NULL));
    init_stars();
    reset_game();

    while (1) {
        sceCtrlPeekBufferPositive(&pad, 1);
        unsigned int pressed = pad.Buttons & ~prev;
        prev = pad.Buttons;
        tick++;
        update_stars();

        switch (state) {
        case ST_TITLE:
            if (pressed & (PSP_CTRL_START | PSP_CTRL_CROSS)) {
                reset_game();
                state = ST_PLAY;
            }
            break;
        case ST_PLAY:
            if (pressed & PSP_CTRL_START) state = ST_PAUSE;
            else update_play(&pad);
            break;
        case ST_PAUSE:
            if (pressed & PSP_CTRL_START) state = ST_PLAY;
            break;
        case ST_OVER:
            update_particles();
            if (pressed & PSP_CTRL_CROSS) {
                reset_game();
                state = ST_PLAY;
            }
            break;
        }

        if (state == ST_TITLE) {
            rect(0, 0, W, H, RGB(4, 4, 24));
            draw_stars();
            draw_player(W / 2 - PW / 2, 70 + tri(tick) / 6);
            center_text(11, "S T A R   D E F E N D E R", RGB(255, 230, 60));
            center_text(15, "Aperte X ou START para jogar", RGB(255, 255, 255));
            center_text(19, "Direcional / analogico: mover", RGB(180, 180, 180));
            center_text(20, "X: atirar   START: pausar", RGB(180, 180, 180));
            center_text(21, "Pegue os itens verdes para melhorar a arma", RGB(120, 255, 120));
            snprintf(buf, sizeof(buf), "RECORDE %06d", best);
            center_text(25, buf, RGB(255, 160, 0));
        } else {
            draw_game();
            if (state == ST_PAUSE) {
                center_text(15, "PAUSADO", RGB(255, 255, 0));
                center_text(17, "Aperte START para continuar", RGB(255, 255, 255));
            } else if (state == ST_OVER) {
                center_text(13, "FIM DE JOGO", RGB(255, 80, 80));
                snprintf(buf, sizeof(buf), "Pontos: %d", score);
                center_text(15, buf, RGB(255, 255, 255));
                center_text(17, "Aperte X para jogar de novo", RGB(255, 255, 255));
            }
        }

        swap_buffers();
    }

    return 0;
}
