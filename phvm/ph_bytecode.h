/* ph_bytecode.h — phVM bytecode instruction set
 *
 * File format (.pbc):
 *   [4]  magic  "PHBC"
 *   [1]  version = 1
 *   [2]  const_count    — number of constant pool entries
 *   [4]  code_len       — number of bytes in code section
 *   [4]  entry          — byte offset of entry point in code
 *   then: constant pool entries (variable length)
 *   then: code bytes
 *
 * Constant pool entry:
 *   [1]  type:  CONST_INT=0  CONST_FLOAT=1  CONST_STR=2
 *   then:
 *     INT:   [8] int64_t value
 *     FLOAT: [8] double  value
 *     STR:   [2] uint16_t len, [len] bytes (no NUL)
 *
 * The VM is stack-based.  Each instruction is 1 byte opcode + optional
 * inline operand bytes (see table below).
 *
 * Value stack: holds ph_val_t (tagged union: int64 | double | string ptr | nil)
 * Call stack:  separate array of call frames (locals, return ip, base pointer)
 */
#pragma once
#include <stdint.h>

/* ── Constant pool ──────────────────────────────────────────────────── */
#define CONST_INT    0
#define CONST_FLOAT  1
#define CONST_STR    2

/* ── Opcodes ────────────────────────────────────────────────────────── */
/* Notation: (n) = n inline bytes follow the opcode byte              */

#define OP_NOP        0x00   /* no-op                                   */

/* Constants */
#define OP_PUSH_CONST 0x01   /* (2) push constant[uint16 index]         */
#define OP_PUSH_INT   0x02   /* (8) push immediate int64                */
#define OP_PUSH_NIL   0x03   /* push nil                                */
#define OP_PUSH_TRUE  0x04   /* push int 1                              */
#define OP_PUSH_FALSE 0x05   /* push int 0                              */

/* Locals */
#define OP_LOAD       0x10   /* (1) push locals[uint8 slot]             */
#define OP_STORE      0x11   /* (1) pop → locals[uint8 slot]            */
#define OP_LOAD_W     0x12   /* (2) push locals[uint16 slot]  (>255)    */
#define OP_STORE_W    0x13   /* (2) pop → locals[uint16 slot]           */

/* Arithmetic (pop 2, push 1) */
#define OP_ADD        0x20
#define OP_SUB        0x21
#define OP_MUL        0x22
#define OP_DIV        0x23
#define OP_MOD        0x24
#define OP_NEG        0x25   /* unary negate (pop 1, push 1)            */

/* Comparison (pop 2, push int 0 or 1) */
#define OP_EQ         0x30
#define OP_NEQ        0x31
#define OP_LT         0x32
#define OP_LE         0x33
#define OP_GT         0x34
#define OP_GE         0x35

/* Logic */
#define OP_AND        0x38
#define OP_OR         0x39
#define OP_NOT        0x3A   /* unary (pop 1, push 1)                   */

/* Stack manipulation */
#define OP_POP        0x40   /* discard top                             */
#define OP_DUP        0x41   /* duplicate top                           */
#define OP_SWAP       0x42   /* swap top two                            */

/* Control flow — all offsets are int16_t relative to NEXT instruction */
#define OP_JMP        0x50   /* (2) unconditional jump                  */
#define OP_JT         0x51   /* (2) jump if top != 0  (pops)            */
#define OP_JF         0x52   /* (2) jump if top == 0  (pops)            */

/* Functions */
#define OP_CALL       0x60   /* (2)(1) call const[fn_idx], argc         */
#define OP_RET        0x61   /* return top of stack                     */
#define OP_RET_NIL    0x62   /* return nil                              */

/* Builtins (no call frame overhead) */
#define OP_BUILTIN    0x70   /* (1) call builtin[uint8 id]              */

/* String */
#define OP_CONCAT     0x80   /* pop 2 strings, push concatenated        */
#define OP_STR_LEN    0x81   /* pop string, push length as int          */

/* Array */
#define OP_ARRAY_NEW  0x90   /* (2) create array of uint16 initial size */
#define OP_ARRAY_GET  0x91   /* pop idx, pop arr, push arr[idx]         */
#define OP_ARRAY_SET  0x92   /* pop val, pop idx, pop arr               */
#define OP_ARRAY_LEN  0x93   /* pop arr, push length                    */
#define OP_ARRAY_PUSH 0x94   /* pop val, pop arr, append                */

#define OP_HALT       0xFF   /* stop execution                          */

/* ── Builtin IDs (OP_BUILTIN operand) ──────────────────────────────── */
#define BI_PRINT      0x00   /* print(val)     — pop 1, print + newline */
#define BI_PRINT_NL   0x01   /* println()      — print newline          */
#define BI_INPUT      0x02   /* input()        — push string from stdin */
#define BI_INT        0x03   /* int(val)       — convert to int         */
#define BI_FLOAT      0x04   /* float(val)     — convert to float       */
#define BI_STR        0x05   /* str(val)       — convert to string      */
#define BI_TYPE       0x06   /* type(val)      — push type name string  */
#define BI_EXIT       0x07   /* exit(code)     — pop int, exit          */
#define BI_ASSERT     0x08   /* assert(val)    — abort if false         */
#define BI_SQRT       0x09   /* sqrt(float)                             */
#define BI_ABS        0x0A   /* abs(val)                                */

/* ── .pbc file magic ────────────────────────────────────────────────── */
#define PBC_MAGIC     "PHBC"
#define PBC_VERSION   1

/* ── Value types ────────────────────────────────────────────────────── */
#define VAL_NIL    0
#define VAL_INT    1
#define VAL_FLOAT  2
#define VAL_STR    3   /* heap-allocated, NUL-terminated                */
#define VAL_ARRAY  4   /* ph_array_t*                                   */
#define VAL_FN     5   /* code offset of a function                     */

/* ── Constant pool entry ────────────────────────────────────────────── */
typedef struct {
    uint8_t type;
    union {
        int64_t  i;
        double   f;
        char    *s;
        uint32_t fn_offset;
    };
} ph_const_t;
