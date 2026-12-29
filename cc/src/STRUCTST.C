#include "TYPE.H"

#define ARR_N 5
#define NAME_N 16

typedef struct {
    int x;
    int y;
} Vec2;

typedef struct {
    char name[NAME_N];
    int hp;
    int score;
    Vec2 pos;
} Player;

/* Передача структуры по значению и возврат структуры по значению */
Vec2 add_vec(Vec2 a, Vec2 b) {
    Vec2 r;
    r.x = a.x + b.x;
    r.y = a.y + b.y;
    return r;
}

/* Передача структуры по указателю */
void move_player(Player *p, Vec2 delta, int bonus) {
    p->pos = add_vec(p->pos, delta);
    p->score += bonus;
    if (p->hp > 0 && bonus > 0) {
        p->hp += 5;
        if (p->hp > 100) p->hp = 100;
    }
}

/* Проверка ленивого вычисления (short-circuit) */
static int side_calls = 0;
int bump_side(void) {
    side_calls++;
    return 1;
}

int app_main(api_t *api) {
    type_init(api);
    typeln("=== ARRAYS, PTRS, STRUCTS, LOGIC ===");

    /* 1. Массивы и указатели */
    int arr[ARR_N] = { 10, 20, 30, 40, 50 };
    int *ptr = arr;
    *(ptr + 2) = 99; /* arr[2] становится 99 */

    int sum = 0;
    for (int i = 0; i < ARR_N; i++) {
        sum += ptr[i];
    }
    type("Array sum (expect 219): "); type_intln(sum);

    /* 2. Структуры, вложенные структуры и указатели */
    Player hero;
    hero.name[0] = 'D'; hero.name[1] = '1'; hero.name[2] = '\0';
    hero.hp = 80;
    hero.score = 100;
    hero.pos.x = 3;
    hero.pos.y = 7;

    Vec2 step;
    step.x = 4;
    step.y = -2;

    move_player(&hero, step, 50);

    type("Hero: "); type(hero.name);
    type(" HP="); type_int(hero.hp);
    type(" Score="); type_int(hero.score);
    type(" Pos=("); type_int(hero.pos.x);
    type(","); type_int(hero.pos.y); typeln(")");

    /* 3. Логические операторы и short-circuit */
    side_calls = 0;
    int c1 = (0 && bump_side()); /* bump_side НЕ должен вызваться */
    int c2 = (1 || bump_side()); /* bump_side НЕ должен вызваться */
    int c3 = (1 && bump_side()); /* bump_side ДОЛЖЕН вызваться (1) */
    int c4 = (0 || bump_side()); /* bump_side ДОЛЖЕН вызваться (2) */

    type("Logic c1..c4: ");
    type_int(c1); type(" "); type_int(c2); type(" ");
    type_int(c3); type(" "); type_intln(c4);
    type("Short-circuit calls (expect 2): "); type_intln(side_calls);

    /* 4. Побитовые операторы */
    unsigned int flags = 0x05; /* 0101 */
    flags |= (1U << 3);        /* + 1000 -> 1101 (0x0D) */
    flags ^= 0x01;             /* ^ 0001 -> 1100 (0x0C) */
    type("Bitwise flags (expect 0x0C): 0x");
    type_hex(flags, 2); typeln("");

    if (sum == 219 && hero.hp == 85 && hero.pos.x == 7 && hero.pos.y == 5 && side_calls == 2 && flags == 0x0C) {
        typeln("ALL CHECKS PASSED!");
        return 0;
    }

    typeln("CHECK FAILED!");
    return 1;
}
