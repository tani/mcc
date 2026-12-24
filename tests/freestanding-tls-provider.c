_Thread_local int external_value = 41;
_Thread_local unsigned char external_zero[200];
_Alignas(4096) _Thread_local unsigned char external_aligned[3] = {17, 19, 23};
int check_external(int *value, unsigned char *zero)
{
    if (value != &external_value || zero != external_zero ||
        external_aligned[0] != 17 || external_aligned[1] != 19 ||
        external_aligned[2] != 23) return 1;
    ++external_value;
    external_zero[199] = 11;
    external_aligned[2] = 29;
    return 0;
}
