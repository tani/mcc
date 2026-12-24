#include <stddef.h>

int main(void)
{
    int rows[2][3] = {{1, 2, 3}, {4, 5, 9}};
    int cubes[2][2][3] = {{{1, 2, 3}, {4, 5, 6}}, {{7, 8, 9}, {10, 11, 42}}};
    int n = 3, calls = 0;
    int (*first)[3] = (int (*)[n++]){(calls++, &rows[0])};
    if (n != 4 || calls != 1 || (*first)[2] != 3) return 1;

    n = 3;
    int (*next)[3] = (int (*)[n++]){&rows[0]} + 1;
    if (n != 4 || (*next)[2] != 9) return 2;

    n = 3;
    int (**address)[3] = &(int (*)[n++]){&rows[0]};
    if (n != 4 || *address != &rows[0]) return 3;

    n = 3;
    if (((int (*)[n++]){&rows[0]} = &rows[1]) != &rows[1] || n != 4) return 4;

    n = 3; calls = 0;
    size_t width = sizeof *(int (*)[n++]){(calls++, &rows[0])};
    if (width != 3 * sizeof(int) || n != 4 || calls != 1) return 5;

    n = 3; calls = 0;
    int selected = _Generic((int (*)[n++]){(calls++, &rows[0])}, default: 7);
    if (selected != 7 || n != 3 || calls) return 6;

    int r = 2, c = 3;
    int (*cube)[2][3] = (int (*)[r++][c++]){&cubes[0]} + 1;
    if (r != 3 || c != 4 || (*cube)[1][2] != 42) return 7;

    n = 3;
    int (**array)[3] = (int (*[])[n++]){&rows[0], &rows[1]};
    if (n != 4 || (*array[0])[2] != 3 || (*array[1])[2] != 9) return 8;

    n = 3; calls = 0;
    size_t fixed = sizeof (int (*[])[n++]){(calls++, &rows[0]), (calls++, &rows[1])};
    /* A pointer's size does not depend on n, so C leaves n's evaluation
       unspecified here; the initializers themselves are not evaluated. */
    if (fixed != 2 * sizeof(int (*)[3]) || calls) return 9;

    n = 3; calls = 0;
    width = sizeof *((int (*[])[n++]){(calls++, &rows[0]), (calls++, &rows[1])})[0];
    if (width != 3 * sizeof(int) || n != 4 || calls != 2) return 10;

    calls = 0;
    for (int i = 0; i < 3; i++) {
        n = 3;
        int (*value)[3] = (int (*)[n++]){(calls++, &rows[i % 2])};
        if (n != 4 || value != &rows[i % 2]) return 11;
    }
    return calls != 3;
}
