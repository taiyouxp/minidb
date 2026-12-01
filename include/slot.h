// (NEW) its a helper file to handle the 'slot' abstraction:
//      knows pages and bytes but has no idea what a column is.
//      Works on one page in memory
#ifndef SLOT_H
#define SLOT_H

#include <stdint.h>
#include "m1.h"

// biggest record an empty page can hold (one directory entry is needed too)
#define SLOT_MAX_REC (PG_SIZE - H_SIZE - SLOT_ENTRY)

// all of these work on ONE page in memory. they know nothing about files or the cache 
int slot_insert(page *p, const uint8_t *rec, uint16_t len); // slot number, or -1 if it does not fit 
int slot_get(const page *p, int slot, const uint8_t **rec, uint16_t *len); // 0 ok, -1 out of range / deleted 
int slot_delete(page *p, int slot); // 0 ok, -1 
int slot_free(const page *p); // size of the biggest record slot_insert would accept right now 
void slot_compact(page *p); // pushes all live records to the end of the page; slot numbers do not change 
void slot_dump(const page *p); // debug: prints the header and the slot directory

#endif
