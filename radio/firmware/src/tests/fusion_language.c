/* Check the full and shipped translations with the real reader, one build
 * linked with APP.BIN's base table and another with a card app's table. */
#include <stdio.h>
#include <stdlib.h>
#include "lib.h"
#include "lang.h"

#define MUST(test) do { if (!(test)) { \
    fprintf(stderr, "fusion_language: failed line %d: %s\n", __LINE__, #test); exit(1); } } while (0)

static unsigned read_table(const char *path, void *memory, unsigned bytes)
{
    FILE *f = fopen(path, "rb");
    struct lang_load ld;
    uint8_t chunk[257];
    MUST(f && !lang_active() && !lang_begin(&ld, memory, bytes));
    ld.only_zh = 1;
    for (;;) {
        unsigned n = (unsigned)fread(chunk, 1, sizeof chunk, f);
        if (!n)
            break;
        lang_feed(&ld, chunk, n);
    }
    MUST(feof(f) && !ferror(f));
    fclose(f);
    MUST(lang_end(&ld) > 0 && !ld.bad && ld.is_zh && !ld.has_kana);
    MUST(!!memory == !!lang_active());
    return ld.used;
}

int main(int argc, char **argv)
{
    MUST(argc == 3);
    const char **expected = calloc(lang_str_n, sizeof *expected);
    MUST(expected);
    unsigned full = read_table(argv[1], NULL, 0);
    void *first = malloc(LANG_MEM(full));
    MUST(first && full == read_table(argv[1], first, LANG_MEM(full)));
    for (unsigned i = 0; i < lang_str_n; ++i)
        expected[i] = lang_str(i);
    lang_forget();
    unsigned small = read_table(argv[2], NULL, 0);
    void *last = malloc(LANG_MEM(small));
    MUST(last && small == read_table(argv[2], last, LANG_MEM(small)));
    MUST(small < full && !strcmp(lang_str(STR_LANG_NAME), LANG_ZH_NAME));
    for (unsigned i = 0; i < lang_str_n; ++i)
        MUST(!strcmp(expected[i], lang_str(i)));
    lang_forget();
    MUST(!strcmp(lang_str(STR_LANG_NAME), "English"));
    printf("fusion_language: %u matching keys, text %u -> %u, index %u -> %u, heap saved %u bytes\n",
           lang_str_n-1, full, small, 4*lang_str_n, (unsigned)LANG_MEM(0),
           (unsigned)(4*lang_str_n + full - LANG_MEM(small)));
    free(first);
    free(last);
    free(expected);
    return 0;
}
