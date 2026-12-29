STARSHOT v2: boss rock, bonuses (shield/triple/life), level 2.
1. Send sprites:  sibsend.py auto STSHIP.SPR STFLAME.SPR STROCK.SPR STROCKS.SPR STBUL.SPR STBOOM.SPR STBOSS.SPR STBONUS.SPR STPLAN.SPR STSHLD.SPR
2. Put apps/starshot.c into your apps folder (Makefile PROGS: starshot.bin), build, upload, run STARSHOT.
3. Rebuild sprites from your PNGs: python3 tools/mkstar.py SRC_DIR OUT_DIR   (needs pillow)
