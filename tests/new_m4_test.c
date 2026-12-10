// m4 tests: parser + catalog, and the bridge to row.c
//   build:  make bin/m4_test && ./bin/m4_test 
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "new_m4.h"
#include "row.h"

#define OK(x) do { if (!(x)) { fprintf(stderr, "FAILED line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

enum { GOOD = 0, PARSE_ERR = 1, SEM_ERR = 2 };

// parses and semantic-checks one command. returns GOOD / PARSE_ERR / SEM_ERR.
//   if 'keep' is not NULL the AST is handed back instead of freed 
static int run(const char *sql, ast_node **keep)
{
    ast_node *n = parse(sql);
    if (!n) return PARSE_ERR;
    int r = semantic_check(n);
    if (keep && r == 0) *keep = n; else ast_free(n);
    return r == 0 ? GOOD : SEM_ERR;
}

static int failures;
static void expect(int want, const char *sql)
{
    fprintf(stderr, "  [%s] %s\n", want == GOOD ? "should work" : want == PARSE_ERR ? "parse error" : "semantic error", sql);
    int got = run(sql, NULL);
    if (got != want) {
        fprintf(stderr, "  ^^^ WRONG: expected %d, got %d\n", want, got);
        failures++;
    }
}

// the seed of the executor: AST values -> row.c values, using the catalog's schema 
static void ast_to_values(const table_def *t, const ast_node *n, value *out)
{
    for (int i = 0; i < n->n_values; i++) {
        memset(&out[i], 0, sizeof out[i]);
        if (n->values[i].kind == AV_NULL)
            out[i].is_null = true;
        else if (t->sc.cols[i].type == COL_INT)
            out[i].num = (uint32_t)strtoul(n->values[i].text, NULL, 10);
        else {
            out[i].str = n->values[i].text;
            out[i].len = (uint16_t)strlen(n->values[i].text);
        }
    }
}

int main(void)
{
    tokenizer_init();

    fprintf(stderr, "--- tokens ---\n");
    {
        const char *s = "nome varchar(40) NULL 'it is' 7;";
        token t;
        t = next_token(&s); OK(t.type == TK_VAR  && strcmp(t.text, "nome") == 0);
        t = next_token(&s); OK(t.type == TK_WORD && strcmp(t.text, "VARCHAR") == 0);
        t = next_token(&s); OK(t.type == TK_SYM);
        t = next_token(&s); OK(t.type == TK_NUM);
        t = next_token(&s); OK(t.type == TK_SYM);
        t = next_token(&s); OK(t.type == TK_WORD && strcmp(t.text, "NULL") == 0);
        t = next_token(&s); OK(t.type == TK_STR && strcmp(t.text, "it is") == 0);
        t = next_token(&s); OK(t.type == TK_NUM);
        t = next_token(&s); OK(t.type == TK_SYM);
        t = next_token(&s); OK(t.type == TK_END);
    }

    fprintf(stderr, "--- valid commands ---\n");
    expect(GOOD, "CREATE TABLE aluno (id INT, nome VARCHAR(40), curso CHAR(6), email VARCHAR(40));");
    expect(GOOD, "create table t2 (a int)");
    expect(GOOD, "INSERT INTO aluno VALUES (1, 'Joao', 'BCC', NULL);");
    expect(GOOD, "insert into aluno values (2,'Ana','ES','a@b.c')");
    expect(GOOD, "INSERT INTO aluno VALUES (NULL, 'x', NULL, NULL)"); // NULL in any column 
    expect(GOOD, "SELECT * FROM aluno;");
    expect(GOOD, "SELECT id, nome FROM aluno WHERE id = 1;");
    expect(GOOD, "SELECT nome FROM aluno WHERE email = 'a@b.c'");
    expect(GOOD, "INSERT INTO aluno VALUES (4294967295, '', 'abcdef', '')"); // biggest INT, empty strings, exactly CHAR(6) 

    fprintf(stderr, "--- parse errors ---\n");
    expect(PARSE_ERR, "CREATE TABLE t (a INT,)"); // trailing comma 
    expect(PARSE_ERR, "CREATE TABLE t ()"); // no columns
    expect(PARSE_ERR, "CREATE TABLE t (a CHAR)"); // missing (n) 
    expect(PARSE_ERR, "CREATE TABLE t (a VARCHAR(0))");
    expect(PARSE_ERR, "CREATE TABLE t (a INT(4))");
    expect(PARSE_ERR, "CREATE TABLE t (a TEXT)");
    expect(PARSE_ERR, "CREATE TABLE t (a INT) garbage"); // junk after the command
    expect(PARSE_ERR, "INSERT INTO aluno VALUES (1,)");
    expect(PARSE_ERR, "INSERT INTO aluno VALUES ()");
    expect(PARSE_ERR, "INSERT INTO aluno VALUES (1, 2"); // missing ')'
    expect(PARSE_ERR, "SELECT FROM aluno");
    expect(PARSE_ERR, "SELECT a, FROM aluno");
    expect(PARSE_ERR, "SELECT * FROM aluno WHERE id =");
    expect(PARSE_ERR, "SELECT * FROM aluno WHERE id = NULL");
    expect(PARSE_ERR, "DROP TABLE aluno");
    expect(PARSE_ERR, "");

    fprintf(stderr, "--- semantic errors ---\n");
    expect(SEM_ERR, "CREATE TABLE aluno (x INT)"); // exists 
    expect(SEM_ERR, "CREATE TABLE d (a INT, a INT)"); // duplicate column 
    expect(SEM_ERR, "CREATE TABLE big (a VARCHAR(4000), b VARCHAR(100))"); // worst-case row > page 
    expect(SEM_ERR, "INSERT INTO aluno VALUES (1, 'x')"); // wrong number of values */
    expect(SEM_ERR, "INSERT INTO aluno VALUES ('x', 'n', 'c', NULL)"); // text into INT 
    expect(SEM_ERR, "INSERT INTO aluno VALUES (1, 2, 'c', NULL)"); // number into VARCHAR 
    expect(SEM_ERR, "INSERT INTO aluno VALUES (1, 'x', 'abcdefg', NULL)"); // 7 chars into CHAR(6)
    expect(SEM_ERR, "INSERT INTO aluno VALUES (1, 'xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx', 'c', NULL)"); // 41 into VARCHAR(40)
    expect(SEM_ERR, "INSERT INTO aluno VALUES (4294967296, 'x', 'c', NULL)"); // INT overflow
    expect(SEM_ERR, "INSERT INTO nope VALUES (1)");
    expect(SEM_ERR, "SELECT * FROM nope");
    expect(SEM_ERR, "SELECT zzz FROM aluno");
    expect(SEM_ERR, "SELECT * FROM aluno WHERE zzz = 1");
    expect(SEM_ERR, "SELECT * FROM aluno WHERE id = 'x'");

    if (failures) { fprintf(stderr, "%d wrong result(s)\n", failures); return 1; }

    /* 
        ---- the catalog now knows the schema, and the AST carries NULL as NULL ---- 
    */
    const table_def *t = catalog_get("aluno");
    OK(t != NULL && t->n_cols == 4 && catalog_col(t, "email") == 3 && catalog_col(t, "zzz") == -1);
    OK(t->sc.cols[0].type == COL_INT);
    OK(t->sc.cols[1].type == COL_VARCHAR && t->sc.cols[1].n == 40);
    OK(t->sc.cols[2].type == COL_CHAR    && t->sc.cols[2].n == 6);

    // parser -> catalog schema -> row.c: the same 19 and 23 byte rows as in the M7 guide
    ast_node *a = NULL;
    OK(run("INSERT INTO aluno VALUES (1, 'Rafael', 'BCC', NULL);", &a) == GOOD);
    OK(a->values[0].kind == AV_NUM && a->values[1].kind == AV_STR && a->values[3].kind == AV_NULL);
    value v[ROW_MAX_COLS], back[ROW_MAX_COLS];
    uint8_t buf[256];
    ast_to_values(t, a, v);
    int n = row_encode(&t->sc, v, buf, sizeof buf);
    OK(n == 19 && buf[0] == 0x08);
    OK(row_decode(&t->sc, buf, (uint16_t)n, back) == 0);
    OK(back[0].num == 1 && back[3].is_null && back[1].len == 6 && memcmp(back[1].str, "Rafael", 4) == 0);
    ast_free(a);

    OK(run("INSERT INTO aluno VALUES (2,'Ana','ES','a@b.c')", &a) == GOOD);
    ast_to_values(t, a, v);
    OK(row_encode(&t->sc, v, buf, sizeof buf) == 23);
    ast_free(a);

    // the string 'NULL' is a text, not a NULL 
    OK(run("INSERT INTO aluno VALUES (3, 'NULL', 'NULL', 'NULL')", &a) == GOOD);
    OK(a->values[1].kind == AV_STR && a->values[3].kind == AV_STR);
    ast_free(a);

    OK(run("SELECT id, nome FROM aluno WHERE id = 1", &a) == GOOD);
    OK(!a->select_all && a->n_cols_sel == 2 && a->has_where && a->where_kind == AV_NUM);
    ast_free(a);
    OK(run("SELECT * FROM aluno", &a) == GOOD);
    OK(a->select_all && a->n_cols_sel == 0 && !a->has_where);
    ast_free(a);

    puts("\nall m4 tests passed");
    return 0;
}
