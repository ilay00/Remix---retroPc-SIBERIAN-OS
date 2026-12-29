#ifndef STR_H
#define STR_H

/* 1. Определяет длину строки */
static int my_strlen(const char *s) {
    int n = 0;
    while (s[n] != 0) {
        n++;
    }
    return n;
}

/* 2. Копирует одну строку в другую */
static char *my_strcpy(char *dst, const char *src) {
    int i = 0;
    while (src[i] != 0) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
    return dst;
}

/* 3. Соединяет две строки (дописывает src в конец dst) */
static char *my_strcat(char *dst, const char *src) {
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
static int my_strcmp(const char *a, const char *b) {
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
static char *my_strchr(char *s, int ch) {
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
static char *my_strstr(char *hay, const char *needle) {
    int i, j;
    if (needle[0] == 0) return hay;

    for (i = 0; hay[i] != 0; i++) {
        j = 0;
        while (needle[j] != 0 && hay[i + j] == needle[j]) {
            j++;
        }
        if (needle[j] == 0) {
            return hay + i;
        }
    }
    return 0;
}

/* 7. Переводит все латинские буквы строки в ЗАГЛАВНЫЕ (a..z -> A..Z) */
static char *my_strupr(char *s) {
    int i = 0;
    while (s[i] != 0) {
        if (s[i] >= 'a' && s[i] <= 'z') {
            s[i] = (char)(s[i] - 32);
        }
        i++;
    }
    return s;
}

/* 8. Переводит все латинские буквы строки в строчные (A..Z -> a..z) */
static char *my_strlwr(char *s) {
    int i = 0;
    while (s[i] != 0) {
        if (s[i] >= 'A' && s[i] <= 'Z') {
            s[i] = (char)(s[i] + 32);
        }
        i++;
    }
    return s;
}

/* 9. Разворачивает строку задом наперёд (на месте) */
static char *my_strrev(char *s) {
    int left = 0;
    int right = my_strlen(s) - 1;
    while (left < right) {
        char tmp = s[left];
        s[left] = s[right];
        s[right] = tmp;
        left++;
        right--;
    }
    return s;
}

#endif
