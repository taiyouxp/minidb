#include <stdio.h>
#include <string.h>
#include "codec.h"
#include "slot.h"

 
// directory entry i: 4 bytes at H_SIZE + i*4 -> offset (u16), length (u16)
// offset == 0 means "deleted" (offset 0 is inside the header, so no record lives there) 
static uint16_t entry_off(const uint8_t *b, int i) { return get16(b + H_SIZE + i * SLOT_ENTRY); }
static uint16_t entry_len(const uint8_t *b, int i) { return get16(b + H_SIZE + i * SLOT_ENTRY + 2); }

static void entry_set(uint8_t *b, int i, uint16_t off, uint16_t len)
{
    put16(b + H_SIZE + i * SLOT_ENTRY, off);
    put16(b + H_SIZE + i * SLOT_ENTRY + 2, len);
}

// first deleted slot, or -1 
static int find_dead(const page *p)
{
    const uint8_t *b = (const uint8_t *) p;
    for (int i = 0; i < p->hdr.n_slots; i++)
        if (entry_off(b, i) == 0)
            return i;
    return -1;
}

int slot_free(const page *p)
{
    const uint8_t *b = (const uint8_t *)p;
    int dir_end = H_SIZE + p->hdr.n_slots * SLOT_ENTRY;
    int live = 0;
    for (int i = 0; i < p->hdr.n_slots; i++)
        if (entry_off(b, i) != 0)
            live += entry_len(b, i);

    int room = (PG_SIZE - dir_end) - live; // free bytes, counting holes left by deletes 
    if (find_dead(p) < 0)
        room -= SLOT_ENTRY; // a brand-new slot needs a directory entry too 
    return room > 0 ? room : 0;
}

void slot_compact(page *p)
{
    uint8_t *b = (uint8_t *)p;
    uint8_t copy[PG_SIZE];
    memcpy(copy, b, PG_SIZE);

    uint16_t end = PG_SIZE;
    for (int i = 0; i < p->hdr.n_slots; i++) {
        uint16_t off = entry_off(b, i), len = entry_len(b, i);
        if (off == 0)
            continue;
        end -= len;
        memcpy(b + end, copy + off, len); // records are read from the copy, so no overlap trouble */
        entry_set(b, i, end, len); // same slot number, new offset 
    }
    p->hdr.free_end = end;
}

int slot_insert(page *p, const uint8_t *rec, uint16_t len)
{
    if (!rec || len == 0 || len > SLOT_MAX_REC)
        return -1;
    if (len > slot_free(p))
        return -1; // not even after compaction 

    uint8_t *b = (uint8_t *)p;
    int slot   = find_dead(p); // reuse a deleted slot if there is one 
    int is_new = (slot < 0);
    int need   = len + (is_new ? SLOT_ENTRY : 0);
    int dir_end = H_SIZE + p->hdr.n_slots * SLOT_ENTRY;

    if (p->hdr.free_end - dir_end < need) // enough space overall, but scattered in holes
        slot_compact(p);

    if (is_new)
        slot = p->hdr.n_slots++;

    uint16_t off = (uint16_t)(p->hdr.free_end - len);
    memcpy(b + off, rec, len);
    p->hdr.free_end = off;
    entry_set(b, slot, off, len);
    return slot;
}

int slot_get(const page *p, int slot, const uint8_t **rec, uint16_t *len)
{
    const uint8_t *b = (const uint8_t *)p;
    if (slot < 0 || slot >= p->hdr.n_slots)
        return -1;

    uint16_t off = entry_off(b, slot), l = entry_len(b, slot);
    if (off == 0)
        return -1; // deleted 
    if (off < H_SIZE + p->hdr.n_slots * SLOT_ENTRY || (int)off + l > PG_SIZE)
        return -1; // corrupt entry: never hand out a bad pointer

    *rec = b + off;
    *len = l;
    return 0;
}

int slot_delete(page *p, int slot)
{
    const uint8_t *rec;
    uint16_t len;
    if (slot_get(p, slot, &rec, &len) != 0)
        return -1;
    entry_set((uint8_t *)p, slot, 0, 0); // the entry stays, so other 
    // slot numbers keep their meaning
    return 0;
}

void slot_dump(const page *p)
{
    const uint8_t *b = (const uint8_t *)p;
    int dir_end = H_SIZE + p->hdr.n_slots * SLOT_ENTRY;
    printf("page %u: n_slots=%u free_end=%u  contiguous free=%d  insertable=%d\n",
           p->hdr.n_page, p->hdr.n_slots, p->hdr.free_end,
           (int)p->hdr.free_end - dir_end, slot_free(p));
    for (int i = 0; i < p->hdr.n_slots; i++) {
        if (entry_off(b, i) == 0)
            printf("  slot %2d: DELETED\n", i);
        else
            printf("  slot %2d: offset=%4u len=%4u\n", i, entry_off(b, i), entry_len(b, i));
    }
}
