#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hashtab.h"
#include "slot.h" // NEW: SLOT_MAX_REC (biggest row a page can hold)
#include "new_m4.h"

const char *tk_name(tk_type t)
{
    static const char *n[] = { 
        "WORD", "VAR", "NUMBER", 
        "STRING", "SYMBOL", "END", 
        "ERROR" };
    return n[t];
}

void tokenizer_init(void)
{
    const char *words[] = { 
        "CREATE", "TABLE", "INSERT", "INTO", "VALUES",
        "SELECT", "FROM", "WHERE", "INT", "CHAR",
        "VARCHAR", "NULL" // NEW: VARCHAR and NULL
    };
    
    for (size_t i = 0; i < sizeof words / sizeof *words; i++)
        install(words[i], "WORD");
}

token next_token(const char **src)
{
    token t = { TK_END, "" };
    const char *p = *src;

    while (isspace((unsigned char)*p)) p++;

    if (*p == '\0') { *src = p; return t; }

    if (strchr(";,()*=", *p)) 
    {
        t.type = TK_SYM;
        t.text[0] = *p++;
        t.text[1] = '\0';
    }
    else if (isalnum((unsigned char)*p) || *p == '_') 
    {
        const char *start = p;
        int n = 0, only_digits = 1;
        while (isalnum((unsigned char)*p) || *p == '_') {
            if (!isdigit((unsigned char)*p)) only_digits = 0;
            p++;
            n++;
        }
        if (n >= TK_MAX) 
        {
            t.type = TK_ERROR;
            strcpy(t.text, "token too long");
        } else {
            for (int i = 0; i < n; i++)
                t.text[i] = (char)toupper((unsigned char)start[i]);
            t.text[n] = '\0';

            if (only_digits)
                t.type = TK_NUM;
            else if (lookup(t.text))
                t.type = TK_WORD;
            else {
                t.type = TK_VAR;
                memcpy(t.text, start, (size_t)n);
            }
        }
    }
    else if (*p == '\'')
    {
        const char *start = ++p;
        while (*p && *p != '\'')
            p++;
        int n = (int)(p - start);

        if (*p != '\'') 
        {
            t.type = TK_ERROR;
            strcpy(t.text, "unterminated string");
        } 
        else if (n >= TK_MAX) 
        {
            p++;
            t.type = TK_ERROR;
            strcpy(t.text, "string too long");
        } 
        else 
        {
            memcpy(t.text, start, (size_t)n);
            t.text[n] = '\0';
            t.type = TK_STR;
            p++;
        }
    }
    else 
    {
        t.type = TK_ERROR;
        t.text[0] = *p++;
        t.text[1] = '\0';
    }

    *src = p;
    return t;
}

/*
 * PARSER
*/

static token cur;
static const char *pos;

static void advance(void) { cur = next_token(&pos); }

/* the commented-out `expect` of before, now without consuming the token,
   so every `goto fail` can say WHAT was wrong */
static int expect_type(tk_type t, const char *what)
{
    if (cur.type != t) {
        fprintf(stderr, "parse error: expected %s, got %s (%s)\n",
                what, tk_name(cur.type), cur.text);
        return -1;
    }
    return 0;
}
 
static int expect_sym(char c)
{
    if (cur.type != TK_SYM || cur.text[0] != c) {
        fprintf(stderr, "parse error: expected '%c', got %s (%s)\n",
                c, tk_name(cur.type), cur.text);
        return -1;
    }
    advance();
    return 0;
}

static int expect_word(const char *w)
{
    if (cur.type != TK_WORD || strcmp(cur.text, w) != 0) {
        fprintf(stderr, "parse error: expected %s, got %s (%s)\n",
                w, tk_name(cur.type), cur.text);
        return -1;
    }
    advance();
    return 0;
}

// NEW: grammar says comando := ( create | insert | select ) [ ; ] and then the command ends 
static int expect_end(void)
{
    if (cur.type == TK_SYM && cur.text[0] == ';')
        advance();
    if (cur.type != TK_END) {
        fprintf(stderr, "parse error: unexpected %s (%s) after the end of the command\n",
                tk_name(cur.type), cur.text);
        return -1;
    }
    return 0;
}

static int is_comma(void) { return cur.type == TK_SYM && cur.text[0] == ','; }

static ast_node *parse_create(void)
{
    ast_node *n = calloc(1, sizeof *n);
    n->type = AST_CREATE;
    column_def **tail = &n->columns;
    
    advance();
    if (expect_word("TABLE") < 0) goto fail;
    if (expect_type(TK_VAR, "a table name") < 0) goto fail;
    strcpy(n->table, cur.text);
    advance();
    if (expect_sym('(') < 0) goto fail;
    
    for (;;) { // coluna { , coluna }: after a comma ANOTHER column is required 
        if (expect_type(TK_VAR, "a column name") < 0) goto fail;
        column_def *col = calloc(1, sizeof *col);
        strcpy(col->name, cur.text);
        *tail = col; // linked first: ast_free cleans it up on any failure below 
        tail = &col->next;
        advance();
        
        if (cur.type != TK_WORD || (strcmp(cur.text, "INT") && strcmp(cur.text, "CHAR")
                                    && strcmp(cur.text, "VARCHAR"))) {
            fprintf(stderr, "parse error: type must be INT, CHAR(n) or VARCHAR(n)\n");
            goto fail;
        }
        strcpy(col->type, cur.text);
        advance();

        if (strcmp(col->type, "INT") != 0) { // NEW:  CHAR ( número )  /  VARCHAR ( número ) 
            if (expect_sym('(') < 0) goto fail;
            if (expect_type(TK_NUM, "a length") < 0) goto fail;
            unsigned long len = strtoul(cur.text, NULL, 10);
            if (len < 1 || len > 65535) {
                fprintf(stderr, "parse error: length must be between 1 and 65535\n");
                goto fail;
            }
            col->len = (int)len;
            advance();
            if (expect_sym(')') < 0) goto fail;
        }
        
        if (is_comma()) { advance(); continue; }
        break;
    }
    
    if (expect_sym(')') < 0) goto fail;
    if (expect_end() < 0) goto fail;
    return n;
    
    fail:
        ast_free(n);
        return NULL;
}

static ast_node *parse_insert(void)
{
    ast_node *n = calloc(1, sizeof *n);
    n->type = AST_INSERT;
    
    advance();
    if (expect_word("INTO") < 0) goto fail;
    if (expect_type(TK_VAR, "a table name") < 0) goto fail;
    strcpy(n->table, cur.text);
    advance();
    if (expect_word("VALUES") < 0) goto fail;
    if (expect_sym('(') < 0) goto fail;
    
    int cap = 4;
    n->values = malloc(cap * sizeof *n->values);
    for (;;) { // valor := número | texto | NULL
        ast_val v;
        if (cur.type == TK_NUM)
            v = (ast_val){ AV_NUM, strdup(cur.text) };
        else if (cur.type == TK_STR)
            v = (ast_val){ AV_STR, strdup(cur.text) };
        else if (cur.type == TK_WORD && strcmp(cur.text, "NULL") == 0)
            v = (ast_val){ AV_NULL, NULL };
        else {
            fprintf(stderr, "parse error: expected a number, a 'text' or NULL, got %s (%s)\n",
                    tk_name(cur.type), cur.text);
            goto fail;
        }
        if (n->n_values >= cap) {
            cap *= 2;
            n->values = realloc(n->values, cap * sizeof *n->values);
        }
        n->values[n->n_values++] = v;
        advance();
        
        if (is_comma()) { advance(); continue; }
        break;
    }
    
    if (expect_sym(')') < 0) goto fail;
    if (expect_end() < 0) goto fail;
    return n;
    
    fail:
        ast_free(n);
        return NULL;
}

static ast_node *parse_select(void)
{
    ast_node *n = calloc(1, sizeof *n);
    n->type = AST_SELECT;
    
    advance();
    
    if (cur.type == TK_SYM && cur.text[0] == '*') {
        n->select_all = 1;
        advance();
    } else {
        int cap = 4;
        n->columns_sel = malloc(cap * sizeof(char *));
        for (;;) {                              /* at least one column; none after a trailing comma */
            if (expect_type(TK_VAR, "a column name or *") < 0) goto fail;
            if (n->n_cols_sel >= cap) {
                cap *= 2;
                n->columns_sel = realloc(n->columns_sel, cap * sizeof(char *));
            }
            n->columns_sel[n->n_cols_sel++] = strdup(cur.text);
            advance();
            if (is_comma()) { advance(); continue; }
            break;
        }
    }
    
    if (expect_word("FROM") < 0) goto fail;
    if (expect_type(TK_VAR, "a table name") < 0) goto fail;
    strcpy(n->table, cur.text);
    advance();
    
    if (cur.type == TK_WORD && strcmp(cur.text, "WHERE") == 0) {
        advance();
        if (expect_type(TK_VAR, "a column name") < 0) goto fail;
        strcpy(n->where_col, cur.text);
        advance();
        if (expect_sym('=') < 0) goto fail;
        if (cur.type == TK_NUM)      n->where_kind = AV_NUM;
        else if (cur.type == TK_STR) n->where_kind = AV_STR;
        else {
            fprintf(stderr, "parse error: expected a number or a 'text' after =, got %s (%s)\n",
                    tk_name(cur.type), cur.text);
            goto fail;
        }
        strcpy(n->where_val, cur.text);
        n->has_where = 1;
        advance();
    }
    
    if (expect_end() < 0) goto fail;
    return n;
    
fail:
    ast_free(n);
    return NULL;
}

ast_node *parse(const char *sql)
{
    pos = sql;
    advance();
    
    if (cur.type == TK_WORD) {
        if (strcmp(cur.text, "CREATE") == 0) return parse_create();
        if (strcmp(cur.text, "INSERT") == 0) return parse_insert();
        if (strcmp(cur.text, "SELECT") == 0) return parse_select();
    }
    
    fprintf(stderr, "parse error: unknown statement\n");
    return NULL;
}

void ast_free(ast_node *n)
{
    if (!n) return;
    
    column_def *c = n->columns;
    while (c) {
        column_def *next = c->next;
        free(c);
        c = next;
    }
    
    for (int i = 0; i < n->n_values; i++)
        free(n->values[i].text); // CHANGED: values are ast_val now
    free(n->values);
    
    for (int i = 0; i < n->n_cols_sel; i++)
        free(n->columns_sel[i]);
    free(n->columns_sel);
    
    free(n);
}

/*
 * SEMANTIC ANALYSIS (catalog)
 *
 * The hashtable keeps the reserved WORDS. A table is more than a name (it has columns,
 * types, lengths), and a hashtable entry only holds a string, so tables live here.
 */

static table_def tables[MAX_TABLES];
static int n_tables;

const table_def *catalog_get(const char *name)
{
    for (int i = 0; i < n_tables; i++)
        if (strcmp(tables[i].name, name) == 0)
            return &tables[i];
    return NULL;
}

int catalog_col(const table_def *t, const char *col)
{
    for (int i = 0; i < t->n_cols; i++)
        if (strcmp(t->col_name[i], col) == 0)
            return i;
    return -1;
}

static int sem_create(ast_node *n)
{
    if (catalog_get(n->table)) {
        fprintf(stderr, "semantic error: table %s already exists\n", n->table);
        return -1;
    }
    if (n_tables >= MAX_TABLES) {
        fprintf(stderr, "semantic error: too many tables (max %d)\n", MAX_TABLES);
        return -1;
    }

    table_def *t = &tables[n_tables]; // built in place, committed (n_tables++) only if all is well 
    memset(t, 0, sizeof *t);
    strcpy(t->name, n->table);

    int row_max = 0; // bytes of the biggest row this table can ever produce
    for (column_def *c = n->columns; c; c = c->next) {
        if (t->n_cols == ROW_MAX_COLS) {
            fprintf(stderr, "semantic error: too many columns (max %d)\n", ROW_MAX_COLS);
            return -1;
        }
        if (catalog_col(t, c->name) >= 0) {
            fprintf(stderr, "semantic error: duplicate column %s\n", c->name);
            return -1;
        }
        strcpy(t->col_name[t->n_cols], c->name);

        column *sc = &t->sc.cols[t->n_cols];
        if (strcmp(c->type, "INT") == 0) {
            sc->type = COL_INT;
            row_max += 4;
        } else if (strcmp(c->type, "CHAR") == 0) {
            sc->type = COL_CHAR;
            sc->n = (uint16_t)c->len;
            row_max += c->len;
        } else {
            sc->type = COL_VARCHAR;
            sc->n = (uint16_t)c->len;
            row_max += 2 + c->len;
        }
        t->n_cols++;
    }
    t->sc.n_cols = t->n_cols;
    row_max += (t->n_cols + 7) / 8; // null bitmap

    if (row_max > SLOT_MAX_REC) { // a row must fit in ONE page, even in the worst case 
        fprintf(stderr, "semantic error: a full row of %s could take %d bytes, a page holds at most %d\n",
                n->table, row_max, SLOT_MAX_REC);
        return -1;
    }

    n_tables++;
    return 0;
}

// does this value fit this column? 
static int check_value(const table_def *t, int col, av_kind kind, const char *text)
{
    const column *c = &t->sc.cols[col];

    if (kind == AV_NULL)
        return 0; // any column accepts NULL 

    if (c->type == COL_INT) {
        if (kind != AV_NUM) {
            fprintf(stderr, "semantic error: column %s is INT, got text '%s'\n", t->col_name[col], text);
            return -1;
        }
        if (strtoull(text, NULL, 10) > UINT32_MAX) {
            fprintf(stderr, "semantic error: %s does not fit in an INT\n", text);
            return -1;
        }
    } else {
        if (kind != AV_STR) {
            fprintf(stderr, "semantic error: column %s is %s(%u), got the number %s\n",
                    t->col_name[col], c->type == COL_CHAR ? "CHAR" : "VARCHAR", c->n, text);
            return -1;
        }
        if (strlen(text) > c->n) {
            fprintf(stderr, "semantic error: text of %zu chars does not fit column %s (max %u)\n",
                    strlen(text), t->col_name[col], c->n);
            return -1;
        }
    }
    return 0;
}

int semantic_check(ast_node *n)
{
    if (!n) return -1;
    
    if (n->type == AST_CREATE)
        return sem_create(n);

    const table_def *t = catalog_get(n->table);
    if (!t) {
        fprintf(stderr, "semantic error: table %s does not exist\n", n->table);
        return -1;
    }
    
    if (n->type == AST_INSERT) {
        if (n->n_values != t->n_cols) {
            fprintf(stderr, "semantic error: table %s has %d columns, got %d values\n",
                    t->name, t->n_cols, n->n_values);
            return -1;
        }
        for (int i = 0; i < n->n_values; i++)
            if (check_value(t, i, n->values[i].kind, n->values[i].text) < 0)
                return -1;
        return 0;
    }
    
    if (n->type == AST_SELECT) {
        for (int i = 0; i < n->n_cols_sel; i++)
            if (catalog_col(t, n->columns_sel[i]) < 0) {
                fprintf(stderr, "semantic error: table %s has no column %s\n", t->name, n->columns_sel[i]);
                return -1;
            }
        if (n->has_where) {
            int c = catalog_col(t, n->where_col);
            if (c < 0) {
                fprintf(stderr, "semantic error: table %s has no column %s\n", t->name, n->where_col);
                return -1;
            }
            if (check_value(t, c, n->where_kind, n->where_val) < 0)
                return -1;
        }
        return 0;
    }
    
    return -1;
}