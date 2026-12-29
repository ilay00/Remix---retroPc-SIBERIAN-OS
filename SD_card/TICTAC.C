 
#include "TYPE.H"

void draw_board(char *b) {
    int y, x;
    char cell[2];
    cell[1] = 0;

    typeln("+---+---+---+");
    for (y = 0; y < 3; y++) {
        type("|");
        for (x = 0; x < 3; x++) {
            cell[0] = b[y * 3 + x];
            type(" ");
            type(cell);
            type(" |");
        }
        typeln("");
        typeln("+---+---+---+");
    }
}

int check_win(char *b) {
    int i;
    for (i = 0; i < 3; i++) {
        if (b[i * 3 + 0] == b[i * 3 + 1] && b[i * 3 + 1] == b[i * 3 + 2])
            return (int)b[i * 3 + 0];
        if (b[0 * 3 + i] == b[1 * 3 + i] && b[1 * 3 + i] == b[2 * 3 + i])
            return (int)b[0 * 3 + i];
    }
    if (b[0 * 3 + 0] == b[1 * 3 + 1] && b[1 * 3 + 1] == b[2 * 3 + 2])
        return (int)b[0 * 3 + 0];
    if (b[0 * 3 + 2] == b[1 * 3 + 1] && b[1 * 3 + 1] == b[2 * 3 + 0])
        return (int)b[0 * 3 + 2];

    return 0;
}

int app_main(api_t *api) {
    type_init(api);

    char board[9];
    int turn = 'X';
    int win = 0;
    int moves = 0;
    int i;

    for (i = 0; i < 9; i++) {
        board[i] = (char)('1' + i);
    }

    while (moves < 9) {
        if (moves % 2 == 0) turn = 'X';
        else turn = 'O';

        draw_board(board);
        type("PLAYER ");
        if (turn == 'X') type("X");
        else type("O");
        type(" (1-9): ");

        char ch = input_char();
        typeln("");

        if (ch < '1' || ch > '9') {
            typeln("PRESS 1..9!");
            continue;
        }

        int idx = ch - '1';
        if (board[idx] == 'X' || board[idx] == 'O') {
            typeln("CELL BUSY!");
            continue;
        }

        board[idx] = (char)turn;
        moves++;

        win = check_win(board);
        if (win != 0) break;
    }

    draw_board(board);
    if (win == 'X') typeln("WIN: PLAYER X!");
    else if (win == 'O') typeln("WIN: PLAYER O!");
    else typeln("DRAW!");

    return 0;
}
