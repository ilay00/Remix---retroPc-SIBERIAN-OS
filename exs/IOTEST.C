 
#include "TYPE.H"

int app_main(api_t *api) {
    char name[IN_LINE_MAX];
    type_init(api);

    type("YOUR NAME: ");
    input_line(name, IN_LINE_MAX);

    type("ENTER NUMBER: ");
    long x = input_int();

    type("HELLO, "); typeln(name);
    type("DEC = "); type_intln(x);
    type("HEX = 0x"); type_hex((unsigned long)x, 8); typeln("");

    return 0;
}
