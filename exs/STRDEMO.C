 #include "TYPE.H"

/* 1. Определяет длину строки */
int my_strlen(const char *s) {
    int n = 0;
    while (s[n] != 0) {
        n++;
    }
    return n;
}

/* 2. Копирует одну строку в другую */
char *my_strcpy(char *dst, const char *src) {
    int i = 0;
    while (src[i] != 0) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
    return dst;
}

/* 3. Соединяет две строки (дописывает src в конец dst) */
char *my_strcat(char *dst, const char *src) {
    int end = my_strlen(dst);
    int i = 0;
    while (src[i] != 0) {
        dst[end + i] = src[i];
        i++;
    }
    dst[end + i] = 0;
    return dst;
}

/* 4. Сравнивает две строки (0 = равны) */
int my_strcmp(const char *a, const char *b) {
    int i = 0;
    while (a[i] != 0 && b[i] != 0) {
        if (a[i] != b[i]) {
            return (int)a[i] - (int)b[i];
        }
        i++;
    }
    return (int)a[i] - (int)b[i];
}

/* 5. Ищет вхождение символа в строке (возвращает указатель или 0) */
char *my_strchr(char *s, int ch) {
    int i = 0;
    while (s[i] != 0) {
        if ((int)s[i] == ch) {
            return s + i;
        }
        i++;
    }
    return 0;
}

/* 6. Ищет вхождение подстроки needle в строке hay (возвращает указатель или 0) */
char *my_strstr(char *hay, const char *needle) {
    int i, j;
    if (needle[0] == 0) return hay;

    for (i = 0; hay[i] != 0; i++) {
        j = 0;
        while (needle[j] != 0 && hay[i + j] == needle[j]) {
            j++;
        }
        if (needle[j] == 0) {
            return hay + i; /* Нашли всю подстроку с позиции i! */
        }
    }
    return 0;
}

int app_main(api_t *api) {
    type_init(api);

    char buf[40];

    /* Проверка strcpy и strlen */
    my_strcpy(buf, "SIBERIAN");
    type("1. STRCPY: ");
    typeln(buf);

    type("2. STRLEN: ");
    type_intln(my_strlen(buf));

    /* Проверка strcat */
    my_strcat(buf, " OS D1");
    type("3. STRCAT: ");
    typeln(buf);

    /* Проверка strcmp */
    type("4. STRCMP (SAME): ");
    type_intln(my_strcmp("D1", "D1"));

    /* Проверка strchr */
    char *p_ch = my_strchr(buf, 'O');
    type("5. STRCHR ('O'): ");
    if (p_ch != 0) typeln(p_ch);
    else typeln("NOT FOUND");

    /* Проверка strstr */
    char *p_sub = my_strstr(buf, "OS");
    type("6. STRSTR (\"OS\"): ");
    if (p_sub != 0) typeln(p_sub);
    else typeln("NOT FOUND");

    return 0;
}

