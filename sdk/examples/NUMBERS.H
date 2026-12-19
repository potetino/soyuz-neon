// Сравнение и ограничение целых чисел.
int smaller(int a, int b) {
    if (a > b) {
        a = b;
    }
    return a;
}
int larger(int a, int b) {
    if (a < b) {
        a = b;
    }
    return a;
}
int clip(int x, int lo, int hi) {
    x = larger(x, lo);
    return smaller(x, hi);
}
