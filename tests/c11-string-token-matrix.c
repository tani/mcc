#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

/* Each symbol index denotes a nonzero code unit. Include bytes above 127 and
   wide values outside the BMP, which string operations compare as values. */
static const unsigned char narrow[] = {1, 'a', 'b', ',', '/', 0x7f, 0x80, 0xff};
static const wchar_t wide[] = {1, L'a', L'b', L',', L'/', 0x7f, 0x3042, 0x1f600};
static const unsigned masks[] = {0, 1u << 3, (1u << 3) | (1u << 4), 0xff,
                                 1u << 6, (1u << 1) | (1u << 7), 0x55, 0xaa};
static uint32_t random_state = 0x917ba13du;

static unsigned random_value(void)
{
    random_state ^= random_state << 13;
    random_state ^= random_state >> 17;
    random_state ^= random_state << 5;
    return random_state;
}

static void delimiters(unsigned mask, char *bytes, wchar_t *words)
{
    size_t n = 0;
    for (unsigned i = 0; i < 8; ++i) {
        if (mask & (1u << i)) {
            bytes[n] = (char)narrow[i];
            words[n++] = wide[i];
        }
    }
    bytes[n] = 0;
    words[n] = 0;
}

static int contains(unsigned mask, unsigned symbol)
{
    return (mask & (1u << (symbol - 1))) != 0;
}

static int check_spans(const unsigned *symbols, size_t length, const char *bytes,
                       const wchar_t *words)
{
    for (size_t i = 0; i < sizeof masks / sizeof *masks; ++i) {
        char d[9]; wchar_t wd[9];
        delimiters(masks[i], d, wd);
        size_t in = 0, out = 0;
        while (in < length && contains(masks[i], symbols[in])) ++in;
        while (out < length && !contains(masks[i], symbols[out])) ++out;
        if (strspn(bytes, d) != in || strcspn(bytes, d) != out ||
            wcsspn(words, wd) != in || wcscspn(words, wd) != out ||
            strpbrk(bytes, d) != (out == length ? NULL : bytes + out) ||
            wcspbrk(words, wd) != (out == length ? NULL : words + out)) return 1;
    }
    return 0;
}

static int sign_of(int value)
{
    return (value > 0) - (value < 0);
}

static int check_search(const unsigned *input, size_t length, const char *bytes,
                        const wchar_t *words, unsigned sample)
{
    unsigned pattern[65];
    char bytes2[66]; wchar_t words2[66];
    size_t length2;
    if (sample % 3 == 0) {
        size_t start = length ? random_value() % (length + 1) : 0;
        length2 = length - start;
        for (size_t i = 0; i < length2; ++i) pattern[i] = input[start + i];
    } else {
        length2 = random_value() % 33;
        for (size_t i = 0; i < length2; ++i) pattern[i] = 1 + random_value() % 8;
    }
    for (size_t i = 0; i < length2; ++i) {
        bytes2[i] = (char)narrow[pattern[i] - 1];
        words2[i] = wide[pattern[i] - 1];
    }
    pattern[length2] = 0; bytes2[length2] = 0; words2[length2] = 0;
    size_t found = length + 1;
    for (size_t i = 0; i <= length; ++i) {
        size_t j = 0;
        while (j < length2 && i + j < length && input[i + j] == pattern[j]) ++j;
        if (j == length2) { found = i; break; }
    }
    if (strstr(bytes, bytes2) != (found > length ? NULL : bytes + found) ||
        wcsstr(words, words2) != (found > length ? NULL : words + found)) return 1;
    for (unsigned value = 0; value <= 8; ++value) {
        size_t first = length + 1, last = length + 1;
        for (size_t i = 0; i <= length; ++i) {
            if (input[i] == value) {
                if (first > length) first = i;
                last = i;
            }
        }
        int byte = value ? (int)narrow[value - 1] + 256 : 0;
        wchar_t word = value ? wide[value - 1] : 0;
        if (strchr(bytes, byte) != (first > length ? NULL : bytes + first) ||
            strrchr(bytes, byte) != (last > length ? NULL : bytes + last) ||
            wcschr(words, word) != (first > length ? NULL : words + first) ||
            wcsrchr(words, word) != (last > length ? NULL : words + last)) return 2;
    }
    for (int full = 0; full < 2; ++full) {
        size_t limit = full ? 65 : sample % 66;
        int byte_order = 0, word_order = 0;
        for (size_t i = 0; i < limit; ++i) {
            unsigned char a = i < length ? narrow[input[i] - 1] : 0;
            unsigned char b = i < length2 ? narrow[pattern[i] - 1] : 0;
            wchar_t wa = i < length ? wide[input[i] - 1] : 0;
            wchar_t wb = i < length2 ? wide[pattern[i] - 1] : 0;
            if (a != b || wa != wb) {
                byte_order = (a > b) - (a < b);
                word_order = (wa > wb) - (wa < wb);
                break;
            }
            if (!a) break;
        }
        int bytes_result = full ? strcmp(bytes, bytes2) : strncmp(bytes, bytes2, limit);
        int words_result = full ? wcscmp(words, words2) : wcsncmp(words, words2, limit);
        if (sign_of(bytes_result) != byte_order || sign_of(words_result) != word_order) return 3;
    }
    char transformed1[256], transformed2[256];
    wchar_t wide1[256], wide2[256];
    size_t n1 = strxfrm(transformed1, bytes, sizeof transformed1);
    size_t n2 = strxfrm(transformed2, bytes2, sizeof transformed2);
    size_t w1 = wcsxfrm(wide1, words, sizeof wide1 / sizeof *wide1);
    size_t w2 = wcsxfrm(wide2, words2, sizeof wide2 / sizeof *wide2);
    if (strxfrm(NULL, bytes, 0) != n1 || strxfrm(NULL, bytes2, 0) != n2 ||
        wcsxfrm(NULL, words, 0) != w1 || wcsxfrm(NULL, words2, 0) != w2) return 4;
    if (n1 < sizeof transformed1 && n2 < sizeof transformed2 &&
        (strlen(transformed1) != n1 || strlen(transformed2) != n2 ||
         sign_of(strcmp(transformed1, transformed2)) != sign_of(strcoll(bytes, bytes2)))) return 5;
    if (w1 < sizeof wide1 / sizeof *wide1 && w2 < sizeof wide2 / sizeof *wide2 &&
        (wcslen(wide1) != w1 || wcslen(wide2) != w2 ||
         sign_of(wcscmp(wide1, wide2)) != sign_of(wcscoll(words, words2)))) return 6;
    return 0;
}

/* This reference only operates on symbol numbers and has no dependency on
   the system token or span functions. */
static int model_next(unsigned *symbols, size_t length, size_t *cursor,
                      unsigned mask, size_t *begin, size_t *end)
{
    size_t p = *cursor;
    while (p < length && contains(mask, symbols[p])) ++p;
    if (p == length) { *cursor = p; return 0; }
    *begin = p;
    while (p < length && !contains(mask, symbols[p])) ++p;
    *end = p;
    if (p < length) symbols[p++] = 0;
    *cursor = p;
    return 1;
}

static int check_bytes(const unsigned *input, size_t length, unsigned seed)
{
    char text[66], delimiter[9]; wchar_t unused[9];
    unsigned model[65];
    for (size_t i = 0; i < length; ++i) { model[i] = input[i]; text[i] = (char)narrow[input[i] - 1]; }
    model[length] = 0; text[length] = 0; text[length + 1] = 0x5a;
    size_t cursor = 0;
    for (size_t step = 0; step <= length; ++step) {
        unsigned mask = masks[(seed + step * 3) % (sizeof masks / sizeof *masks)];
        size_t begin = 0, end = 0;
        int exists = model_next(model, length, &cursor, mask, &begin, &end);
        delimiters(mask, delimiter, unused);
        char *token = strtok(step ? NULL : text, delimiter);
        if ((!exists && token) || (exists && token != text + begin)) return 1;
        for (size_t i = 0; i < length; ++i)
            if ((unsigned char)text[i] != (model[i] ? narrow[model[i] - 1] : 0)) return 2;
        if (text[length] || text[length + 1] != 0x5a) return 3;
        if (!exists) return 0;
        if (text[end]) return 4;
    }
    return 5;
}

static int check_words(const unsigned *input, size_t length, unsigned seed)
{
    wchar_t text[2][66], *contexts[2] = {NULL, NULL};
    unsigned model[2][65];
    size_t cursor[2] = {0, 0}, step[2] = {0, 0};
    int active[2] = {1, 1};
    for (size_t i = 0; i < length; ++i) {
        model[0][i] = input[i]; model[1][i] = input[length - 1 - i];
        text[0][i] = wide[model[0][i] - 1]; text[1][i] = wide[model[1][i] - 1];
    }
    for (int i = 0; i < 2; ++i) { model[i][length] = 0; text[i][length] = 0; text[i][length + 1] = 0x55aa; }
    while (active[0] || active[1]) {
        for (int stream = 0; stream < 2; ++stream) {
            if (!active[stream]) continue;
            if (step[stream] > length) return 1;
            unsigned mask = masks[(seed + (unsigned)stream * 5 + step[stream] * 3) %
                                  (sizeof masks / sizeof *masks)];
            size_t begin = 0, end = 0;
            int exists = model_next(model[stream], length, &cursor[stream], mask, &begin, &end);
            char unused[9]; wchar_t delimiter[9];
            delimiters(mask, unused, delimiter);
            wchar_t *token = wcstok(step[stream] ? NULL : text[stream], delimiter, &contexts[stream]);
            if ((!exists && token) || (exists && token != text[stream] + begin)) return 2;
            for (size_t i = 0; i < length; ++i)
                if (text[stream][i] != (model[stream][i] ? wide[model[stream][i] - 1] : 0)) return 3;
            if (text[stream][length] || text[stream][length + 1] != 0x55aa) return 4;
            if (!exists) active[stream] = 0;
            else if (text[stream][end]) return 5;
            ++step[stream];
        }
    }
    return 0;
}

static int check_all_bytes(void)
{
    char *(*volatile first_fn)(const char *, int) = strchr;
    char *(*volatile last_fn)(const char *, int) = strrchr;
    void *(*volatile mem_fn)(const void *, int, size_t) = memchr;
    int (*volatile compare_fn)(const char *, const char *) = strcmp;
    int (*volatile memory_compare_fn)(const void *, const void *, size_t) = memcmp;
    for (unsigned value = 0; value < 256; ++value) {
        char text[] = {(char)value, (char)value, 0};
        for (int query = -256; query <= 511; ++query) {
            char converted = (char)query;
            char *first = NULL, *last = NULL;
            if (!value) {
                if (!converted) first = last = text;
            } else if (!converted) first = last = text + 2;
            else if (converted == text[0]) { first = text; last = text + 1; }
            void *memory = (unsigned char)query == (unsigned char)value ? text : NULL;
            if (first_fn(text, query) != first || last_fn(text, query) != last ||
                mem_fn(text, query, 2) != memory) {
                printf("byte %u query %d search failed\n", value, query);
                return 1;
            }
        }
        for (unsigned other = 0; other < 256; ++other) {
            char left[] = {(char)value, 0}, right[] = {(char)other, 0};
            int expected = (value > other) - (value < other);
            if (sign_of(compare_fn(left, right)) != expected ||
                sign_of(memory_compare_fn(left, right, 1)) != expected) {
                printf("byte %u versus %u comparison failed\n", value, other);
                return 2;
            }
        }
    }
    return 0;
}

int main(void)
{
    if (check_all_bytes()) return 2;
    for (unsigned sample = 0; sample < 6000; ++sample) {
        unsigned input[65]; char bytes[66]; wchar_t words[66];
        size_t length = sample % 65;
        for (size_t i = 0; i < length; ++i) {
            input[i] = 1 + random_value() % 8;
            bytes[i] = (char)narrow[input[i] - 1];
            words[i] = wide[input[i] - 1];
        }
        input[length] = 0; bytes[length] = 0; words[length] = 0;
        int a = check_spans(input, length, bytes, words);
        int b = check_bytes(input, length, sample);
        int c = check_words(input, length, sample);
        int d = check_search(input, length, bytes, words, sample);
        if (a || b || c || d) {
            printf("sample %u length %zu span %d strtok %d wcstok %d search %d\n", sample, length, a, b, c, d);
            return 1;
        }
    }
    return 0;
}
