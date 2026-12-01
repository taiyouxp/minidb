/* topic: registers of variable size 
* tests: slotted page, VARCHAR, NULL, etc.    
* build and run: make bin/slotdir_test && ./bin/slotdir_test 
*/
 #include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "m2.h"
#include "row.h"
#include "slot.h"

#define CHECK(x) do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

// aluno(id INT, nome VARCHAR(40), curso CHAR(6), email VARCHAR(40))
static const schema S = { 4, { {COL_INT, 0}, {COL_VARCHAR, 40}, {COL_CHAR, 6}, {COL_VARCHAR, 40} } };

// 1. ROW: a row with a VARCHAR and a NULL becomes bytes and comes back identical
static void test_row(void)
{
    value in[4] = { {.num = 1}, {.str = "John", .len = 4}, {.str = "BCC", .len = 3}, {.is_null = true} };
    uint8_t buf[100];
    int n = row_encode(&S, in, buf, sizeof buf);
    CHECK(n == 17); // 1 bitmap + 4 id + (2 + 6) name + 6 curso. The NULL email costs nothing
    CHECK(buf[0] == 0x08); // bit 3 of the bitmap = column 3 is NULL 

    value out[4];
    CHECK(row_decode(&S, buf, (uint16_t)n, out) == 0);
    CHECK(out[0].num == 1);
    CHECK(out[1].len == 4 && memcmp(out[1].str, "John", 4) == 0);
    CHECK(out[3].is_null);

    char big[41];
    memset(big, 'x', sizeof big);
    value too_long[4] = { {.num = 1}, {.str = big, .len = 41}, {.is_null = true}, {.is_null = true} };
    CHECK(row_encode(&S, too_long, buf, sizeof buf) == -1); // 41 chars do not fit VARCHAR(40) */
    puts("1. row: VARCHAR and NULL round-trip, too-long text is refused... ok");
}

// 2. SLOT: rows of different sizes in one page; delete; the freed slot number is reused 
static void test_slots(void)
{
    page p;
    const uint8_t *r;
    uint16_t len;
    page_init(&p, 0);

    CHECK(slot_insert(&p, (const uint8_t *)"AAAA", 4) == 0); // slot 0 
    CHECK(slot_insert(&p, (const uint8_t *)"BBBBBBBBBB", 10) == 1); // slot 1: another size, no problem
    CHECK(slot_insert(&p, (const uint8_t *)"CC", 2) == 2); // slot 2 

    CHECK(slot_delete(&p, 1) == 0);
    CHECK(slot_get(&p, 1, &r, &len) == -1); // slot 1 is gone 
    CHECK(slot_get(&p, 2, &r, &len) == 0 && memcmp(r, "CC", 2) == 0); // slot 2 untouched, same number

    CHECK(slot_insert(&p, (const uint8_t *)"DDD", 3) == 1); // the freed slot 1 is reused 
    puts("2. slot: different sizes, delete, slot number reuse........ ok");
}

// 3. COMPACTION: free space scattered in holes is squeezed together, slot numbers do not change 
static void test_compaction(void)
{
    page p;
    uint8_t rec[100], big[150];
    int n = 0;
    page_init(&p, 0);

    for (;;n++) { // fill the page with rows of 100 bytes
        memset(rec, n + 1, sizeof rec);
        if (slot_insert(&p, rec, sizeof rec) != n)
            break;
    }
    for (int i = 0; i < n; i += 2) // delete every other row: holes everywhere 
        slot_delete(&p, i);

    memset(big, 0xEE, sizeof big);
    CHECK(slot_insert(&p, big, sizeof big) >= 0); // 150 bytes fit only because the holes get squeezed together

    for (int i = 1; i < n; i += 2) { // rows we never touched: same slot number, same bytes
        const uint8_t *r;
        uint16_t len;
        memset(rec, i + 1, sizeof rec);
        CHECK(slot_get(&p, i, &r, &len) == 0 && len == 100 && memcmp(r, rec, 100) == 0);
    }
    puts("3. compaction: a bigger row fits, survivors keep their slot... ok");
}

// 4. CACHE + FILE: insert rows through the cache, close the file, reopen, read everything back
static void test_reopen(void)
{
    remove("m7.db");
    pager pg;
    cache c;
    CHECK(pager_open(&pg, "m7.db") == 0);
    CHECK(cache_init(&c, &pg, 3) == 0);
    CHECK(cache_alloc(&c) == 0); // page 0 

    for (int id = 1; id <= 50; id++) { // names of different lengths; every third student has no e-mail
        char name[41];
        int nlen = 5 + id % 30;
        memset(name, 'a', (size_t)nlen);
        name[nlen] = '\0';

        value v[4] = { {.num = (uint32_t)id}, {.str = name, .len = (uint16_t)nlen}, {.str = "BCC", .len = 3},
                       {.is_null = (id % 3 == 0), .str = "u@ufpa.br", .len = 9} };
        uint8_t buf[128];
        int n = row_encode(&S, v, buf, sizeof buf);
        CHECK(cache_insert(&c, 0, buf, (uint16_t)n) == id - 1); // slot numbers 0, 1, 2...
    }
    CHECK(cache_flush(&c) == 0);
    cache_destroy(&c);
    pager_close(&pg); // everything is on disk now

    CHECK(pager_open(&pg, "m7.db") == 0); // a brand new pager and cache: nothing in memory
    CHECK(cache_init(&c, &pg, 3) == 0);
    for (int id = 1; id <= 50; id++) {
        uint8_t buf[128];
        value v[4];
        int n = cache_get(&c, 0, id - 1, buf, sizeof buf);
        CHECK(n > 0 && row_decode(&S, buf, (uint16_t)n, v) == 0);
        CHECK(v[0].num == (uint32_t)id);
        CHECK(v[1].len == 5 + id % 30);
        CHECK(v[3].is_null == (id % 3 == 0));
    }
    puts("4. cache + file: 50 rows survive closing and reopening...... ok");

    page *p0 = cache_fix(&c, 0); // where to look with hexdump
    const uint8_t *r;
    uint16_t len;
    CHECK(p0 && slot_get(p0, 0, &r, &len) == 0);
    printf("   hexdump -C -n 32 m7.db       (header + first directory entries)\n"
           "   hexdump -C -s %ld -n %u m7.db    (row 1, in the file)\n", (long)(r - (const uint8_t *)p0), len);
    cache_unfix(&c, 0, false);
    cache_destroy(&c);
    pager_close(&pg);
}

int main(void)
{
    test_row();
    test_slots();
    test_compaction();
    test_reopen();
    puts("\nall M7 tests passed !!");
    return 0;
}