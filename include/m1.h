// m1 aka 'page' 
#ifndef M1_H
#define M1_H

#include <sys/stat.h>
#include <sys/types.h>

#include <stdint.h>
#include <unistd.h>
#include <stdio.h>

#define PG_SIZE 4096
#define H_SIZE 16 // header size
#define SLOT_ENTRY 4 // one slot-directory entry: offset (2 bytes) + length (2 bytes)
// #define SLOT_SIZE 8

// #define R_QNT ((PG_SIZE - H_SIZE) / SLOT_SIZE) // registers that fills an entire page

// old header
/* 
typedef struct __attribute__((packed)) header {
    uint16_t n_slots; // bytes 0-1
    uint16_t reg_size; // bytes 2-3
    uint32_t n_page; // bytes 4-7
    uint64_t reserved;// bytes 8-15
} header;
*/

// new header
/*
 *     byte 0                                              byte 4095
 *      [header 16][slot 0][slot 1] ... --> free <-- ... [rec 1][rec 0]
 *             slot directory grows right      records grow left
*/

typedef struct __attribute__((packed)) header {
    uint16_t n_slots; // bytes 0-1 entries in the slot directory (live AND deleted)
    uint16_t free_end; // bytes 2-3 where the record area starts (was reg_size). 0 = page never initialised
    uint32_t n_page; // bytes 4-7 this page's own number
    uint64_t reserved; // bytes 8-15
} header;

// there are no more predetermined register size
/* 
typedef struct __attribute__((packed)) reg {
    uint32_t id; // 4 bytes
    char data[4]; // 4 bytes
} reg;
*/

 typedef struct page {
    header hdr;
    uint8_t body[PG_SIZE - H_SIZE]; // slot directory + free space + records (slot.c)
    // reg registers[R_QNT]; // 510 registers (510 slots)
} page;

_Static_assert(sizeof(header) == H_SIZE, "header must be 16 bytes");
_Static_assert(sizeof(page) == PG_SIZE, "page must be 4096 bytes");
// _Static_assert(sizeof(reg) == SLOT_SIZE, "register must be 8 bytes");

off_t offset_desloc(int n_pg, int n_slot); // file position of directory entry n_slot of page n_pg
int write_pg(int n_pg, const page *p, FILE *f);
int read_pg(int n_pg, page *p, FILE *f);

void page_init(page *p, int n_pg);

/* 
void serialise(const reg *r, uint8_t out[SLOT_SIZE]);
void deserialise(const uint8_t in[SLOT_SIZE], reg *r);
int  insert(int n_pg, page *p, FILE *f, const reg *r);  // slot used, or -1 
*/

#endif