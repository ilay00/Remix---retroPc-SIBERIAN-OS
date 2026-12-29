 
#include "TYPE.H"

#define W 10
#define H 8

void set_row(char *m, int y, const char *row) {
    int x;
    for (x = 0; x < W; x++) {
        m[y * W + x] = row[x];
    }
}

void draw_map(char *m) {
    int y, x;
    char s[2];
    s[1] = 0;

    for (y = 0; y < H; y++) {
        for (x = 0; x < W; x++) {
            s[0] = m[y * W + x];
            type(s);
            type(" ");
        }
        typeln("");
    }
}

int solve_wave(char *m, int *w, int sx, int sy, int ex, int ey) {
    int i, x, y, step, changed;

    for (i = 0; i < W * H; i++) {
        w[i] = -1;
    }
    w[sy * W + sx] = 0;

    /* 1. Распространяем волну от старта до финиша */
    for (step = 0; step < W * H; step++) {
        if (w[ey * W + ex] != -1) break;
        changed = 0;

        for (y = 0; y < H; y++) {
            for (x = 0; x < W; x++) {
                if (w[y * W + x] == step) {
                    /* Вверх */
                    if (y > 0 && m[(y - 1) * W + x] != '#' && w[(y - 1) * W + x] == -1) {
                        w[(y - 1) * W + x] = step + 1;
                        changed = 1;
                    }
                    /* Вниз */
                    if (y < H - 1 && m[(y + 1) * W + x] != '#' && w[(y + 1) * W + x] == -1) {
                        w[(y + 1) * W + x] = step + 1;
                        changed = 1;
                    }
                    /* Влево */
                    if (x > 0 && m[y * W + (x - 1)] != '#' && w[y * W + (x - 1)] == -1) {
                        w[y * W + (x - 1)] = step + 1;
                        changed = 1;
                    }
                    /* Вправо */
                    if (x < W - 1 && m[y * W + (x + 1)] != '#' && w[y * W + (x + 1)] == -1) {
                        w[y * W + (x + 1)] = step + 1;
                        changed = 1;
                    }
                }
            }
        }
        if (changed == 0) break;
    }

    int total = w[ey * W + ex];
    if (total == -1) return -1; /* Путь заблокирован стенами */

    /* 2. Восстанавливаем кратчайший путь от E к S */
    int cx = ex;
    int cy = ey;
    int cur = total;

    while (cur > 1) {
        if (cy > 0 && w[(cy - 1) * W + cx] == cur - 1) {
            cy--;
        } else if (cy < H - 1 && w[(cy + 1) * W + cx] == cur - 1) {
            cy++;
        } else if (cx > 0 && w[cy * W + (cx - 1)] == cur - 1) {
            cx--;
        } else if (cx < W - 1 && w[cy * W + (cx + 1)] == cur - 1) {
            cx++;
        }
        m[cy * W + cx] = '*';
        cur--;
    }

    return total;
}

int app_main(api_t *api) {
    type_init(api);

    char map[80];
    int wave[80];

    set_row(map, 0, "##########");
    set_row(map, 1, "#S..#....#");
    set_row(map, 2, "#.#.#.##.#");
    set_row(map, 3, "#.#...#..#");
    set_row(map, 4, "#.#####..#");
    set_row(map, 5, "#.....#.##");
    set_row(map, 6, "#.###...E#");
    set_row(map, 7, "##########");

    typeln("=== LABYRINTH ===");
    draw_map(map);

    int steps = solve_wave(map, wave, 1, 1, 8, 6);

    typeln("=== SHORTEST PATH ===");
    if (steps > 0) {
        draw_map(map);
        type("STEPS: ");
        type_intln(steps);
    } else {
        typeln("NO PATH!");
    }

    return 0;
}
