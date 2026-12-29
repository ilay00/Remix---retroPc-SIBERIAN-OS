siberian_esp32/ - скетч ESP32 (оба файла) - исправлены чёрные тайлы и спрайты после включения; перепрошить.
payload/main.c  - COLOR LIST (и COLOR = LIST); положить поверх payload/main.c, cd payload && make, payload.bin на карту как BOOT.BIN.
tools/          - png2bg.py (--solid-nonblank, --solid, --hazard -> NAME.AT8) и mkplat.py (рисует демо-уровень PLAT.png).
