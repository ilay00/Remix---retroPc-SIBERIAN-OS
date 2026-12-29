 
#include "TYPE.H"
#include "STR.H"

int app_main(api_t *api) {
    type_init(api);

    /* Массив названий треков */
    const char *tracks[5];
    tracks[0] = "Siberian OS Boot Theme";
    tracks[1] = "Allwinner D1 RISC-V Beat";
    tracks[2] = "ESP32 VGA Retro Wave";
    tracks[3] = "Top-Down Race Turbo";
    tracks[4] = "Bare Metal C Symphony";

    char query[32];
    char tmp_track[48];
    int i, found = 0;

    typeln("=== D1 JUKEBOX SEARCH ===");
    typeln("ENTER WORD TO SEARCH:");
    input_line(query, 32);

    /* Переводим запрос в ЗАГЛАВНЫЕ буквы через STR.H */
    my_strupr(query);

    typeln("RESULTS:");
    for (i = 0; i < 5; i++) {
        /* Копируем название в буфер и переводим в ЗАГЛАВНЫЕ для поиска */
        my_strcpy(tmp_track, tracks[i]);
        my_strupr(tmp_track);

        /* Ищем подстроку через my_strstr из STR.H */
        if (my_strstr(tmp_track, query) != 0) {
            type(" [");
            type_int(i + 1);
            type("] ");
            typeln(tracks[i]);
            found++;
        }
    }

    if (found == 0) {
        typeln("NOTHING FOUND!");
    }

    return 0;
}
