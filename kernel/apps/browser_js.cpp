/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#include <kernel/apps/browser_js.h>
#include <include/printf/types.h>

namespace {

/* ------------------------------------------------------------------ */
/*  Limity (pamiec statyczna silnika ~250 KB)                         */
/* ------------------------------------------------------------------ */

const int MAX_NODES       = 1536;
const int MAX_VALUES      = 1024;
const int MAX_STRS        = 8192;
const int MAX_OBJECTS     = 64;
const int MAX_PROPS       = 16;
const int MAX_FUNCS       = 256;
const int MAX_PARAM_POOL  = 512;
const int MAX_PARAMS      = 8;
const int MAX_ELEMS       = 48;
const int MAX_SCOPES      = 32;
const int MAX_BINDINGS    = 24;
const int MAX_LOAD_FNS    = 8;
const int PENDING_BUF     = 4096;
const int MAX_PENDING     = 8;
const int INLINE_MAX      = 200;
const int STEP_LIMIT      = 200000;
const int DEPTH_LIMIT     = 64;

enum NodeKind {
    N_PROGRAM, N_VAR, N_FN, N_CALL, N_IF, N_BLOCK, N_RETURN, N_EXPR,
    N_ASSIGN, N_BIN, N_UN, N_MEMBER, N_ID, N_LIT, N_CALL_ARGS
};

enum VType { V_UNDEFINED, V_NULL, V_NUMBER, V_STRING, V_BOOLEAN, V_OBJECT, V_FUNCTION };

enum LitKind { L_NUMBER, L_BOOL, L_NULL, L_UNDEF, L_STRING };

enum Tok {
    TOK_EOF, TOK_NUMBER, TOK_STRING, TOK_IDENT,
    TOK_TRUE, TOK_FALSE, TOK_NULL,
    TOK_VAR, TOK_FUNCTION, TOK_IF, TOK_ELSE, TOK_RETURN,
    TOK_LPAREN, TOK_RPAREN, TOK_LBRACE, TOK_RBRACE, TOK_SEMI, TOK_COMMA, TOK_DOT,
    TOK_ASSIGN, TOK_PLUS, TOK_MINUS, TOK_STAR, TOK_SLASH,
    TOK_INC, TOK_DEC, TOK_PLUSEQ, TOK_MINUSEQ,
    TOK_EQ, TOK_NE, TOK_LT, TOK_GT, TOK_LE, TOK_GE,
    TOK_AND, TOK_OR, TOK_NOT, TOK_OTHER
};

struct Value {
    uint8_t type;
    uint8_t boolean;
    double num;
    int str;
    int obj;
    int func;
};

struct Node {
    uint8_t kind;
    uint8_t param_count;
    int param_base;
    int a, b, c, next;
    int op;
    int str;
    double num;
    char name[32];
};

struct ObjProp {
    char name[24];
    Value val;
    uint8_t used;
};

struct JsObject {
    ObjProp props[MAX_PROPS];
};

struct JsFunc {
    int body;
    int param_base;
    int param_count;
    int native;
    int native_id;
};

struct Binding {
    char name[24];
    int vi;
};

struct Scope {
    Binding bind[MAX_BINDINGS];
    int count;
    int value_mark;
};

struct ElemReg {
    char tag[12];
    char id[32];
    int page;
    int obj;
    int has_code;
    char code[INLINE_MAX];
    int has_change;
    char change_code[INLINE_MAX];
};

/* ------------------------------------------------------------------ */
/*  Stan globalny (zerowany w js_init)                                */
/* ------------------------------------------------------------------ */

Node g_nodes[MAX_NODES];
int g_node_count;
Value g_values[MAX_VALUES];
int g_value_count;
char g_strs[MAX_STRS];
int g_str_len;
JsObject g_objects[MAX_OBJECTS];
int g_object_count;
JsFunc g_funcs[MAX_FUNCS];
int g_func_count;
char g_params[MAX_PARAM_POOL][24];
int g_param_count;
ElemReg g_elems[MAX_ELEMS];
int g_elem_count;
Scope g_scopes[MAX_SCOPES];
int g_scope_depth;
int g_load_fns[MAX_LOAD_FNS];
int g_load_count;
int g_win_obj;
int g_doc_obj;
int g_loc_obj;
Value g_fn_listen;
Value g_fn_submit;
char g_pend_buf[PENDING_BUF];
int g_pend_off[MAX_PENDING];
int g_pend_len[MAX_PENDING];
int g_pend_count;
int g_pend_used;

int g_overflow;
int g_abort;
int g_steps;
int g_depth;
int g_returning;
Value g_ret;

const char *g_src;
int g_src_len;
int g_pos;

int tok;
double tok_num;
int tok_str;
char tok_name[32];

/* ------------------------------------------------------------------ */
/*  Narzedzia tekstowe i wartosci                                     */
/* ------------------------------------------------------------------ */

int str_len(const char *s)
{
    int n = 0;
    while (s && s[n]) n++;
    return n;
}

int str_eq(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

void copy_cstr(char *dst, int cap, const char *src)
{
    int n = 0;
    while (src[n] && n < cap - 1) { dst[n] = src[n]; n++; }
    dst[n] = 0;
}

int intern_str(const char *s, int n)
{
    if (g_str_len + n + 1 > MAX_STRS) { g_abort = 1; return -1; }
    int start = g_str_len;
    for (int i = 0; i < n; i++) g_strs[g_str_len++] = s[i];
    g_strs[g_str_len++] = 0;
    return start;
}

const char *get_str(int idx)
{
    return idx >= 0 ? g_strs + idx : "";
}

Value undef()
{
    Value v;
    v.type = V_UNDEFINED; v.boolean = 0; v.num = 0; v.str = -1; v.obj = -1; v.func = -1;
    return v;
}
Value vnum(double n)  { Value v = undef(); v.type = V_NUMBER; v.num = n; return v; }
Value vstr(int s)     { Value v = undef(); v.type = V_STRING; v.str = s; return v; }
Value vbool(int b)    { Value v = undef(); v.type = V_BOOLEAN; v.boolean = b ? 1 : 0; return v; }
Value vnull()         { Value v = undef(); v.type = V_NULL; return v; }
Value vobj(int o)     { Value v = undef(); v.type = V_OBJECT; v.obj = o; return v; }
Value vfn(int f)      { Value v = undef(); v.type = V_FUNCTION; v.func = f; return v; }

int to_bool(Value v)
{
    if (v.type == V_UNDEFINED || v.type == V_NULL) return 0;
    if (v.type == V_NUMBER) return v.num != 0;
    if (v.type == V_BOOLEAN) return v.boolean;
    if (v.type == V_STRING) return get_str(v.str)[0] != 0;
    return 1;
}

double to_num(Value v)
{
    if (v.type == V_NUMBER) return v.num;
    if (v.type == V_BOOLEAN) return v.boolean ? 1.0 : 0.0;
    if (v.type == V_STRING) {
        const char *s = get_str(v.str);
        int i = 0, neg = 0;
        double val = 0;
        while (s[i] == ' ' || s[i] == '\t') i++;
        if (s[i] == '-') { neg = 1; i++; }
        else if (s[i] == '+') i++;
        while (s[i] >= '0' && s[i] <= '9') { val = val * 10 + (s[i] - '0'); i++; }
        return neg ? -val : val;
    }
    return 0;
}

int strict_eq(Value a, Value b)
{
    if (a.type != b.type) return 0;
    if (a.type == V_NUMBER) return a.num == b.num;
    if (a.type == V_STRING) return str_eq(get_str(a.str), get_str(b.str));
    if (a.type == V_BOOLEAN) return a.boolean == b.boolean;
    if (a.type == V_OBJECT) return a.obj == b.obj;
    if (a.type == V_FUNCTION) return a.func == b.func;
    return 1;
}

void append_text(char *buf, int *bn, const char *s)
{
    while (*s && *bn < 255) buf[(*bn)++] = *s++;
}

/* Liczby: calkowite bez zmian, ulamki do 2 miejsc po przecinku. */
void append_num(char *buf, int *bn, double d)
{
    if (d < 0) { if (*bn < 255) buf[(*bn)++] = '-'; d = -d; }
    if (d > 2000000000.0) d = 2000000000.0;
    int whole = (int)d;
    int frac = (int)((d - (double)whole) * 100.0 + 0.5);
    if (frac >= 100) { whole++; frac -= 100; }
    char t[24];
    int tn = 0;
    if (whole == 0) t[tn++] = '0';
    while (whole > 0 && tn < 20) { t[tn++] = (char)('0' + whole % 10); whole /= 10; }
    while (tn > 0 && *bn < 255) buf[(*bn)++] = t[--tn];
    if (frac > 0) {
        if (*bn < 255) buf[(*bn)++] = '.';
        if (*bn < 255) buf[(*bn)++] = (char)('0' + frac / 10);
        if (frac % 10 && *bn < 255) buf[(*bn)++] = (char)('0' + frac % 10);
    }
}

void append_val(char *buf, int *bn, Value v)
{
    if (v.type == V_STRING) append_text(buf, bn, get_str(v.str));
    else if (v.type == V_BOOLEAN) append_text(buf, bn, v.boolean ? "true" : "false");
    else if (v.type == V_NULL) append_text(buf, bn, "null");
    else if (v.type == V_NUMBER) append_num(buf, bn, v.num);
    else append_text(buf, bn, "undefined");
}

/* ------------------------------------------------------------------ */
/*  Wezly, obiekty, funkcje, zakresy                                  */
/* ------------------------------------------------------------------ */

int new_node(int kind)
{
    if (g_node_count >= MAX_NODES) { g_overflow = 1; return 0; }
    Node *n = &g_nodes[g_node_count];
    n->kind = (uint8_t)kind;
    n->param_count = 0;
    n->param_base = 0;
    n->a = n->b = n->c = n->next = -1;
    n->op = 0;
    n->str = -1;
    n->num = 0;
    n->name[0] = 0;
    return g_node_count++;
}

int new_value(Value v)
{
    if (g_value_count >= MAX_VALUES) { g_abort = 1; return 0; }
    g_values[g_value_count] = v;
    return g_value_count++;
}

int new_object()
{
    if (g_object_count >= MAX_OBJECTS) { g_abort = 1; return -1; }
    JsObject *o = &g_objects[g_object_count];
    for (int i = 0; i < MAX_PROPS; i++) o->props[i].used = 0;
    return g_object_count++;
}

void obj_set(int o, const char *name, Value v)
{
    if (o < 0 || o >= g_object_count) return;
    JsObject *obj = &g_objects[o];
    for (int i = 0; i < MAX_PROPS; i++)
        if (obj->props[i].used && str_eq(obj->props[i].name, name)) { obj->props[i].val = v; return; }
    for (int i = 0; i < MAX_PROPS; i++) {
        if (!obj->props[i].used) {
            copy_cstr(obj->props[i].name, 24, name);
            obj->props[i].val = v;
            obj->props[i].used = 1;
            return;
        }
    }
}

Value obj_get(int o, const char *name)
{
    if (o < 0 || o >= g_object_count) return undef();
    JsObject *obj = &g_objects[o];
    for (int i = 0; i < MAX_PROPS; i++)
        if (obj->props[i].used && str_eq(obj->props[i].name, name)) return obj->props[i].val;
    return undef();
}

int new_func(int body, int pbase, int pcount)
{
    if (g_func_count >= MAX_FUNCS) { g_abort = 1; return -1; }
    JsFunc *f = &g_funcs[g_func_count];
    f->body = body;
    f->param_base = pbase;
    f->param_count = pcount;
    f->native = 0;
    f->native_id = -1;
    return g_func_count++;
}

Value make_native(int id)
{
    int f = new_func(-1, 0, 0);
    if (f < 0) return undef();
    g_funcs[f].native = 1;
    g_funcs[f].native_id = id;
    return vfn(f);
}

int scope_push()
{
    if (g_scope_depth >= MAX_SCOPES) { g_abort = 1; return -1; }
    g_scopes[g_scope_depth].count = 0;
    g_scopes[g_scope_depth].value_mark = g_value_count;
    return g_scope_depth++;
}

/* Zwalnia wartosci zadeklarowane w zakresie (globalny zakres nigdy nie jest zdejmowany). */
void scope_pop()
{
    if (g_scope_depth <= 1) return;
    g_scope_depth--;
    g_value_count = g_scopes[g_scope_depth].value_mark;
}

int scope_find(const char *name)
{
    for (int d = g_scope_depth - 1; d >= 0; d--) {
        Scope *s = &g_scopes[d];
        for (int i = 0; i < s->count; i++)
            if (str_eq(s->bind[i].name, name)) return s->bind[i].vi;
    }
    return -1;
}

Value scope_get(const char *name)
{
    int vi = scope_find(name);
    return vi < 0 ? undef() : g_values[vi];
}

void scope_bind(const char *name, Value v)
{
    if (g_scope_depth <= 0) return;
    Scope *s = &g_scopes[g_scope_depth - 1];
    if (s->count >= MAX_BINDINGS) { g_abort = 1; return; }
    copy_cstr(s->bind[s->count].name, 24, name);
    s->bind[s->count].vi = new_value(v);
    s->count++;
}

/* var/let/const i parametry: deklaracja w biezacym zakresie. */
void scope_declare(const char *name, Value v)
{
    if (g_scope_depth <= 0) return;
    Scope *s = &g_scopes[g_scope_depth - 1];
    for (int i = 0; i < s->count; i++)
        if (str_eq(s->bind[i].name, name)) { g_values[s->bind[i].vi] = v; return; }
    scope_bind(name, v);
}

/* Przypisanie: istniejaca zmienna w dowolnym zakresie, w przeciwnym razie nowa lokalna. */
void scope_set(const char *name, Value v)
{
    int vi = scope_find(name);
    if (vi >= 0) g_values[vi] = v;
    else scope_bind(name, v);
}

/* ------------------------------------------------------------------ */
/*  Obiekty DOM (elementy HTML)                                       */
/* ------------------------------------------------------------------ */

int find_elem(const char *id)
{
    for (int i = 0; i < g_elem_count; i++)
        if (str_eq(g_elems[i].id, id)) return i;
    return -1;
}

const char *elem_id_of(int obj)
{
    Value v = obj_get(obj, "__id");
    return v.type == V_STRING ? get_str(v.str) : 0;
}

/* Wlasciwosc obiektu z obsluga .value pol formularza, location.href i length napisow. */
Value member_get(Value ov, const char *name)
{
    if (ov.type == V_STRING) {
        if (str_eq(name, "length")) return vnum(str_len(get_str(ov.str)));
        return undef();
    }
    if (ov.type != V_OBJECT) return undef();
    if (ov.obj == g_loc_obj && str_eq(name, "href")) {
        char lbuf[256];
        if (js_host_get_location(lbuf, sizeof(lbuf)))
            return vstr(intern_str(lbuf, str_len(lbuf)));
    }
    if (str_eq(name, "value")) {
        const char *eid = elem_id_of(ov.obj);
        if (eid) {
            char buf[256];
            if (js_host_get_field_value(eid, buf, sizeof(buf)))
                return vstr(intern_str(buf, str_len(buf)));
        }
    }
    return obj_get(ov.obj, name);
}

/* ------------------------------------------------------------------ */
/*  Leksykon                                                          */
/* ------------------------------------------------------------------ */

int peekc() { return g_pos < g_src_len ? (unsigned char)g_src[g_pos] : -1; }
int nextc() { return g_pos < g_src_len ? (unsigned char)g_src[g_pos++] : -1; }

int is_digit(int c) { return c >= '0' && c <= '9'; }
int is_ident_start(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '$'; }
int is_ident_char(int c) { return is_ident_start(c) || is_digit(c); }

int keyword_token(const char *name)
{
    if (str_eq(name, "var") || str_eq(name, "let") || str_eq(name, "const")) return TOK_VAR;
    if (str_eq(name, "function")) return TOK_FUNCTION;
    if (str_eq(name, "if")) return TOK_IF;
    if (str_eq(name, "else")) return TOK_ELSE;
    if (str_eq(name, "return")) return TOK_RETURN;
    if (str_eq(name, "true")) return TOK_TRUE;
    if (str_eq(name, "false")) return TOK_FALSE;
    if (str_eq(name, "null")) return TOK_NULL;
    return 0;
}

void skip_ws()
{
    while (1) {
        int c = peekc();
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') { nextc(); continue; }
        if (c == '/' && g_pos + 1 < g_src_len) {
            if (g_src[g_pos + 1] == '/') {
                while (peekc() >= 0 && peekc() != '\n') nextc();
                continue;
            }
            if (g_src[g_pos + 1] == '*') {
                g_pos += 2;
                while (g_pos + 1 < g_src_len && !(g_src[g_pos] == '*' && g_src[g_pos + 1] == '/')) g_pos++;
                g_pos += 2;
                continue;
            }
        }
        break;
    }
}

void advance()
{
    tok = TOK_EOF;
    tok_num = 0;
    tok_str = -1;
    tok_name[0] = 0;
    skip_ws();
    int c = peekc();
    if (c < 0) return;

    if (is_digit(c)) {
        double val = 0;
        while (is_digit(peekc())) val = val * 10 + (nextc() - '0');
        if (peekc() == '.') {
            nextc();
            double f = 0.1;
            while (is_digit(peekc())) { val += (nextc() - '0') * f; f *= 0.1; }
        }
        tok = TOK_NUMBER;
        tok_num = val;
        return;
    }

    if (c == '"' || c == '\'') {
        nextc();
        char buf[160];
        int bn = 0;
        while (peekc() >= 0 && peekc() != c) {
            int ch = nextc();
            if (ch == '\\' && peekc() >= 0) {
                int e = nextc();
                ch = (e == 'n') ? '\n' : (e == 't') ? '\t' : e;
            }
            if (bn < 159) buf[bn++] = (char)ch;
        }
        if (peekc() >= 0) nextc();
        buf[bn] = 0;
        tok = TOK_STRING;
        tok_str = intern_str(buf, bn);
        return;
    }

    if (is_ident_start(c)) {
        int n = 0;
        while (is_ident_char(peekc())) {
            int ch = nextc();
            if (n < 31) tok_name[n++] = (char)ch;
        }
        tok_name[n] = 0;
        int kw = keyword_token(tok_name);
        tok = kw ? kw : TOK_IDENT;
        return;
    }

    nextc();
    switch (c) {
        case '(': tok = TOK_LPAREN; return;
        case ')': tok = TOK_RPAREN; return;
        case '{': tok = TOK_LBRACE; return;
        case '}': tok = TOK_RBRACE; return;
        case ';': tok = TOK_SEMI; return;
        case ',': tok = TOK_COMMA; return;
        case '.': tok = TOK_DOT; return;
        case '*': tok = TOK_STAR; return;
        case '/': tok = TOK_SLASH; return;
        case '=':
            if (peekc() == '=') { nextc(); if (peekc() == '=') nextc(); tok = TOK_EQ; }
            else tok = TOK_ASSIGN;
            return;
        case '!':
            if (peekc() == '=') { nextc(); if (peekc() == '=') nextc(); tok = TOK_NE; }
            else tok = TOK_NOT;
            return;
        case '<':
            if (peekc() == '=') { nextc(); tok = TOK_LE; } else tok = TOK_LT;
            return;
        case '>':
            if (peekc() == '=') { nextc(); tok = TOK_GE; } else tok = TOK_GT;
            return;
        case '+':
            if (peekc() == '+') { nextc(); tok = TOK_INC; }
            else if (peekc() == '=') { nextc(); tok = TOK_PLUSEQ; }
            else tok = TOK_PLUS;
            return;
        case '-':
            if (peekc() == '-') { nextc(); tok = TOK_DEC; }
            else if (peekc() == '=') { nextc(); tok = TOK_MINUSEQ; }
            else tok = TOK_MINUS;
            return;
        case '&':
            tok = (peekc() == '&') ? (nextc(), TOK_AND) : TOK_OTHER;
            return;
        case '|':
            tok = (peekc() == '|') ? (nextc(), TOK_OR) : TOK_OTHER;
            return;
        default:
            tok = TOK_OTHER;
            return;
    }
}

/* ------------------------------------------------------------------ */
/*  Parser (wyrazenia, instrukcje, funkcje)                           */
/* ------------------------------------------------------------------ */

int parse_expression(int prec);
int parse_statement();
int parse_block();

void skip_semi()
{
    if (tok == TOK_SEMI) advance();
}

/* Argumenty wywolania; tok == pierwszy token po '('. Zwraca glowe listy N_CALL_ARGS. */
int parse_args()
{
    int first = -1, last = -1;
    if (tok != TOK_RPAREN && tok != TOK_EOF) {
        while (1) {
            int cell = new_node(N_CALL_ARGS);
            g_nodes[cell].a = parse_expression(0);
            if (first < 0) first = cell;
            else g_nodes[last].b = cell;
            last = cell;
            if (tok == TOK_COMMA) advance();
            else break;
        }
    }
    if (tok == TOK_RPAREN) advance();
    return first;
}

int parse_function()
{
    advance();                                 /* 'function' */
    int fn = new_node(N_FN);
    if (tok == TOK_IDENT) { copy_cstr(g_nodes[fn].name, 32, tok_name); advance(); }
    if (tok == TOK_LPAREN) advance();
    int base = g_param_count;
    int pc = 0;
    while (tok != TOK_RPAREN && tok != TOK_EOF) {
        if (tok == TOK_IDENT && pc < MAX_PARAMS && g_param_count < MAX_PARAM_POOL) {
            copy_cstr(g_params[g_param_count], 24, tok_name);
            g_param_count++;
            pc++;
        }
        advance();
    }
    if (tok == TOK_RPAREN) advance();
    g_nodes[fn].param_base = base;
    g_nodes[fn].param_count = (uint8_t)pc;
    g_nodes[fn].c = parse_block();
    return fn;
}

int parse_primary()
{
    if (tok == TOK_NUMBER) {
        int n = new_node(N_LIT);
        g_nodes[n].op = L_NUMBER;
        g_nodes[n].num = tok_num;
        advance();
        return n;
    }
    if (tok == TOK_STRING) {
        int n = new_node(N_LIT);
        g_nodes[n].op = L_STRING;
        g_nodes[n].str = tok_str;
        advance();
        return n;
    }
    if (tok == TOK_TRUE || tok == TOK_FALSE) {
        int n = new_node(N_LIT);
        g_nodes[n].op = L_BOOL;
        g_nodes[n].num = (tok == TOK_TRUE) ? 1 : 0;
        advance();
        return n;
    }
    if (tok == TOK_NULL) {
        int n = new_node(N_LIT);
        g_nodes[n].op = L_NULL;
        advance();
        return n;
    }
    if (tok == TOK_IDENT) {
        int cur = new_node(N_ID);
        copy_cstr(g_nodes[cur].name, 32, tok_name);
        advance();
        while (1) {
            if (tok == TOK_DOT) {
                advance();
                if (tok != TOK_IDENT) break;
                int m = new_node(N_MEMBER);
                g_nodes[m].a = cur;
                copy_cstr(g_nodes[m].name, 32, tok_name);
                advance();
                cur = m;
            } else if (tok == TOK_LPAREN) {
                advance();
                int args = parse_args();
                int c = new_node(N_CALL);
                g_nodes[c].a = cur;
                g_nodes[c].b = args;
                cur = c;
            } else {
                break;
            }
        }
        return cur;
    }
    if (tok == TOK_LPAREN) {
        advance();
        int e = parse_expression(0);
        if (tok == TOK_RPAREN) advance();
        if (tok == TOK_LPAREN) {               /* (function(){...})(args) */
            advance();
            int args = parse_args();
            int c = new_node(N_CALL);
            g_nodes[c].a = e;
            g_nodes[c].b = args;
            return c;
        }
        return e;
    }
    if (tok == TOK_FUNCTION) return parse_function();
    advance();                                  /* nieznany token: zawsze idziemy dalej */
    int n = new_node(N_LIT);
    g_nodes[n].op = L_UNDEF;
    return n;
}

int parse_unary()
{
    if (tok == TOK_PLUS) { advance(); return parse_unary(); }
    if (tok == TOK_MINUS) {
        advance();
        int e = parse_unary();
        int n = new_node(N_UN);
        g_nodes[n].a = e;
        g_nodes[n].op = 1;
        return n;
    }
    if (tok == TOK_NOT) {
        advance();
        int e = parse_unary();
        int n = new_node(N_UN);
        g_nodes[n].a = e;
        g_nodes[n].op = 2;
        return n;
    }
    return parse_primary();
}

int bin_prec(int t)
{
    switch (t) {
        case TOK_OR: return 1;
        case TOK_AND: return 2;
        case TOK_EQ: case TOK_NE: return 3;
        case TOK_LT: case TOK_GT: case TOK_LE: case TOK_GE: return 4;
        case TOK_PLUS: case TOK_MINUS: return 5;
        case TOK_STAR: case TOK_SLASH: return 6;
    }
    return 0;
}

int parse_expression(int prec)
{
    int left = parse_unary();
    while (1) {
        int p = bin_prec(tok);
        if (p <= prec) break;
        int op = tok;
        advance();
        int right = parse_expression(p);
        int n = new_node(N_BIN);
        g_nodes[n].a = left;
        g_nodes[n].op = op;
        g_nodes[n].c = right;
        left = n;
    }
    return left;
}

int parse_block()
{
    int body = new_node(N_BLOCK);
    if (tok == TOK_LBRACE) advance();
    int last = -1;
    while (tok != TOK_RBRACE && tok != TOK_EOF) {
        int s = parse_statement();
        if (last < 0) g_nodes[body].a = s;
        else g_nodes[last].next = s;
        last = s;
    }
    if (tok == TOK_RBRACE) advance();
    return body;
}

int parse_statement()
{
    if (tok == TOK_VAR) {
        advance();
        int n = new_node(N_VAR);
        if (tok == TOK_IDENT) { copy_cstr(g_nodes[n].name, 32, tok_name); advance(); }
        if (tok == TOK_ASSIGN) { advance(); g_nodes[n].a = parse_expression(0); }
        skip_semi();
        return n;
    }
    if (tok == TOK_FUNCTION) {
        int fn = parse_function();
        int n = new_node(N_VAR);
        copy_cstr(g_nodes[n].name, 32, g_nodes[fn].name);
        g_nodes[n].a = fn;
        skip_semi();
        return n;
    }
    if (tok == TOK_IF) {
        advance();
        if (tok == TOK_LPAREN) advance();
        int cond = parse_expression(0);
        if (tok == TOK_RPAREN) advance();
        int tb = parse_statement();
        int fb = -1;
        if (tok == TOK_ELSE) { advance(); fb = parse_statement(); }
        int n = new_node(N_IF);
        g_nodes[n].a = cond;
        g_nodes[n].b = tb;
        g_nodes[n].c = fb;
        return n;
    }
    if (tok == TOK_LBRACE) return parse_block();
    if (tok == TOK_RETURN) {
        advance();
        int n = new_node(N_RETURN);
        if (tok != TOK_SEMI && tok != TOK_RBRACE && tok != TOK_EOF)
            g_nodes[n].a = parse_expression(0);
        skip_semi();
        return n;
    }

    int e = parse_expression(0);
    int n = new_node(N_EXPR);
    g_nodes[n].a = e;
    if (tok == TOK_ASSIGN) {
        advance();
        int rhs = parse_expression(0);
        g_nodes[n].kind = N_ASSIGN;
        g_nodes[n].b = rhs;
    } else if (tok == TOK_INC || tok == TOK_DEC || tok == TOK_PLUSEQ || tok == TOK_MINUSEQ) {
        int is_inc = (tok == TOK_INC || tok == TOK_PLUSEQ);
        int has_rhs = (tok == TOK_PLUSEQ || tok == TOK_MINUSEQ);
        advance();
        int rhs;
        if (has_rhs) {
            rhs = parse_expression(0);
        } else {
            rhs = new_node(N_LIT);
            g_nodes[rhs].op = L_NUMBER;
            g_nodes[rhs].num = 1;
        }
        int bin = new_node(N_BIN);
        g_nodes[bin].a = e;
        g_nodes[bin].op = is_inc ? TOK_PLUS : TOK_MINUS;
        g_nodes[bin].c = rhs;
        g_nodes[n].kind = N_ASSIGN;
        g_nodes[n].b = bin;
    }
    skip_semi();
    return n;
}

int parse_program()
{
    int n = new_node(N_PROGRAM);
    int last = -1;
    while (tok != TOK_EOF) {
        int s = parse_statement();
        if (last < 0) g_nodes[n].a = s;
        else g_nodes[last].next = s;
        last = s;
    }
    return n;
}

/* ------------------------------------------------------------------ */
/*  Interpreter                                                       */
/* ------------------------------------------------------------------ */

Value eval_node(int idx);

Value eval_bin(int op, Value l, Value r)
{
    double ln = to_num(l), rn = to_num(r);
    switch (op) {
        case TOK_PLUS:
            if (l.type == V_STRING || r.type == V_STRING) {
                char buf[256];
                int bn = 0;
                append_val(buf, &bn, l);
                append_val(buf, &bn, r);
                buf[bn] = 0;
                return vstr(intern_str(buf, bn));
            }
            return vnum(ln + rn);
        case TOK_MINUS: return vnum(ln - rn);
        case TOK_STAR:  return vnum(ln * rn);
        case TOK_SLASH: return rn == 0 ? vnum(0) : vnum(ln / rn);
        case TOK_EQ:    return vbool(strict_eq(l, r));
        case TOK_NE:    return vbool(!strict_eq(l, r));
        case TOK_LT:    return vbool(ln < rn);
        case TOK_GT:    return vbool(ln > rn);
        case TOK_LE:    return vbool(ln <= rn);
        case TOK_GE:    return vbool(ln >= rn);
    }
    return undef();
}

Value exec_chain(int cur)
{
    Value last = undef();
    while (cur >= 0 && !g_returning && !g_abort) {
        if (++g_steps > STEP_LIMIT) { g_abort = 1; break; }
        last = eval_node(cur);
        cur = g_nodes[cur].next;
    }
    return last;
}

const char *arg_str(Value *args, int nac, int i)
{
    if (i < nac && args[i].type == V_STRING) return get_str(args[i].str);
    return "";
}

/* Funkcje natywne: 0 alert, 1 console.log, 2 getElementById, 3 querySelector,
 * 4 addEventListener, 5 location.assign/replace + window.open, 6 element.submit(). */
Value native_call(int id, Value self, Value *args, int nac)
{
    switch (id) {
        case 0:
            js_host_alert(arg_str(args, nac, 0));
            return undef();
        case 1:
            js_host_log(arg_str(args, nac, 0));
            return undef();
        case 2: {
            int e = find_elem(arg_str(args, nac, 0));
            return e >= 0 ? vobj(g_elems[e].obj) : vnull();
        }
        case 3: {
            const char *sel = arg_str(args, nac, 0);
            if (sel[0] == '#') {
                int e = find_elem(sel + 1);
                return e >= 0 ? vobj(g_elems[e].obj) : vnull();
            }
            return vnull();
        }
        case 4: {
            const char *evt = arg_str(args, nac, 0);
            if (nac < 2 || args[1].type != V_FUNCTION || self.type != V_OBJECT) return undef();
            if (self.obj == g_doc_obj || self.obj == g_win_obj) {
                if ((str_eq(evt, "DOMContentLoaded") || str_eq(evt, "load")) && g_load_count < MAX_LOAD_FNS)
                    g_load_fns[g_load_count++] = args[1].func;
            } else if (elem_id_of(self.obj) && str_eq(evt, "click")) {
                obj_set(self.obj, "onclick", args[1]);
            } else if (elem_id_of(self.obj) && str_eq(evt, "change")) {
                obj_set(self.obj, "onchange", args[1]);
            }
            return undef();
        }
        case 5:
            js_host_navigate(arg_str(args, nac, 0));
            return undef();
        case 6: {
            const char *eid = (self.type == V_OBJECT) ? elem_id_of(self.obj) : 0;
            if (eid) js_host_submit_form(eid);
            return undef();
        }
    }
    return undef();
}

Value call_function(int f, Value self, Value *args, int nac)
{
    if (f < 0 || f >= g_func_count) return undef();
    JsFunc *fn = &g_funcs[f];
    if (fn->native) return native_call(fn->native_id, self, args, nac);
    if (scope_push() < 0) return undef();
    scope_bind("this", self);
    for (int i = 0; i < fn->param_count; i++)
        scope_bind(g_params[fn->param_base + i], i < nac ? args[i] : undef());
    g_returning = 0;
    if (fn->body >= 0) exec_chain(g_nodes[fn->body].a);
    Value ret = g_returning ? g_ret : undef();
    g_returning = 0;
    scope_pop();
    return ret;
}

Value eval_call(int idx)
{
    int callee_idx = g_nodes[idx].a;
    if (callee_idx < 0) return undef();
    Value self = undef();
    Value callee;
    if (g_nodes[callee_idx].kind == N_MEMBER) {
        self = eval_node(g_nodes[callee_idx].a);
        callee = member_get(self, g_nodes[callee_idx].name);
    } else {
        callee = eval_node(callee_idx);
    }
    Value args[MAX_PARAMS];
    int nac = 0;
    int ca = g_nodes[idx].b;
    while (ca >= 0 && nac < MAX_PARAMS) {
        args[nac++] = eval_node(g_nodes[ca].a);
        ca = g_nodes[ca].b;
    }
    if (callee.type == V_FUNCTION) return call_function(callee.func, self, args, nac);
    return undef();
}

Value eval_node(int idx)
{
    if (idx < 0 || g_abort) return undef();
    if (++g_steps > STEP_LIMIT || g_depth >= DEPTH_LIMIT) { g_abort = 1; return undef(); }
    g_depth++;
    Node *n = &g_nodes[idx];
    Value r = undef();
    switch (n->kind) {
        case N_PROGRAM:
        case N_BLOCK:
            r = exec_chain(n->a);
            break;
        case N_LIT:
            switch (n->op) {
                case L_NUMBER: r = vnum(n->num); break;
                case L_BOOL:   r = vbool(n->num != 0); break;
                case L_NULL:   r = vnull(); break;
                case L_STRING: r = vstr(n->str); break;
                default:       r = undef(); break;
            }
            break;
        case N_ID:
            r = scope_get(n->name);
            break;
        case N_BIN:
            if (n->op == TOK_AND) {
                Value l = eval_node(n->a);
                r = to_bool(l) ? eval_node(n->c) : l;
            } else if (n->op == TOK_OR) {
                Value l = eval_node(n->a);
                r = to_bool(l) ? l : eval_node(n->c);
            } else {
                Value l = eval_node(n->a);
                Value rr = eval_node(n->c);
                r = eval_bin(n->op, l, rr);
            }
            break;
        case N_UN: {
            Value v = eval_node(n->a);
            r = (n->op == 1) ? vnum(-to_num(v)) : vbool(!to_bool(v));
            break;
        }
        case N_MEMBER: {
            Value ov = eval_node(n->a);
            r = member_get(ov, n->name);
            break;
        }
        case N_CALL:
            r = eval_call(idx);
            break;
        case N_FN: {
            int f = new_func(n->c, n->param_base, n->param_count);
            if (f >= 0) r = vfn(f);
            break;
        }
        case N_VAR: {
            Value v = n->a >= 0 ? eval_node(n->a) : undef();
            if (n->name[0]) scope_declare(n->name, v);
            r = v;
            break;
        }
        case N_IF: {
            Value c = eval_node(n->a);
            r = to_bool(c) ? eval_node(n->b) : eval_node(n->c);
            break;
        }
        case N_RETURN:
            g_ret = n->a >= 0 ? eval_node(n->a) : undef();
            g_returning = 1;
            r = g_ret;
            break;
        case N_EXPR:
            r = eval_node(n->a);
            break;
        case N_ASSIGN: {
            Value v = eval_node(n->b);
            int t_idx = n->a;
            if (g_nodes[t_idx].kind == N_ID) {
                if (str_eq(g_nodes[t_idx].name, "location")) {
                    char nb[256];
                    int nn = 0;
                    append_val(nb, &nn, v);
                    nb[nn] = 0;
                    js_host_navigate(nb);
                } else {
                    scope_set(g_nodes[t_idx].name, v);
                }
            } else if (g_nodes[t_idx].kind == N_MEMBER) {
                Value ov = eval_node(g_nodes[t_idx].a);
                if (ov.type == V_OBJECT) {
                    const char *pname = g_nodes[t_idx].name;
                    const char *eid = elem_id_of(ov.obj);
                    if ((ov.obj == g_loc_obj && str_eq(pname, "href")) ||
                        ((ov.obj == g_win_obj || ov.obj == g_doc_obj) && str_eq(pname, "location"))) {
                        char nb[256];
                        int nn = 0;
                        append_val(nb, &nn, v);
                        nb[nn] = 0;
                        js_host_navigate(nb);
                    } else if (eid && str_eq(pname, "value")) {
                        char buf[256];
                        int bn = 0;
                        append_val(buf, &bn, v);
                        buf[bn] = 0;
                        js_host_set_field_value(eid, buf);
                    } else {
                        obj_set(ov.obj, pname, v);
                    }
                }
            }
            r = v;
            break;
        }
        default:
            break;
    }
    g_depth--;
    return r;
}

/* Wykonuje program bez resetowania calego stanu strony. */
void run_program(const char *src, int len)
{
    g_src = src;
    g_src_len = len;
    g_pos = 0;
    g_overflow = 0;
    g_abort = 0;
    g_steps = 0;
    g_depth = 0;
    g_returning = 0;
    advance();
    int prog = parse_program();
    if (g_overflow) return;                 /* za duzy skrypt - pomijamy */
    eval_node(prog);
    g_returning = 0;
}

/* Kod atrybutu onclick/onchange: wykonywany w zakresie z this = element.
 * Wezly parsowane dla tego kodu sa zwalniane, jesli nie powstaly nowe funkcje. */
void run_inline(const char *code, int len, Value self)
{
    int node_mark = g_node_count;
    int func_mark = g_func_count;
    scope_push();
    scope_bind("this", self);
    run_program(code, len);
    scope_pop();
    if (g_func_count == func_mark && !g_overflow) g_node_count = node_mark;
}

}  /* namespace */

/* ------------------------------------------------------------------ */
/*  Interfejs publiczny                                               */
/* ------------------------------------------------------------------ */

void js_init(void)
{
    g_node_count = 0;
    g_value_count = 1;                      /* slot 0 = undefined */
    g_str_len = 0;
    g_object_count = 0;
    g_func_count = 0;
    g_param_count = 0;
    g_elem_count = 0;
    g_scope_depth = 0;
    g_load_count = 0;
    g_pend_count = 0;
    g_pend_used = 0;
    g_overflow = 0;
    g_abort = 0;
    g_steps = 0;
    g_depth = 0;
    g_returning = 0;
    g_src = 0;
    g_src_len = 0;
    g_pos = 0;
    g_values[0] = undef();

    scope_push();
    g_fn_listen = make_native(4);
    g_fn_submit = make_native(6);
    g_win_obj = new_object();
    g_doc_obj = new_object();
    g_loc_obj = new_object();
    int con = new_object();
    obj_set(con, "log", make_native(1));
    obj_set(g_loc_obj, "assign", make_native(5));
    obj_set(g_loc_obj, "replace", make_native(5));
    obj_set(g_doc_obj, "getElementById", make_native(2));
    obj_set(g_doc_obj, "querySelector", make_native(3));
    obj_set(g_doc_obj, "addEventListener", g_fn_listen);
    obj_set(g_doc_obj, "location", vobj(g_loc_obj));
    obj_set(g_win_obj, "document", vobj(g_doc_obj));
    obj_set(g_win_obj, "alert", make_native(0));
    obj_set(g_win_obj, "console", vobj(con));
    obj_set(g_win_obj, "addEventListener", g_fn_listen);
    obj_set(g_win_obj, "location", vobj(g_loc_obj));
    obj_set(g_win_obj, "open", make_native(5));
    scope_bind("window", vobj(g_win_obj));
    scope_bind("document", vobj(g_doc_obj));
    scope_bind("location", vobj(g_loc_obj));
    scope_bind("alert", make_native(0));
    scope_bind("console", vobj(con));
}

int js_run(const char *source, int length)
{
    run_program(source, length);
    return g_abort ? 0 : 1;
}

void js_queue_script(const char *source, int length)
{
    if (g_pend_count >= MAX_PENDING || g_pend_used + length + 1 > PENDING_BUF) return;
    for (int i = 0; i < length; i++) g_pend_buf[g_pend_used + i] = source[i];
    g_pend_buf[g_pend_used + length] = 0;
    g_pend_off[g_pend_count] = g_pend_used;
    g_pend_len[g_pend_count] = length;
    g_pend_count++;
    g_pend_used += length + 1;
}

void js_run_pending(void)
{
    for (int i = 0; i < g_pend_count; i++) {
        g_steps = 0;
        g_abort = 0;
        run_program(g_pend_buf + g_pend_off[i], g_pend_len[i]);
    }
    g_pend_count = 0;
    g_pend_used = 0;

    for (int i = 0; i < g_load_count; i++) {
        g_steps = 0;
        g_abort = 0;
        g_depth = 0;
        call_function(g_load_fns[i], vobj(g_win_obj), 0, 0);
    }
}

void js_register_element(const char *tag, const char *id, int page_index)
{
    if (!id || !id[0] || g_elem_count >= MAX_ELEMS) return;
    if (find_elem(id) >= 0) return;
    int o = new_object();
    if (o < 0) return;
    ElemReg *e = &g_elems[g_elem_count++];
    copy_cstr(e->tag, 12, tag);
    copy_cstr(e->id, 32, id);
    e->page = page_index;
    e->obj = o;
    e->has_code = 0;
    e->code[0] = 0;
    e->has_change = 0;
    e->change_code[0] = 0;
    obj_set(o, "__id", vstr(intern_str(id, str_len(id))));
    obj_set(o, "tagName", vstr(intern_str(tag, str_len(tag))));
    obj_set(o, "addEventListener", g_fn_listen);
    obj_set(o, "submit", g_fn_submit);
}

void js_register_inline_handler(const char *tag, const char *id, int page_index,
                                const char *code, int length)
{
    js_register_element(tag, id, page_index);
    int e = find_elem(id);
    if (e < 0) return;
    int n = 0;
    while (n < length && n < INLINE_MAX - 1) {
        g_elems[e].code[n] = code[n];
        n++;
    }
    g_elems[e].code[n] = 0;
    g_elems[e].has_code = n > 0;
}

void js_register_inline_change(const char *tag, const char *id, int page_index,
                               const char *code, int length)
{
    js_register_element(tag, id, page_index);
    int e = find_elem(id);
    if (e < 0) return;
    int n = 0;
    while (n < length && n < INLINE_MAX - 1) {
        g_elems[e].change_code[n] = code[n];
        n++;
    }
    g_elems[e].change_code[n] = 0;
    g_elems[e].has_change = n > 0;
}

int js_find_element_by_id(const char *id, char *tag_out, int tag_cap, int *page_index_out)
{
    int e = find_elem(id);
    if (e < 0) return -1;
    if (tag_out && tag_cap > 0) copy_cstr(tag_out, tag_cap, g_elems[e].tag);
    if (page_index_out) *page_index_out = g_elems[e].page;
    return e;
}

void js_dispatch_click(const char *element_id)
{
    int e = find_elem(element_id);
    if (e < 0) return;
    g_steps = 0;
    g_abort = 0;
    g_depth = 0;
    g_returning = 0;
    Value self = vobj(g_elems[e].obj);
    Value h = obj_get(g_elems[e].obj, "onclick");
    if (h.type == V_FUNCTION) {
        call_function(h.func, self, 0, 0);
    } else if (g_elems[e].has_code) {
        run_inline(g_elems[e].code, str_len(g_elems[e].code), self);
    }
}

void js_dispatch_change(const char *element_id)
{
    int e = find_elem(element_id);
    if (e < 0) return;
    g_steps = 0;
    g_abort = 0;
    g_depth = 0;
    g_returning = 0;
    Value self = vobj(g_elems[e].obj);
    Value h = obj_get(g_elems[e].obj, "onchange");
    if (h.type == V_FUNCTION) {
        call_function(h.func, self, 0, 0);
    } else if (g_elems[e].has_change) {
        run_inline(g_elems[e].change_code, str_len(g_elems[e].change_code), self);
    }
}