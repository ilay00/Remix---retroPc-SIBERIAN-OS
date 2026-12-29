#include "TYPE.H"

#define MAX_SCORES 3
#define NAME_LEN   12

typedef struct {
    char name[NAME_LEN];
    int  score;
    int  level;
} ScoreEntry;

void set_name(char *dst, const char *src) {
    int i = 0;
    while (src[i] && i + 1 < NAME_LEN) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

int app_main(api_t *api) {
    type_init(api);
    typeln("=== SD CARD FAT32 TEST ===");

    ScoreEntry saved[MAX_SCORES];
    set_name(saved[0].name, "DMKS");
    saved[0].score = 3700;
    saved[0].level = 4;

    set_name(saved[1].name, "CLAUDE");
    saved[1].score = 2950;
    saved[1].level = 3;

    set_name(saved[2].name, "GOOGLE");
    saved[2].score = 2500;
    saved[2].level = 3;

    /* 1. Сохраняем таблицу рекордов в SCORES.DAT */
    i32 rc = api->fat_save("SCORES.DAT", saved, sizeof(saved));
    type("fat_save SCORES.DAT rc = "); type_intln(rc);
    if (rc != 0) return 1;

    /* 2. Читаем каталог SD-карты через fat_dir */
    typeln("--- ROOT DIR ---");
    dirent_t ent;
    int idx = 0;
    int found = 0;
    while (api->fat_dir("", idx, &ent) == 0) {
        type("  ");
        type(ent.name);
        if (ent.isdir) {
            typeln(" <DIR>");
        } else {
            type("  ");
            type_int(ent.size);
            typeln(" B");
        }
        if (ent.name[0] == 'S' && ent.name[1] == 'C' && ent.name[2] == 'O') {
            found = 1;
        }
        idx++;
    }
    if (!found) {
        typeln("ERR: SCORES.DAT NOT IN DIR");
        return 2;
    }

    /* 3. Загружаем обратно из SCORES.DAT */
    ScoreEntry loaded[MAX_SCORES];
    i32 nread = api->fat_load("SCORES.DAT", loaded, sizeof(loaded));
    type("fat_load bytes = "); type_intln(nread);
    if (nread != (i32)sizeof(loaded)) return 3;

    typeln("--- HIGH SCORES ---");
    for (int i = 0; i < MAX_SCORES; i++) {
        type_int(i + 1);
        type(". ");
        type(loaded[i].name);
        type("  SCORE=");
        type_int(loaded[i].score);
        type("  LVL=");
        type_intln(loaded[i].level);
    }

    /* 4. Проверка fat_delete */
    api->fat_save("TMPDEL.TXT", "HELLO", 5);
    int drc = api->fat_delete("TMPDEL.TXT");
    type("fat_delete rc = "); type_intln(drc);
    char tmp[8];
    i32 after_del = api->fat_load("TMPDEL.TXT", tmp, sizeof(tmp));
    type("fat_load after delete (expect -3) = "); type_intln(after_del);

    if (loaded[0].score == 3700 && loaded[1].score == 2950 && drc == 0 && after_del == -3) {
        typeln("SD FAT32 ALL PASSED!");
        return 0;
    }
    return 4;
}
