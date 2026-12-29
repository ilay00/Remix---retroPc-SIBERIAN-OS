#include <stdio.h>
#include <string.h>
#include "sibc.h"
extern int app_main(api_t*, const char*);
static void cp(const char*s){fputs(s,stdout);} static void cc(char c){putchar(c);}
static int gk(void){return 0x1B;} static u32 tk(void){return 1;}
static i32 fl(const char*p,void*d,u32 m){const char*t="a\nb\nc\n"; memcpy(d,t,6); return 6;}
int main(){ api_t a; memset(&a,0,sizeof a); a.con_puts=cp; a.con_putc=cc; a.getkey=gk; a.ticks_ms=tk; a.fat_load=fl; return app_main(&a,""); }
