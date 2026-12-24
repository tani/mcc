#include <stddef.h>

static int storage[12];
static int fetch_calls, other_fetch_calls, row_storage[3];

static int (*fetch_row(void))[3]
{
    ++fetch_calls;
    return &row_storage;
}

static int (*other_row(void))[3]
{
    ++other_fetch_calls;
    return &row_storage;
}

static int function_pointer_parameter(int n, int (*(*f)(void))[n++])
{
    int previous_calls = fetch_calls;
    if (n != 4) return 1;
    n = 9;
    if (sizeof *f() != 3 * sizeof(int) || n != 9 || fetch_calls != previous_calls + 1) return 2;
    fetch_calls = previous_calls;
    return 0;
}

static int function_pointer_bounds(void)
{
    int n = 3;
    int previous_calls = fetch_calls;
    typedef int (*(*Function)(void))[n++];
    if (n != 4) return 1;
    Function first = fetch_row, second = fetch_row;
    n = 9;
    if (sizeof *first() != 3 * sizeof(int) || sizeof *second() != 3 * sizeof(int) ||
        n != 9 || fetch_calls != previous_calls + 2) return 2;
    int m = 2;
    int (*(*direct)(void))[++m] = fetch_row;
    if (m != 3) return 3;
    m = 7;
    if (sizeof *direct() != 3 * sizeof(int) || m != 7 || fetch_calls != previous_calls + 3) return 4;
    fetch_calls = previous_calls;
    return 0;
}

static int sizeof_function_result(void)
{
    int n = 3, choose = 0;
    int (*(*variable)(void))[n] = fetch_row;
    int (*(*other)(void))[n] = other_row;
    int (*(*fixed)(void))[3] = fetch_row;
    if (sizeof *fixed() != 3 * sizeof(int) || fetch_calls) return 1;
    if (sizeof *variable() != 3 * sizeof(int) || fetch_calls != 1) return 2;
    if (sizeof *(choose++ ? variable() : other()) != 3 * sizeof(int) ||
        choose != 1 || fetch_calls != 1 || other_fetch_calls != 1) return 3;
    if (sizeof *(choose++ ? variable() : other()) != 3 * sizeof(int) ||
        choose != 2 || fetch_calls != 2 || other_fetch_calls != 1) return 4;
    return 0;
}

static size_t static_pointer(int n)
{
    static int (*p)[++n] = &storage;
    return sizeof *p;
}

static int rows(int r, int c, int a[r][c])
{
    size_t width = sizeof *a;
    int (*p)[c] = a;
    ++c;
    if (sizeof *p != width) return 1;
    if (sizeof *(p++) != width || p != a + 1) return 2;
    return p[0][1] != 8;
}

static int old_rows(n, a) short n; int a[][n];
{
    return sizeof *a != (size_t)n * sizeof(int) || a[1][1] != 8;
}

static int bound_calls;

static int dimension(int n)
{
    ++bound_calls;
    return n;
}

static int incremented_bound(int n, int a[][dimension(n)])
{
    if (bound_calls != 1 || sizeof *a != 3 * sizeof(int)) return 1;
    n = 6;
    return sizeof *a != 3 * sizeof(int) || bound_calls != 1 || n != 6 || a[1][1] != 8;
}

static int outer_calls;
static int outer_dimension(void) { ++outer_calls; return 2; }
static int outer_parameter(int a[outer_dimension()]);
static int outer_parameter(int a[outer_dimension()])
{
    return outer_calls != 1 || a[0] != 4 || a[1] != 5;
}

static int row_calls, column_calls;
static int row_count(void) { ++row_calls; return 2; }
static int column_count(void) { ++column_calls; return 3; }

static int multidimensional_bounds(void)
{
    typedef int Matrix[row_count()][column_count()];
    if (row_calls != 1 || column_calls != 1) return 1;
    Matrix first, second;
    if (row_calls != 1 || column_calls != 1 || sizeof first != 6 * sizeof(int) ||
        sizeof first[0] != 3 * sizeof(int) || sizeof second != sizeof first) return 2;
    int (*pointer)[row_count()][column_count()] = &first;
    if (row_calls != 2 || column_calls != 2 || sizeof *pointer != 6 * sizeof(int) ||
        sizeof (*pointer)[0] != 3 * sizeof(int)) return 3;
    size_t fresh = sizeof(int[row_count()][column_count()]);
    if (row_calls != 3 || column_calls != 3 || fresh != 6 * sizeof(int)) return 4;
    first[1][2] = 17;
    return (*pointer)[1][2] != 17 || row_calls != 3 || column_calls != 3;
}

/* VLA typedefs and pointers keep all three declared dimensions. */
static int three_dimensional_bounds(int rows, int cols, int depth)
{
    int r = rows, c = cols, d = depth;
    typedef int Plane[c][d];
    int array[r][c][d];
    Plane *plane_pointer = array;
    int (*row_pointer)[d] = array[0];
    size_t plane = (size_t)cols * (size_t)depth * sizeof(int);
    size_t row = (size_t)depth * sizeof(int);
    for (int i = 0; i < rows; ++i)
        for (int j = 0; j < cols; ++j)
            for (int k = 0; k < depth; ++k)
                array[i][j][k] = 100 * i + 10 * j + k;
    r += 2; c += 2; d += 2;
    if (sizeof array != (size_t)rows * plane || sizeof *plane_pointer != plane ||
        sizeof *row_pointer != row) return 1;
    if ((unsigned char *)(plane_pointer + rows) !=
        (unsigned char *)&array + (size_t)rows * plane) return 2;
    if ((plane_pointer + rows) - plane_pointer != rows ||
        (row_pointer + cols) - row_pointer != cols) return 3;
    if (plane_pointer[rows - 1][cols - 1][depth - 1] !=
        100 * (rows - 1) + 10 * (cols - 1) + depth - 1) return 4;
    return row_pointer[cols - 1][depth - 1] != 10 * (cols - 1) + depth - 1;
}

static int recursive_array(int n);
static int recursive_parameter(int n, int (*array)[dimension(n)])
{
    if (sizeof *array != (size_t)n * sizeof(int)) return 1;
    (*array)[0] = n;
    if (n > 1 && recursive_array(n - 1)) return 2;
    return sizeof *array != (size_t)n * sizeof(int) || (*array)[0] != n;
}

static int recursive_array(int n)
{
    int array[n];
    return recursive_parameter(n, &array);
}
static int jump_scopes(void)
{
    int n = 1, total = 0;
again:
    {
        int values[n++];
        size_t count = sizeof values / sizeof *values;
        values[0] = (int)count;
        values[count - 1] = (int)count * 2;
        total += values[count - 1];
        if (n <= 5) goto again;
    }
    for (int i = 1; i <= 5; ++i) {
        int outer[i];
        outer[0] = i;
        if (i == 2) continue;
        {
            int inner[i + 1];
            inner[i] = outer[0] * 3;
            total += inner[i];
            if (i == 4) break;
        }
    }
    return total != 54 || n != 6;
}

/* Repeated jumps must release the storage of every exited VLA scope. */
static int repeated_scopes(void)
{
    int n = 1024, count = 0;
again:
    {
        int outer[n];
        outer[0] = count;
        {
            int inner[n];
            inner[n - 1] = count + 7;
            if (inner[n - 1] != count + 7 || outer[0] != count) return 1;
            if (count & 1) goto next;
        }
next:
        if (++count < 4096) goto again;
    }
    for (int i = 0; i < 4096; ++i) {
        int values[n];
        values[n - 1] = i;
        if (values[n - 1] != i) return 2;
        if (i & 1) continue;
        {
            int inner[n];
            inner[0] = i + 1;
            if (inner[0] != i + 1) return 3;
        }
    }
    return count != 4096;
}

/* Exiting an inner VLA scope must leave an enclosing VLA alive, while a
   subsequent backward jump leaves both the enclosing and later scopes. */
static int preserve_outer_scope(void)
{
    int n = 1024, count = 0;
again:
    {
        _Alignas(64) int outer[n];
        outer[0] = count;
        outer[n - 1] = ~count;
        {
            volatile int inner[n];
            inner[0] = count + 1;
            inner[n - 1] = count + 2;
            if (inner[0] != count + 1 || inner[n - 1] != count + 2) return 1;
            if (count & 1) goto after_inner;
        }
after_inner:
        ;
        volatile int later[n];
        later[0] = count + 3;
        later[n - 1] = count + 4;
        if (later[0] != count + 3 || later[n - 1] != count + 4 ||
            outer[0] != count || outer[n - 1] != ~count ||
            sizeof outer != (size_t)n * sizeof(int)) return 2;
        if (++count < 2048) goto again;
    }
    return count != 2048;
}

static int switch_scopes(void)
{
    int n = 1024, total = 0;
    for (int i = 0; i < 4096; ++i) {
        switch (i % 3) {
        case 0: {
            volatile int values[n];
            values[0] = i;
            if (values[0] != i) return 1;
            total += 1;
            continue;
        }
        case 1: {
            volatile int values[n];
            values[n - 1] = i;
            if (values[n - 1] != i) return 2;
            total += 2;
            goto next;
        }
        default: {
            volatile int values[n];
            values[n / 2] = i;
            if (values[n / 2] != i) return 3;
            total += 4;
            break;
        }
        }
    next:
        total += 8;
    }
    return total != 31396;
}

int main(void)
{
    int n = 3;
    typedef int Row[n++];
    Row row;
    if (n != 4 || sizeof row != 3 * sizeof(int)) return 1;
    int (*p)[n++] = 0;
    if (n != 5 || sizeof *p != 4 * sizeof(int)) return 2;
    int table[2][3] = {{1, 2, 3}, {7, 8, 9}};
    if (rows(2, 3, table) || old_rows(3, table)) return 3;
    bound_calls = 0;
    if (incremented_bound(3, table)) return 9;
    int outer_array[] = {4, 5};
    if (outer_calls || outer_parameter(outer_array) || outer_calls != 1) return 11;
    bound_calls = 0;
    if (recursive_array(3) || bound_calls != 3) return 12;
    if (multidimensional_bounds()) return 13;
    if (function_pointer_bounds()) return 19;
    if (function_pointer_parameter(3, fetch_row)) return 20;
    for (int rows = 1; rows <= 3; ++rows)
        for (int cols = 1; cols <= 3; ++cols)
            for (int depth = 1; depth <= 3; ++depth)
                if (three_dimensional_bounds(rows, cols, depth)) return 17;
    if (sizeof_function_result()) return 15;
    if (switch_scopes()) return 16;
    int k = 2;
    size_t x = sizeof ((int (*)[k++])0)[0];
    if (k != 3 || x != 2 * sizeof(int)) return 4;
    if (static_pointer(2) != 3 * sizeof(int) || static_pointer(5) != 6 * sizeof(int)) return 5;
    int i = 0;
    int a[2][n];
    size_t s = sizeof a[i++];
    if (s != 5 * sizeof(int) || i != 1) return 6;
    s = sizeof(int[2][n++]);
    if (s != 10 * sizeof(int) || n != 6) return 7;
    s = sizeof(int[n++][2]);
    if (s != 12 * sizeof(int) || n != 7) return 8;
    if (jump_scopes()) return 10;
    if (preserve_outer_scope()) return 18;
    return repeated_scopes() ? 14 : 0;
}
