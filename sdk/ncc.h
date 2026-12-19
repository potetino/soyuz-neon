#ifndef NCC_H
#define NCC_H
/* NEON C, common front end for the 16-bit guest and the desktop. */
#ifdef NCC_HOST
#include <stdint.h>
#include <string.h>
typedef uint8_t u8;
typedef uint16_t u16;
#else
#include "abi.h"
#endif
#define NC_MAX 7936
#define NC_LINE 96
enum NcError { OK, SYNTAX, BAD_ID, UNKNOWN, DUPLICATE, BAD_NUMBER, TOO_BIG,
    BAD_META, TOO_DEEP, INCOMPLETE, BAD_ASM, LINE_LONG, BAD_CHAR, BAD_BRACE };
static inline u8 letter(u8 c) { return (c>='A' && c<='Z') || (c>='a' && c<='z') || c=='_'; }
static u8 digit(u8 c) { return c>='0' && c<='9'; }
static u8 id_size(const char *s)
{
    u8 n=0;
    while (*s) {
        u8 c=*s++;
        if (++n>8 || (!digit(c) && c!='_' && (c<'A' || c>'Z'))) return 0;
    }
    return n;
}
static inline u8 same(const char *a, const char *b)
{
    while (*a && *a==*b) { ++a; ++b; }
    return *a==*b;
}

#ifdef NCC_FRONT
/* Relative to C000. Header occupies bytes 0..23. The first branch skips the
   zero-filled storage reserved for sixteen local words in the task bank. */
#ifdef NCC_HOST
static u8 object[NC_MAX];
#else
/* Compilation lives on the resident stack while UR6 changes banks. */
static BankRef *output;
#endif
static u8 error, phase, nvars, depth, in_args, rights;
typedef struct { char name[9]; u8 first, argc; u16 entry; } Function;
static Function functions[6];
static u8 defined, helper, scope, nconst;
static struct { char name[9]; u16 value; } constants[8];
static u16 used;
static char vars[16][9];
/* Zero denotes a scalar. A non-zero span denotes the number of accessible
   words at the address stored in this slot. References cannot be rebound. */
static u16 spans[16];
static u8 indexing;
static const char *src;
typedef struct { u16 head, patch; u8 type, locals; } Frame;
static Frame frames[8];
static void patch(u16 pos,u16 n)
{
    if (pos>=NC_MAX-1) { error=TOO_BIG; return; }
#ifdef NCC_HOST
    object[pos]=(u8)n; object[pos+1]=n>>8;
#else
    if (bank_write(NCC_OWNER,output,pos,&n,2)) error=TOO_BIG;
#endif
}
static void emit(u16 n)
{
    if (used>NC_MAX-2) { error=TOO_BIG; return; }
    patch(used,n); used+=2;
}
static void init_code(void)
{
    used=24;
    error=phase=nvars=depth=in_args=0;
    defined=helper=scope=nconst=indexing=0;
    rights=3;
    for (u16 i=0;i<58;i+=2) patch(i,0);
    patch(0,0x4e44); patch(2,0x5845);
    patch(4,1); patch(6,1); patch(16,256); patch(18,1); patch(20,3);
    emit(0400+16); used+=32;
}
static u8 finish_code(void)
{
    if (error) return error;
    if (phase!=3 || depth) return INCOMPLETE;
    patch(8,used-24); patch(20,rights);
    return error;
}
static void skip(void) { while (*src==' ' || *src=='\t') ++src; }
static u8 take(char c)
{
    skip();
    if (*src!=c) return 0;
    ++src;
    return 1;
}
static u8 word(const char *s)
{
    skip();
    const char *p=src;
    while (*s && *s==*p) { ++p; ++s; }
    if (*s || letter(*p) || digit(*p)) return 0;
    src=p;
    return 1;
}
static void need(char c) { if (!take(c) && !error) error=SYNTAX; }
static void load(u8 reg,u16 value) { emit(012700+reg); emit(value); }
static void trap(u8 number) { load(0,number); emit(0104400); }
static void jump(u16 dest) { emit(0137); emit(dest); }
static u8 identifier(char *name)
{
    skip();
    if (!letter(*src)) { error=SYNTAX; return 0; }
    u8 n=0;
    while (letter(*src) || digit(*src)) {
        if (n==8) { error=BAD_ID; return 0; }
        name[n++]=*src++;
    }
    name[n]=0;
    for (u8 i=0;i<nconst;i++)
        if (same(name,constants[i].name)) { error=DUPLICATE; return 0; }
    for (u8 i=0;i<defined;i++)
        if (same(name,functions[i].name)) { error=DUPLICATE; return 0; }
    return n;
}
static u16 lookup(u8 declare,u16 *span)
{
    char name[9];
    u8 n=identifier(name);
    if (!n) return 0;
    for (u8 i=scope;i<nvars;++i)
        if (same(name,vars[i])) {
            if (declare) error=DUPLICATE;
            if (span) *span=spans[i];
            else if (spans[i]) error=SYNTAX;
            return 0xc01a+2*i;
        }
    if (!declare) { error=UNKNOWN; return 0; }
    if (nvars==16) { error=TOO_DEEP; return 0; }
    memcpy(vars[nvars],name,n+1); spans[nvars]=0;
    return 0xc01a+2*nvars++;
}
static u16 variable(u8 declare) { return lookup(declare,0); }
static u8 sdk_builtin(void);
static void expression(void);
/* The caller evaluates arguments before touching the callee's private
   slots. Only completed functions are callable, so recursion is impossible. */
static u8 call_user(void)
{
    for (u8 i=0;i<defined;i++) {
        Function *f=&functions[i];
        if (!word(f->name)) continue;
        if (in_args) { error=TOO_DEEP; return 1; }
        need('(');
        in_args=1;
        for (u8 j=0;j<f->argc && !error;j++) {
            if (j) need(',');
            expression(); emit(010046);
        }
        in_args=0;
        need(')');
        for (u8 j=f->argc;j;j--) {
            emit(012637); /* MOV (SP)+,@#slot */
            emit(0xc01a+2*(f->first+j-1));
        }
        emit(04737); emit(f->entry); /* JSR PC,@#entry */
        return 1;
    }
    return 0;
}
static u16 decimal_value(void)
{
    u16 n=0;
    skip();
    if (!digit(*src) || (src[0]=='0' && digit(src[1]))) { error=BAD_NUMBER; return 0; }
    do {
        u8 x=*src++-'0';
        if (n>3276 || (n==3276 && x>7)) { error=BAD_NUMBER; return 0; }
        n=n*10+x;
    } while (digit(*src));
    return n;
}
/* Leave an indexed address in R0, or return the direct scalar address.
   The unsigned comparison also rejects negative indices. */
static u16 address(void)
{
    u8 indirect=take('*');
    u16 limit=0,a=lookup(0,&limit);
    if (!limit) {
        if (indirect) error=SYNTAX;
        return a;
    }
    if (indirect) { emit(013700); emit(a); return 0; }
    if (indexing) { error=TOO_DEEP; return 0; }
    indexing=1;
    need('['); expression(); need(']');
    indexing=0;
    emit(020027); emit(limit); /* CMP R0,#limit */
    emit(0103405); /* BLO valid */
    load(1,2); trap(21);
    emit(06300); emit(063700); emit(a); /* ASL R0; ADD @#slot,R0 */
    return 0;
}
static void assignment(u8 declare)
{
    u8 ref=declare && take('*');
    u16 a=declare ? variable(1) : address();
    if (error) return;
    if (declare && take('[')) {
        u16 n=0;
        for (u8 i=0;i<nconst;i++) if (word(constants[i].name)) { n=constants[i].value; break; }
        if (!n) n=decimal_value();
        need(']');
        if (!n || n>1024 || ref) { error=BAD_NUMBER; return; }
        /* Jump over inline array storage. Clear it on every invocation. */
        spans[nvars-1]=n;
        u16 base=0xc000+used+4;
        jump(base+2*n);
        for (u16 i=0;i<n && !error;i++) emit(0);
        load(0,base); emit(010037); emit(a);
        load(1,n); emit(05020); emit(077102); /* CLR (R0)+; SOB R1 */
        return;
    }
    if (!a) emit(010046);
    need('=');
    if (ref) {
        u16 count=0;
        u8 scalar=take('&');
        u16 b=lookup(0,&count);
        if (error || a==b || scalar==!!count) { error=SYNTAX; return; }
        spans[nvars-1]=count ? count : 1;
        if (scalar) load(0,b);
        else { emit(013700); emit(b); }
    } else expression();
    if (a) { emit(010037); emit(a); }
    else { emit(012601); emit(010011); } /* MOV (SP)+,R1; MOV R0,(R1) */
}
static void atom(void)
{
    static const char *const fn[]={"neon_ram","neon_free","neon_version","neon_tasks","neon_slots","neon_ticks"};
    static const u8 call[]={2,2,1,1,25,29}, result[]={1,2,1,3,2,1};
    skip();
    if (digit(*src)) { load(0,decimal_value()); return; }
    for (u8 i=0;i<nconst;i++)
        if (word(constants[i].name)) { load(0,constants[i].value); return; }
    for (u8 i=0;i<sizeof(call);++i) {
        if (!word(fn[i])) continue;
        need('('); need(')');
        trap(call[i]);
        emit(010000+64*result[i]); /* MOV Rn,R0 */
        if (i<2) { emit(06300); emit(06300); emit(06300); }
        return;
    }
    if (sdk_builtin() || call_user()) return;
    u16 a=address();
    if (a) { emit(013700); emit(a); } else emit(011000);
}
static u8 rank(u8 op)
{
    return op=='(' ? 0 : (op=='*' || op=='/' || op=='%') ? 3 : op=='~' ? 4 : 2;
}
static void reduce(u8 op)
{
    if (op=='~') { emit(05400); return; }
    emit(012601); /* MOV (SP)+,R1 */
    if (op=='/' || op=='%') {
        /* DIV needs the signed dividend in an even:odd register pair.
           Never present the processor with a zero divisor. */
        emit(05700); emit(01005); load(1,1); trap(21);
        emit(010103); emit(06702); emit(071200);
        emit(op=='/' ? 010200 : 010300);
    } else if (op=='+') emit(060100);
    else {
        if (op=='-') emit(0160001);
        else emit(070100); /* MUL R0,R1, low word */
        emit(010100);
    }
}
static void expression(void)
{
    u8 stack[12], n=0, operand=1;
    while (!error) {
        skip();
        char c=*src;
        if (operand) {
            if (c=='(' || c=='-') {
                if (n==12) { error=TOO_DEEP; break; }
                stack[n++]=c=='-' ? '~' : '(';
                ++src;
            } else { atom(); operand=0; }
        } else if (c==')') {
            while (n && stack[n-1]!='(') reduce(stack[--n]);
            if (!n) return;
            --n; ++src;
        } else if (c=='+' || c=='-' || c=='*' || c=='/' || c=='%') {
            while (n && rank(stack[n-1])>=rank(c)) reduce(stack[--n]);
            if (n==12) { error=TOO_DEEP; break; }
            emit(010046); /* MOV R0,-(SP) */
            stack[n++]=c; ++src; operand=1;
        } else {
            while (n && stack[n-1]!='(') reduce(stack[--n]);
            if (n) error=SYNTAX;
            return;
        }
    }
}
static void condition(u8 loop)
{
    if (depth==8) { error=TOO_DEEP; return; }
    Frame *f=&frames[depth++];
    f->head=used;
    f->type=loop;
    /* A backwards edge must always yield, including empty while bodies. */
    if (loop) trap(20);
    if (loop!=3) need('(');
    expression();
    u16 branch;
    if (take('<')) branch=take('=') ? 03400 : 02400; /* BLT */
    else if (take('>')) branch=take('=') ? 02000 : 03000;
    else if (take('=')) { need('='); branch=01400; }
    else if (take('!')) { need('='); branch=01000; }
    else { error=SYNTAX; return; }
    emit(010046); expression();
    emit(012601); emit(020100); /* CMP R1,R0 */
    emit(branch+2); f->patch=used+2; jump(0);
    if (loop==3) {
        /* First pass skips the update; back edge runs it before yielding. */
        need(';');
        u16 body=used+2, test=f->head;
        jump(0); f->head=used;
        u16 slot=variable(0);
        if (take('+')) { need('+'); emit(05237); emit(slot); }
        else if (take('-')) { need('-'); emit(05337); emit(slot); }
        else { need('='); expression(); emit(010037); emit(slot); }
        jump(0xc000+test); patch(body,0xc000+used);
    }
    need(')'); need('{');
}
static void assembly(void)
{
    static const char *const ops[]={"inc","dec","asl","asr","neg","com","swab","clr","adc","sbc","ror","rol"};
    static const u16 codes[]={05200,05300,06300,06200,05400,05100,0300,05000,05500,05600,06000,06100};
    word("volatile"); need('('); need('"');
    if (word("nop")) { need('"'); need(')'); emit(0240); return; }
    u8 i=0;
    while (i<12 && !word(ops[i])) ++i;
    if (i==12) { error=BAD_ASM; return; }
    need('%'); need('0'); need('"'); need(':'); need('"'); need('+'); need('r'); need('"');
    need('(');
    u16 a=variable(0);
    need(')'); need(')');
    emit(013700); emit(a); emit(codes[i]); emit(010037); emit(a);
}
static void put_byte(u8 b)
{
    if (used>=NC_MAX) { error=TOO_BIG; return; }
#ifdef NCC_HOST
    object[used]=b;
#else
    if (bank_write(NCC_OWNER,output,used,&b,1)) error=TOO_BIG;
#endif
    ++used;
}
static void literal(u8 print)
{
    need('"');
    u16 start=used;
    emit(0);
    while (*src && *src!='"' && !error) {
        u8 b=*src++;
        if (b=='\\') {
            b=*src;
            if (b=='n') b=10;
            else if (b!='\\' && b!='"') { error=BAD_CHAR; break; }
            ++src;
        } else if (b<32) { error=BAD_CHAR; break; }
        put_byte(b);
    }
    if (error) return;
    need('"');
    if (!print) put_byte(0);
    u16 n=used-start-2;
    if (used&1) put_byte(0);
    patch(start,0400+(n+1)/2);
    if (print) { load(1,0xc000+start+2); load(2,n); trap(19); }
    else load(0,0xc000+start+2);
}
static u8 sdk_builtin(void)
{
    static const struct { const char *name; u8 op,count,string; } table[]={
#define NEON_CALL(name,op,count,string) {"neon_" #name,op,count,string},
#include "calls.h"
#undef NEON_CALL
    };
    for (u8 i=0;i<sizeof(table)/sizeof(table[0]);++i) {
        if (!word(table[i].name)) continue;
        u8 argc=table[i].count;
        /* Keep stack use bounded on the 16-bit host. Zero-argument
           queries may appear inside arguments of another call. */
        if (argc && in_args) { error=TOO_DEEP; return 1; }
        need('(');
        if (argc) in_args=1;
        for (u8 j=1;j<=argc && !error;++j) {
            if (j!=1) need(',');
            if (j==table[i].string) literal(0);
            else expression();
            emit(010046); /* MOV R0,-(SP) */
        }
        if (argc) in_args=0;
        need(')');
        if (!error) {
            while (argc) emit(012600+argc--); /* MOV (SP)+,Rn */
            u8 op=table[i].op;
            if (op>=71) rights|=64;
            else if ((op>=42 && op<=49) || (op>=61 && op<=66)) rights|=32;
            else if (op!=51 && (op<58 || op>60)) rights|=16;
            trap(table[i].op); emit(010100);
        }
        return 1;
    }
    return 0;
}
static u8 compile_line(const char *s)
{
    u16 count=0;
    src=s;
    while (s[count]) {
        u8 c=s[count++];
        if ((c<32 && c!=9) || c==127) return BAD_CHAR;
        if (count>NC_LINE) return LINE_LONG;
    }
    skip();
    if (!*src || (src[0]=='/' && src[1]=='/')) return OK;
    if (!phase) {
        if (same(src,"#include \"neon.h\"")) return OK;
        if (word("#define")) {
            if (nconst==8) return TOO_DEEP;
            if (!identifier(constants[nconst].name)) return error;
            constants[nconst++].value=decimal_value();
            skip();
            if (error) return error;
            return !*src || (src[0]=='/' && src[1]=='/') ? OK : SYNTAX;
        }
        if (!word("int")) return SYNTAX;
        scope=nvars;
        helper=!word("main");
        if (helper) {
            if (defined==6) return TOO_DEEP;
            if (!defined) jump(0);
            Function *f=&functions[defined];
            f->entry=0xc000+used; f->first=scope; f->argc=0;
            if (!identifier(f->name)) return error;
            need('(');
            if (word("void")) need(')');
            else if (!take(')')) {
                do {
                    if (!word("int")) return SYNTAX;
                    if (++f->argc>4) return TOO_DEEP;
                    variable(1);
                } while (take(','));
                need(')');
            }
        } else {
            if (defined) patch(60,0xc000+used);
            need('('); word("void"); need(')');
        }
        need('{'); phase=1;
    } else if (phase==3) return SYNTAX;
    else if (take('}')) {
        if (!depth) {
            if (phase!=2) return INCOMPLETE;
            if (helper) { ++defined; phase=0; } else phase=3;
        } else {
            Frame *f=&frames[--depth];
            if (f->type==3) nvars=f->locals;
            if (f->type&1) jump(0xc000+f->head);
            if (word("else")) {
                if (f->type) return BAD_BRACE;
                need('{'); jump(0);
                patch(f->patch,0xc000+used);
                f->patch=used-2; f->type=2; ++depth;
            } else patch(f->patch,0xc000+used);
        }
    } else if (phase==2) return BAD_BRACE;
    else if (word("if")) condition(0);
    else if (word("while")) condition(1);
    else if (word("for")) {
        need('(');
        u8 locals=nvars;
        u16 slot=variable(word("int"));
        need('='); expression(); emit(010037); emit(slot); need(';');
        condition(3);
        if (!error) frames[depth-1].locals=locals;
    }
    else {
        if (word("return")) {
            if (depth) return BAD_BRACE;
            expression();
            if (helper) emit(0207); /* RTS PC */
            else { emit(010001); trap(21); }
            phase=2;
        } else if (word("neon_print")) { need('('); literal(1); need(')'); }
        else if (sdk_builtin() || call_user()) { /* discard the return value */ }
        else if (word("neon_yield")) { need('('); need(')'); trap(20); }
        else if (word("asm") || word("__asm__")) assembly();
        else {
            u8 fn=word("neon_number") ? 28 : word("neon_bar") ? 31 :
                  word("neon_sleep") ? 22 : word("neon_note") ? 30 : 0;
            if (fn) {
                need('('); expression(); need(')'); emit(010001); trap(fn);
            } else {
                u8 declare=word("int");
                if (declare && depth) return BAD_BRACE;
                assignment(declare);
            }
        }
        need(';');
    }
    if (error) return error;
    skip();
    return !*src || (src[0]=='/' && src[1]=='/') ? OK : SYNTAX;
}
#endif
#endif
