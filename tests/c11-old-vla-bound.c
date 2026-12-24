/* A variably modified parameter type retains its evaluated bound. */
static int old_bound(n, values)
int n;
int (*values)[n];
{
    n = 1;
    return values[1][2];
}

int main(void)
{
    int values[2][3] = {{1, 2, 3}, {4, 5, 6}};
    int (*indirect)() = old_bound;
    return old_bound(3, values) != 6 || indirect(3, values) != 6;
}
