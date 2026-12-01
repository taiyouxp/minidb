//  (NEW) file to handle 'slot' abstraction:
//      A row's address is no longer a position, it is a slot number in that director
//      This is where VARCHAR, CHAR and NULL live.

#ifndef ROW_H
#define ROW_H

#include <stdbool.h>
#include <stdint.h>

#define ROW_MAX_COLS 32

typedef enum { COL_INT, COL_CHAR, COL_VARCHAR } col_type;

typedef struct column {
    col_type type;
    uint16_t n; // CHAR(n) / VARCHAR(n): maximum characters. unused for INT 
} column;

typedef struct schema {
    int    n_cols;
    column cols[ROW_MAX_COLS];
} schema;

// one cell. is_null wins over everything else
typedef struct value {
    bool        is_null;
    uint32_t    num; // INT 
    const char *str; // CHAR / VARCHAR (not NUL-terminated; points into the buffer given to row_decode) 
    uint16_t    len; // number of chars in str 
} value;

/*  row format (what goes inside one slot):
 *    null bitmap: (n_cols+7)/8 bytes, bit i = 1 -> column i is NULL
 *    then, for each column that is NOT null, in order:
 *        INT        4 bytes, little-endian
 *        CHAR(n)    n bytes, padded with 0 on the right
 *        VARCHAR(n) 2-byte length + that many bytes 
 *    a NULL column costs nothing but its bit.
*/
int row_encode(const schema *s, const value *v, uint8_t *out, uint16_t cap); // bytes written, or -1 
int row_decode(const schema *s, const uint8_t *in, uint16_t len, value *v); // 0 ok, -1 

#endif
