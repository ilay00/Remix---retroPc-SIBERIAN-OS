 
#include "TYPE.H"

/* Перевод строчных букв a..z в заглавные A..Z */
void to_upper(char *s) {
    int i = 0;
    while (s[i] != 0) {
        if (s[i] >= 'a' && s[i] <= 'z') {
            s[i] = (char)(s[i] - 32);
        }
        i++;
    }
}

/* Посимвольное сравнение двух строк (1 = равны, 0 = разные) */
int str_eq(const char *a, const char *b) {
    int i = 0;
    while (a[i] != 0 && b[i] != 0) {
        if (a[i] != b[i]) return 0;
        i++;
    }
    if (a[i] == 0 && b[i] == 0) return 1;
    return 0;
}

int app_main(api_t *api) {
    type_init(api);

    /* Массив из 3 строк (массив указателей на строки) */
    const char *words[3];
    words[0] = "KAMEN";
    words[1] = "NOZHNICY";
    words[2] = "BUMAGA";

    char user_word[16];
    int i;

    typeln("=== KAMEN - NOZHNICY - BUMAGA ===");
    typeln("SLOVA: KAMEN, NOZHNICY, BUMAGA");
    typeln("VVEDI SLOVO:");

    /* 1. Сначала ждём ввод игрока — заодно время нажатия сделает выбор бота честным случайным */
    input_line(user_word, 16);
    to_upper(user_word);

    /* 2. Ищем введённое слово в массиве строк */
    int player = -1;
    for (i = 0; i < 3; i++) {
        if (str_eq(user_word, words[i]) == 1) {
            player = i;
            break;
        }
    }

    if (player == -1) {
        typeln("OSHIBKA! NADO NAPISAT: KAMEN, NOZHNICY ILI BUMAGA");
        return 0;
    }

    /* 3. Компьютер выбирает случайное слово из массива (0, 1 или 2) */
    int bot = (int)(api->ticks_ms() % 3);

    type("KOMPYUTER ZAPOMNIL: ");
    typeln(words[bot]);

    type("TVOY VYBOR: ");
    typeln(words[player]);

    /* 4. Определяем победителя:
       0 (KAMEN) бьёт 1 (NOZHNICY)
       1 (NOZHNICY) бьёт 2 (BUMAGA)
       2 (BUMAGA) бьёт 0 (KAMEN) */
    if (player == bot) {
        typeln("NICHYA!");
    } else if ((player == 0 && bot == 1) ||
               (player == 1 && bot == 2) ||
               (player == 2 && bot == 0)) {
        typeln("TY POBEDIL!");
    } else {
        typeln("KOMPYUTER VYIGRAL!");
    }

    return 0;
}
