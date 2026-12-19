// Функции для ASCII. Передавайте коды, например 48 означает цифру 0.
int isdigit(int c) {
    if (c < 48) {
        c = 0;
    } else {
        if (c > 57) {
            c = 0;
        } else {
            c = 1;
        }
    }
    return c;
}
int toupper(int c) {
    if (c >= 97) {
        if (c <= 122) {
            c = c - 32;
        }
    }
    return c;
}
int tolower(int c) {
    if (c >= 65) {
        if (c <= 90) {
            c = c + 32;
        }
    }
    return c;
}
int isspace(int c) {
    if (c == 32) {
        c = 9;
    }
    if (c < 9) {
        c = 0;
    } else {
        if (c > 13) {
            c = 0;
        } else {
            c = 1;
        }
    }
    return c;
}
