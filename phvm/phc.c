/* phc.c — phVM compiler: .ph source → .pbc bytecode
 *
 * Language syntax:
 *
 *   let x = 10
 *   let name = "hello"
 *   let f = 3.14
 *
 *   fn add(a, b) {
 *       return a + b
 *   }
 *
 *   if x > 5 {
 *       print(x)
 *   } else {
 *       print(0)
 *   }
 *
 *   while x > 0 {
 *       x = x - 1
 *   }
 *
 *   let arr = []
 *   arr.push(1)
 *   arr.push(2)
 *   print(arr[0])
 *
 *   print(expr)   — builtin
 *   input()       — builtin, returns string
 *   int(x)  float(x)  str(x)  type(x)  — builtins
 */
#include "ph_platform.h"
#include "ph_bytecode.h"

/* ── Lexer ─────────────────────────────────────────────────────────── */

typedef enum {
    TK_EOF=0, TK_NEWLINE,
    TK_INT, TK_FLOAT, TK_STRING, TK_IDENT,
    TK_PLUS, TK_MINUS, TK_STAR, TK_SLASH, TK_PERCENT,
    TK_EQ, TK_NEQ, TK_LT, TK_LE, TK_GT, TK_GE,
    TK_AND, TK_OR, TK_NOT,
    TK_ASSIGN,           /* = */
    TK_LPAREN, TK_RPAREN,
    TK_LBRACE, TK_RBRACE,
    TK_LBRACKET, TK_RBRACKET,
    TK_COMMA, TK_DOT, TK_SEMICOLON,
    TK_KW_LET, TK_KW_FN, TK_KW_RETURN,
    TK_KW_IF, TK_KW_ELSE, TK_KW_WHILE, TK_KW_FOR,
    TK_KW_TRUE, TK_KW_FALSE, TK_KW_NIL,
    TK_KW_AND, TK_KW_OR, TK_KW_NOT,
    TK_KW_BREAK, TK_KW_CONTINUE,
} tk_type_t;

typedef struct {
    tk_type_t type;
    char      str[128];
    int64_t   ival;
    double    fval;
    int       line;
} token_t;

typedef struct {
    const char *src;
    int         pos;
    int         line;
    token_t     cur;
    token_t     peek;
    int         has_peek;
} lexer_t;

static int lex_isalpha(char c) { return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||c=='_'; }
static int lex_isdigit(char c) { return c>='0'&&c<='9'; }
static int lex_isspace(char c) { return c==' '||c=='\t'||c=='\r'; }

static token_t lex_next_raw(lexer_t *l) {
    token_t t; t.str[0]='\0'; t.ival=0; t.fval=0;

redo:
    /* skip spaces */
    while (lex_isspace(l->src[l->pos])) l->pos++;

    /* skip line comments */
    if (l->src[l->pos]=='#' || (l->src[l->pos]=='/'&&l->src[l->pos+1]=='/')) {
        while (l->src[l->pos] && l->src[l->pos]!='\n') l->pos++;
        goto redo;
    }

    t.line = l->line;
    char c = l->src[l->pos];

    if (!c) { t.type=TK_EOF; return t; }

    if (c=='\n') { l->line++; l->pos++; t.type=TK_NEWLINE; return t; }
    if (c==';')  { l->pos++;             t.type=TK_SEMICOLON; return t; }

    /* Numbers */
    if (lex_isdigit(c) || (c=='-' && lex_isdigit(l->src[l->pos+1]))) {
        int neg = 0;
        if (c=='-') { neg=1; l->pos++; }
        int64_t iv=0; int is_float=0; double fv=0;
        while (lex_isdigit(l->src[l->pos])) { iv=iv*10+(l->src[l->pos]-'0'); l->pos++; }
        if (l->src[l->pos]=='.') {
            is_float=1; l->pos++;
            double frac=0.1;
            fv=(double)iv;
            while (lex_isdigit(l->src[l->pos])) { fv+=frac*(l->src[l->pos]-'0'); frac*=0.1; l->pos++; }
        }
        if (is_float) { t.type=TK_FLOAT; t.fval=neg?-fv:fv; }
        else          { t.type=TK_INT;   t.ival=neg?-iv:iv; }
        return t;
    }

    /* Strings */
    if (c=='"' || c=='\'') {
        char q=c; l->pos++;
        int i=0;
        while (l->src[l->pos] && l->src[l->pos]!=q) {
            char sc = l->src[l->pos++];
            if (sc=='\\') {
                sc = l->src[l->pos++];
                if (sc=='n') sc='\n';
                else if (sc=='t') sc='\t';
                else if (sc=='r') sc='\r';
            }
            if (i<127) t.str[i++]=sc;
        }
        t.str[i]='\0';
        l->pos++;  /* closing quote */
        t.type=TK_STRING; return t;
    }

    /* Identifiers / keywords */
    if (lex_isalpha(c)) {
        int i=0;
        while (lex_isalpha(l->src[l->pos])||lex_isdigit(l->src[l->pos]))
            if (i<127) t.str[i++]=l->src[l->pos++]; else l->pos++;
        t.str[i]='\0';
        #define KW(s,k) if(!strcmp(t.str,s)){t.type=k;return t;}
        KW("let",TK_KW_LET) KW("fn",TK_KW_FN) KW("return",TK_KW_RETURN)
        KW("if",TK_KW_IF)   KW("else",TK_KW_ELSE) KW("while",TK_KW_WHILE)
        KW("for",TK_KW_FOR) KW("true",TK_KW_TRUE) KW("false",TK_KW_FALSE)
        KW("nil",TK_KW_NIL) KW("and",TK_KW_AND)   KW("or",TK_KW_OR)
        KW("not",TK_KW_NOT) KW("break",TK_KW_BREAK) KW("continue",TK_KW_CONTINUE)
        #undef KW
        t.type=TK_IDENT; return t;
    }

    /* Operators */
    l->pos++;
    switch (c) {
    case '+': t.type=TK_PLUS;    return t;
    case '-': t.type=TK_MINUS;   return t;
    case '*': t.type=TK_STAR;    return t;
    case '/': t.type=TK_SLASH;   return t;
    case '%': t.type=TK_PERCENT; return t;
    case '(': t.type=TK_LPAREN;  return t;
    case ')': t.type=TK_RPAREN;  return t;
    case '{': t.type=TK_LBRACE;  return t;
    case '}': t.type=TK_RBRACE;  return t;
    case '[': t.type=TK_LBRACKET;return t;
    case ']': t.type=TK_RBRACKET;return t;
    case ',': t.type=TK_COMMA;   return t;
    case '.': t.type=TK_DOT;     return t;
    case '=':
        if (l->src[l->pos]=='=') { l->pos++; t.type=TK_EQ; }
        else t.type=TK_ASSIGN;
        return t;
    case '!':
        if (l->src[l->pos]=='=') { l->pos++; t.type=TK_NEQ; }
        else t.type=TK_NOT;
        return t;
    case '<':
        if (l->src[l->pos]=='=') { l->pos++; t.type=TK_LE; }
        else t.type=TK_LT;
        return t;
    case '>':
        if (l->src[l->pos]=='=') { l->pos++; t.type=TK_GE; }
        else t.type=TK_GT;
        return t;
    case '&':
        if (l->src[l->pos]=='&') { l->pos++; t.type=TK_AND; }
        else t.type=TK_AND;
        return t;
    case '|':
        if (l->src[l->pos]=='|') { l->pos++; t.type=TK_OR; }
        else t.type=TK_OR;
        return t;
    }
    /* unknown — skip */
    goto redo;
}

/* Skip newlines transparently except where meaningful */
static token_t lex_next(lexer_t *l) {
    /* Newlines are significant only as statement terminators.
     * We expose them to the parser and let it decide. */
    return lex_next_raw(l);
}

static token_t lx_advance(lexer_t *l) {
    if (l->has_peek) { l->has_peek=0; l->cur=l->peek; return l->cur; }
    l->cur = lex_next(l);
    return l->cur;
}

static token_t lx_peek(lexer_t *l) {
    if (!l->has_peek) { l->peek=lex_next(l); l->has_peek=1; }
    return l->peek;
}

static void lx_skip_nl(lexer_t *l) {
    while (l->cur.type==TK_NEWLINE||l->cur.type==TK_SEMICOLON) lx_advance(l);
}

/* ── Code buffer ─────────────────────────────────────────────────────── */
#define CODE_MAX  65536
#define CONST_MAX 1024
#define VAR_MAX   256
#define FN_MAX    64
#define PATCH_MAX 256

typedef struct { char name[64]; int slot; } var_t;
typedef struct { char name[64]; uint32_t offset; int n_params; } fn_def_t;

typedef struct {
    uint8_t   code[CODE_MAX];
    uint32_t  cp;             /* code pointer */

    /* Constant pool */
    ph_const_t consts[CONST_MAX];
    uint16_t   nc;

    /* Variables per scope */
    var_t      vars[VAR_MAX];
    int        nv;

    /* Function definitions */
    fn_def_t   fns[FN_MAX];
    int        nfn;

    /* Entry point */
    uint32_t   entry;

    /* Error */
    char       err[128];
    int        had_error;

    /* Break/continue patch lists */
    uint32_t   break_patches[PATCH_MAX];
    int        n_breaks;
    uint32_t   cont_patches[PATCH_MAX];
    int        n_conts;

    /* Current function's param count (for forward calls) */
    int        cur_fn_params;
} compiler_t;

static void cc_err(compiler_t *cc, int line, const char *msg) {
    if (!cc->had_error) {
        snprintf(cc->err, sizeof(cc->err), "line %d: %s", line, msg);
        cc->had_error = 1;
    }
}

/* emit helpers */
static void emit1(compiler_t *cc, uint8_t b) {
    if (cc->cp < CODE_MAX) cc->code[cc->cp++] = b;
}
static void emit2(compiler_t *cc, uint16_t v) {
    emit1(cc, (uint8_t)(v & 0xFF));
    emit1(cc, (uint8_t)(v >> 8));
}
static void emit4(compiler_t *cc, uint32_t v) {
    emit1(cc,(uint8_t)(v));emit1(cc,(uint8_t)(v>>8));
    emit1(cc,(uint8_t)(v>>16));emit1(cc,(uint8_t)(v>>24));
}
static void emit8(compiler_t *cc, uint64_t v) {
    for (int i=0;i<8;i++) emit1(cc,(uint8_t)(v>>(i*8)));
}

/* patch int16 relative jump at pos (relative to pos+2) */
static void patch_jump(compiler_t *cc, uint32_t patch_pos) {
    int32_t off = (int32_t)cc->cp - (int32_t)(patch_pos + 2);
    cc->code[patch_pos]   = (uint8_t)(off & 0xFF);
    cc->code[patch_pos+1] = (uint8_t)((off>>8) & 0xFF);
}

/* add or find constant */
static uint16_t add_const_int(compiler_t *cc, int64_t v) {
    for (int i=0;i<cc->nc;i++) if (cc->consts[i].type==CONST_INT && cc->consts[i].i==v) return (uint16_t)i;
    int i=cc->nc++; cc->consts[i].type=CONST_INT; cc->consts[i].i=v; return (uint16_t)i;
}
static uint16_t add_const_float(compiler_t *cc, double v) {
    for (int i=0;i<cc->nc;i++) if (cc->consts[i].type==CONST_FLOAT && cc->consts[i].f==v) return (uint16_t)i;
    int i=cc->nc++; cc->consts[i].type=CONST_FLOAT; cc->consts[i].f=v; return (uint16_t)i;
}
static uint16_t add_const_str(compiler_t *cc, const char *s) {
    for (int i=0;i<cc->nc;i++) {
        if (cc->consts[i].type==CONST_STR) {
            const char *a=cc->consts[i].s, *b=s;
            int eq=1; while(*a||*b){if(*a!=*b){eq=0;break;}a++;b++;}
            if(eq) return (uint16_t)i;
        }
    }
    int i=cc->nc++;
    cc->consts[i].type=CONST_STR;
    int n=0; while(s[n])n++;
    char *p=(char*)malloc(n+1);
    for(int j=0;j<=n;j++) p[j]=s[j];
    cc->consts[i].s=p;
    return (uint16_t)i;
}

/* variable lookup (returns slot or -1) */
static int find_var(compiler_t *cc, const char *name) {
    for (int i=0;i<cc->nv;i++) {
        const char *a=cc->vars[i].name, *b=name;
        int eq=1; while(*a||*b){if(*a!=*b){eq=0;break;}a++;b++;}
        if(eq) return cc->vars[i].slot;
    }
    return -1;
}
static int declare_var(compiler_t *cc, const char *name) {
    int s=find_var(cc,name);
    if (s>=0) return s;
    if (cc->nv>=VAR_MAX) return 0;
    int slot=cc->nv;
    int i=0; while(name[i]&&i<63){cc->vars[cc->nv].name[i]=name[i];i++;} cc->vars[cc->nv].name[i]='\0';
    cc->vars[cc->nv].slot=slot;
    cc->nv++;
    return slot;
}

/* function lookup */
static fn_def_t *find_fn(compiler_t *cc, const char *name) {
    for (int i=0;i<cc->nfn;i++){
        const char *a=cc->fns[i].name,*b=name;
        int eq=1; while(*a||*b){if(*a!=*b){eq=0;break;}a++;b++;}
        if(eq) return &cc->fns[i];
    }
    return (fn_def_t*)0;
}

/* ── Parser / code generator (recursive descent) ──────────────────── */
static void compile_expr(compiler_t *cc, lexer_t *l);
static void compile_stmt(compiler_t *cc, lexer_t *l);
static void compile_block(compiler_t *cc, lexer_t *l);

/* precedence-climbing expression parser */
static void compile_primary(compiler_t *cc, lexer_t *l) {
    token_t t = l->cur;

    if (t.type == TK_INT) {
        uint16_t ci = add_const_int(cc, t.ival);
        emit1(cc, OP_PUSH_CONST); emit2(cc, ci);
        lx_advance(l);
        return;
    }
    if (t.type == TK_FLOAT) {
        uint16_t ci = add_const_float(cc, t.fval);
        emit1(cc, OP_PUSH_CONST); emit2(cc, ci);
        lx_advance(l);
        return;
    }
    if (t.type == TK_STRING) {
        uint16_t ci = add_const_str(cc, t.str);
        emit1(cc, OP_PUSH_CONST); emit2(cc, ci);
        lx_advance(l);
        return;
    }
    if (t.type == TK_KW_TRUE)  { emit1(cc, OP_PUSH_TRUE);  lx_advance(l); return; }
    if (t.type == TK_KW_FALSE) { emit1(cc, OP_PUSH_FALSE); lx_advance(l); return; }
    if (t.type == TK_KW_NIL)   { emit1(cc, OP_PUSH_NIL);   lx_advance(l); return; }

    if (t.type == TK_MINUS) {
        lx_advance(l);
        compile_primary(cc, l);
        emit1(cc, OP_NEG);
        return;
    }
    if (t.type == TK_NOT || t.type == TK_KW_NOT) {
        lx_advance(l);
        compile_primary(cc, l);
        emit1(cc, OP_NOT);
        return;
    }

    if (t.type == TK_LPAREN) {
        lx_advance(l);
        compile_expr(cc, l);
        if (l->cur.type==TK_RPAREN) lx_advance(l);
        return;
    }

    if (t.type == TK_LBRACKET) {
        /* array literal: [a, b, c] */
        lx_advance(l);
        emit1(cc, OP_ARRAY_NEW); emit2(cc, 4);
        while (l->cur.type != TK_RBRACKET && l->cur.type != TK_EOF) {
            compile_expr(cc, l);
            /* stack: [arr, elem] — ARRAY_PUSH pops val then arr, pushes arr back */
            emit1(cc, OP_ARRAY_PUSH);
            if (l->cur.type==TK_COMMA) lx_advance(l);
        }
        if (l->cur.type==TK_RBRACKET) lx_advance(l);
        return;
    }

    if (t.type == TK_IDENT) {
        lx_advance(l);
        char name[128];
        int ni=0; while(t.str[ni]&&ni<127){name[ni]=t.str[ni];ni++;} name[ni]='\0';

        /* Builtin function calls */
        #define IS(s) (!strcmp(name,s))
        if (l->cur.type == TK_LPAREN) {
            lx_advance(l);
            int argc = 0;
            while (l->cur.type != TK_RPAREN && l->cur.type != TK_EOF) {
                compile_expr(cc, l); argc++;
                if (l->cur.type==TK_COMMA) lx_advance(l);
            }
            if (l->cur.type==TK_RPAREN) lx_advance(l);

            if      (IS("print"))   { emit1(cc,OP_BUILTIN); emit1(cc,BI_PRINT);   }
            else if (IS("println")) { emit1(cc,OP_BUILTIN); emit1(cc,BI_PRINT);   }
            else if (IS("input"))   { emit1(cc,OP_BUILTIN); emit1(cc,BI_INPUT);   }
            else if (IS("int"))     { emit1(cc,OP_BUILTIN); emit1(cc,BI_INT);     }
            else if (IS("float"))   { emit1(cc,OP_BUILTIN); emit1(cc,BI_FLOAT);   }
            else if (IS("str"))     { emit1(cc,OP_BUILTIN); emit1(cc,BI_STR);     }
            else if (IS("type"))    { emit1(cc,OP_BUILTIN); emit1(cc,BI_TYPE);    }
            else if (IS("exit"))    { emit1(cc,OP_BUILTIN); emit1(cc,BI_EXIT);    }
            else if (IS("assert"))  { emit1(cc,OP_BUILTIN); emit1(cc,BI_ASSERT);  }
            else if (IS("abs"))     { emit1(cc,OP_BUILTIN); emit1(cc,BI_ABS);     }
            else if (IS("len")) {
                /* len works on arrays and strings */
                /* value is on stack */
                /* emit array_len or str_len — we emit both and check type at runtime */
                /* actually just check: if it's a string use STR_LEN else ARRAY_LEN */
                /* For simplicity, emit OP_ARRAY_LEN (VM handles strings too if we extend it) */
                /* Let's add a hybrid: emit BUILTIN with a new id? For now, array_len */
                emit1(cc, OP_ARRAY_LEN);
            }
            else {
                /* user-defined function call */
                fn_def_t *fn = find_fn(cc, name);
                if (!fn) { cc_err(cc, t.line, "unknown function"); return; }
                uint16_t ci = add_const_int(cc, (int64_t)fn->offset);
                emit1(cc, OP_CALL); emit2(cc, ci); emit1(cc, (uint8_t)argc);
            }
            (void)argc;
            #undef IS
            return;
        }

        /* variable load */
        int slot = find_var(cc, name);
        if (slot < 0) { slot = declare_var(cc, name); }
        if (slot < 256) { emit1(cc, OP_LOAD); emit1(cc, (uint8_t)slot); }
        else            { emit1(cc, OP_LOAD_W); emit2(cc, (uint16_t)slot); }

        /* postfix: array index and method calls */
        while (l->cur.type==TK_LBRACKET || l->cur.type==TK_DOT) {
            if (l->cur.type==TK_LBRACKET) {
                lx_advance(l);
                compile_expr(cc, l);
                if (l->cur.type==TK_RBRACKET) lx_advance(l);
                emit1(cc, OP_ARRAY_GET);
            } else {
                lx_advance(l); /* skip dot */
                token_t method = l->cur; lx_advance(l);
                if (l->cur.type==TK_LPAREN) {
                    lx_advance(l);
                    /* compile args */
                    int argc=0;
                    while (l->cur.type!=TK_RPAREN&&l->cur.type!=TK_EOF) {
                        compile_expr(cc,l); argc++;
                        if(l->cur.type==TK_COMMA) lx_advance(l);
                    }
                    if (l->cur.type==TK_RPAREN) lx_advance(l);
                    if (!strcmp(method.str,"push")) {
                        /* stack: [arr, val] — ARRAY_PUSH pops val+arr, pushes arr */
                        emit1(cc, OP_ARRAY_PUSH);
                        /* discard arr ref; push nil so expr has one value */
                        emit1(cc, OP_POP);
                        emit1(cc, OP_PUSH_NIL);
                    } else if (!strcmp(method.str,"len")) {
                        emit1(cc, OP_ARRAY_LEN);
                    }
                    (void)argc;
                }
            }
        }
        return;
    }

    cc_err(cc, t.line, "unexpected token in expression");
}

static int bin_prec(tk_type_t t) {
    switch (t) {
    case TK_KW_OR:  case TK_OR:  return 1;
    case TK_KW_AND: case TK_AND: return 2;
    case TK_EQ: case TK_NEQ:     return 3;
    case TK_LT: case TK_LE: case TK_GT: case TK_GE: return 4;
    case TK_PLUS:  case TK_MINUS: return 5;
    case TK_STAR:  case TK_SLASH: case TK_PERCENT: return 6;
    default: return -1;
    }
}
static uint8_t bin_op(tk_type_t t) {
    switch (t) {
    case TK_PLUS:    return OP_ADD;
    case TK_MINUS:   return OP_SUB;
    case TK_STAR:    return OP_MUL;
    case TK_SLASH:   return OP_DIV;
    case TK_PERCENT: return OP_MOD;
    case TK_EQ:      return OP_EQ;
    case TK_NEQ:     return OP_NEQ;
    case TK_LT:      return OP_LT;
    case TK_LE:      return OP_LE;
    case TK_GT:      return OP_GT;
    case TK_GE:      return OP_GE;
    case TK_AND: case TK_KW_AND: return OP_AND;
    case TK_OR:  case TK_KW_OR:  return OP_OR;
    default: return OP_NOP;
    }
}

static void compile_expr_prec(compiler_t *cc, lexer_t *l, int min_prec) {
    compile_primary(cc, l);
    while (1) {
        int p = bin_prec(l->cur.type);
        if (p < min_prec) break;
        tk_type_t op_tok = l->cur.type;
        lx_advance(l);
        compile_expr_prec(cc, l, p + 1);
        emit1(cc, bin_op(op_tok));
    }
}
static void compile_expr(compiler_t *cc, lexer_t *l) {
    compile_expr_prec(cc, l, 1);
}

static void skip_newlines(lexer_t *l) {
    while (l->cur.type==TK_NEWLINE||l->cur.type==TK_SEMICOLON) lx_advance(l);
}

static void compile_stmt(compiler_t *cc, lexer_t *l) {
    skip_newlines(l);

    token_t t = l->cur;

    /* let x = expr */
    if (t.type == TK_KW_LET) {
        lx_advance(l);
        token_t name = l->cur; lx_advance(l);
        int slot = declare_var(cc, name.str);
        if (l->cur.type == TK_ASSIGN) {
            lx_advance(l);
            compile_expr(cc, l);
        } else {
            emit1(cc, OP_PUSH_NIL);
        }
        if (slot < 256) { emit1(cc, OP_STORE); emit1(cc, (uint8_t)slot); }
        else            { emit1(cc, OP_STORE_W); emit2(cc, (uint16_t)slot); }
        return;
    }

    /* return expr */
    if (t.type == TK_KW_RETURN) {
        lx_advance(l);
        if (l->cur.type==TK_NEWLINE||l->cur.type==TK_RBRACE||l->cur.type==TK_SEMICOLON||l->cur.type==TK_EOF) {
            emit1(cc, OP_RET_NIL);
        } else {
            compile_expr(cc, l);
            emit1(cc, OP_RET);
        }
        return;
    }

    /* if expr { } else { } */
    if (t.type == TK_KW_IF) {
        lx_advance(l);
        compile_expr(cc, l);
        emit1(cc, OP_JF); uint32_t jf_patch = cc->cp; emit2(cc, 0);
        skip_newlines(l);
        if (l->cur.type==TK_LBRACE) { lx_advance(l); compile_block(cc, l); }
        else compile_stmt(cc, l);
        skip_newlines(l);
        if (l->cur.type == TK_KW_ELSE) {
            lx_advance(l);
            emit1(cc, OP_JMP); uint32_t jmp_patch = cc->cp; emit2(cc, 0);
            patch_jump(cc, jf_patch);
            skip_newlines(l);
            if (l->cur.type==TK_LBRACE) { lx_advance(l); compile_block(cc, l); }
            else compile_stmt(cc, l);
            patch_jump(cc, jmp_patch);
        } else {
            patch_jump(cc, jf_patch);
        }
        return;
    }

    /* while expr { } */
    if (t.type == TK_KW_WHILE) {
        lx_advance(l);
        uint32_t loop_start = cc->cp;
        compile_expr(cc, l);
        emit1(cc, OP_JF); uint32_t exit_patch = cc->cp; emit2(cc, 0);
        skip_newlines(l);

        /* save break/continue state */
        int saved_nb = cc->n_breaks, saved_nc_cont = cc->n_conts;

        if (l->cur.type==TK_LBRACE) { lx_advance(l); compile_block(cc, l); }
        else compile_stmt(cc, l);

        /* continue patches jump to loop_start check */
        for (int i=saved_nc_cont; i<cc->n_conts; i++) {
            int32_t off = (int32_t)loop_start - (int32_t)(cc->cont_patches[i]+2);
            cc->code[cc->cont_patches[i]]   = (uint8_t)(off&0xFF);
            cc->code[cc->cont_patches[i]+1] = (uint8_t)((off>>8)&0xFF);
        }
        cc->n_conts = saved_nc_cont;

        /* jump back to condition */
        emit1(cc, OP_JMP);
        int32_t back_off = (int32_t)loop_start - (int32_t)(cc->cp + 2);
        emit2(cc, (uint16_t)(int16_t)back_off);

        patch_jump(cc, exit_patch);

        /* patch breaks */
        for (int i=saved_nb; i<cc->n_breaks; i++) patch_jump(cc, cc->break_patches[i]);
        cc->n_breaks = saved_nb;
        return;
    }

    /* break / continue */
    if (t.type == TK_KW_BREAK) {
        lx_advance(l);
        emit1(cc, OP_JMP);
        if (cc->n_breaks < PATCH_MAX) cc->break_patches[cc->n_breaks++] = cc->cp;
        emit2(cc, 0);
        return;
    }
    if (t.type == TK_KW_CONTINUE) {
        lx_advance(l);
        emit1(cc, OP_JMP);
        if (cc->n_conts < PATCH_MAX) cc->cont_patches[cc->n_conts++] = cc->cp;
        emit2(cc, 0);
        return;
    }

    /* fn name(params) { } */
    if (t.type == TK_KW_FN) {
        lx_advance(l);
        token_t name = l->cur; lx_advance(l);

        /* skip over function body — emit a JMP to skip it */
        emit1(cc, OP_JMP); uint32_t jmp_patch = cc->cp; emit2(cc, 0);
        uint32_t fn_start = cc->cp;

        /* register function */
        if (cc->nfn < FN_MAX) {
            int fi = cc->nfn++;
            int i=0; while(name.str[i]&&i<63){cc->fns[fi].name[i]=name.str[i];i++;} cc->fns[fi].name[i]='\0';
            cc->fns[fi].offset = fn_start;
            cc->fns[fi].n_params = 0;
        }

        /* save variable scope */
        int saved_nv = cc->nv;

        /* params */
        if (l->cur.type==TK_LPAREN) {
            lx_advance(l);
            int param_slot = 0;
            while (l->cur.type!=TK_RPAREN && l->cur.type!=TK_EOF) {
                declare_var(cc, l->cur.str);
                param_slot++;
                lx_advance(l);
                if (l->cur.type==TK_COMMA) lx_advance(l);
            }
            if (l->cur.type==TK_RPAREN) lx_advance(l);
        }

        skip_newlines(l);
        if (l->cur.type==TK_LBRACE) { lx_advance(l); compile_block(cc, l); }

        /* implicit return nil */
        emit1(cc, OP_RET_NIL);

        /* restore scope */
        cc->nv = saved_nv;

        patch_jump(cc, jmp_patch);
        return;
    }

    /* assignment: x = expr  or  x[i] = expr */
    if (t.type == TK_IDENT) {
        token_t peek_t = lx_peek(l);
        if (peek_t.type == TK_ASSIGN) {
            lx_advance(l);  /* consume ident */
            lx_advance(l);  /* consume = */
            compile_expr(cc, l);
            int slot = find_var(cc, t.str);
            if (slot < 0) slot = declare_var(cc, t.str);
            if (slot < 256) { emit1(cc, OP_STORE); emit1(cc, (uint8_t)slot); }
            else            { emit1(cc, OP_STORE_W); emit2(cc, (uint16_t)slot); }
            return;
        }
        /* array set: arr[i] = val */
        if (peek_t.type == TK_LBRACKET) {
            lx_advance(l);  /* consume ident */
            int slot = find_var(cc, t.str);
            if (slot<0) slot=declare_var(cc,t.str);
            /* load arr */
            if (slot<256){emit1(cc,OP_LOAD);emit1(cc,(uint8_t)slot);}
            else{emit1(cc,OP_LOAD_W);emit2(cc,(uint16_t)slot);}
            lx_advance(l);  /* consume [ */
            compile_expr(cc, l);
            if (l->cur.type==TK_RBRACKET) lx_advance(l);
            if (l->cur.type==TK_ASSIGN) {
                lx_advance(l);
                compile_expr(cc, l);
                emit1(cc, OP_ARRAY_SET);
                return;
            }
            /* not assignment — treat as expression stmt */
            emit1(cc, OP_ARRAY_GET);
            emit1(cc, OP_POP);
            return;
        }
    }

    /* expression statement (function call, etc.) */
    compile_expr(cc, l);
    emit1(cc, OP_POP);  /* discard result */
}

static void compile_block(compiler_t *cc, lexer_t *l) {
    skip_newlines(l);
    while (l->cur.type != TK_RBRACE && l->cur.type != TK_EOF) {
        compile_stmt(cc, l);
        skip_newlines(l);
    }
    if (l->cur.type == TK_RBRACE) lx_advance(l);
}

/* ── Write .pbc ──────────────────────────────────────────────────────── */
static void write_u8 (FILE *f, uint8_t  v) { fwrite(&v, 1, 1, f); }
static void write_u16(FILE *f, uint16_t v) { write_u8(f,(uint8_t)(v));write_u8(f,(uint8_t)(v>>8)); }
static void write_u32(FILE *f, uint32_t v) { write_u8(f,(uint8_t)(v));write_u8(f,(uint8_t)(v>>8));write_u8(f,(uint8_t)(v>>16));write_u8(f,(uint8_t)(v>>24)); }
static void write_u64(FILE *f, uint64_t v) { for(int i=0;i<8;i++) write_u8(f,(uint8_t)(v>>(i*8))); }

static void write_pbc(compiler_t *cc, const char *out_path) {
    FILE *f = fopen(out_path, "wb");
    if (!f) { printf("phc: cannot write '%s'\n", out_path); return; }
    fwrite("PHBC", 1, 4, f);
    write_u8(f, PBC_VERSION);
    write_u16(f, cc->nc);
    write_u32(f, cc->cp);
    write_u32(f, cc->entry);

    for (int i=0; i<cc->nc; i++) {
        write_u8(f, cc->consts[i].type);
        if (cc->consts[i].type==CONST_INT) {
            write_u64(f, (uint64_t)cc->consts[i].i);
        } else if (cc->consts[i].type==CONST_FLOAT) {
            uint64_t raw; memcpy(&raw, &cc->consts[i].f, 8);
            write_u64(f, raw);
        } else {
            const char *s=cc->consts[i].s;
            uint16_t n=0; while(s[n])n++;
            write_u16(f, n);
            fwrite(s, 1, n, f);
        }
    }
    fwrite(cc->code, 1, cc->cp, f);
    fclose(f);
}

/* ── Compile entry ──────────────────────────────────────────────────── */
int phc_compile(const char *src, const char *out_path) {
    compiler_t *cc = (compiler_t *)malloc(sizeof(compiler_t));
    memset(cc, 0, sizeof(compiler_t));
    cc->entry = 0;

    lexer_t l;
    l.src = src; l.pos = 0; l.line = 1; l.has_peek = 0;
    lx_advance(&l);

    skip_newlines(&l);
    while (l.cur.type != TK_EOF) {
        compile_stmt(cc, &l);
        skip_newlines(&l);
    }
    emit1(cc, OP_HALT);

    if (cc->had_error) {
        printf("phc: error: %s\n", cc->err);
        free(cc);
        return 0;
    }

    write_pbc(cc, out_path);
    printf("phc: wrote %s  (%u bytes code, %d constants)\n",
           out_path, cc->cp, cc->nc);
    free(cc);
    return 1;
}

/* ── phc main ──────────────────────────────────────────────────────── */
int phc_main(int argc, char **argv) {
    if (argc < 2) {
        printf("usage: phc <source.ph> [output.pbc]\n");
        return 1;
    }
    /* determine output path */
    char out[256];
    if (argc >= 3) {
        int i=0; while(argv[2][i]&&i<255){out[i]=argv[2][i];i++;} out[i]='\0';
    } else {
        /* replace .ph extension with .pbc */
        int i=0; while(argv[1][i]&&i<255){out[i]=argv[1][i];i++;} out[i]='\0';
        /* find last dot */
        int dot=i;
        for(int j=0;j<i;j++) if(argv[1][j]=='.') dot=j;
        out[dot]='\0';
        out[dot+0]='.'; out[dot+1]='p'; out[dot+2]='b'; out[dot+3]='c'; out[dot+4]='\0';
    }

    /* Read source */
    FILE *f = fopen(argv[1], "r");
    if (!f) { printf("phc: cannot open '%s'\n", argv[1]); return 1; }
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    char *src = (char *)malloc((size_t)(sz + 1));
    fread(src, 1, (size_t)sz, f); src[sz] = '\0';
    fclose(f);

    int ok = phc_compile(src, out);
    free(src);
    return ok ? 0 : 1;
}
