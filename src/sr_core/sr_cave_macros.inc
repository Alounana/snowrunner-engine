/*
 * sr_cave_macros.inc — Shared GAS Intel-syntax code cave template macros
 * Zero COFF relocations: emits raw bytes into .rdata$cblob / .rdata$cdesc / .rdata$crel.
 */
#ifndef SR_CAVE_BLOB_SEC
#define SR_CAVE_BLOB_SEC .rdata$cblob
#endif
#ifndef SR_CAVE_DESC_SEC
#define SR_CAVE_DESC_SEC .rdata$cdesc
#endif
#ifndef SR_CAVE_REL_SEC
#define SR_CAVE_REL_SEC  .rdata$crel
#endif
#ifndef SR_CAVE_BLOB_SYM
#define SR_CAVE_BLOB_SYM g_cave_blob_begin
#endif

.macro SR_CAVE_SECTION_BEGIN prefix
.section SR_CAVE_BLOB_SEC, "dr"
.globl \prefix\()_blob_begin
\prefix\()_blob_begin:

.section SR_CAVE_DESC_SEC, "dr"
.balign 4
.globl \prefix\()_descs_begin
\prefix\()_descs_begin:

.section SR_CAVE_REL_SEC, "dr"
.balign 4
.globl \prefix\()_relocs_begin
\prefix\()_relocs_begin:
.endm

.macro SR_CAVE_SECTION_END prefix
.section SR_CAVE_DESC_SEC, "dr"
.globl \prefix\()_descs_end
\prefix\()_descs_end:

.section SR_CAVE_REL_SEC, "dr"
.globl \prefix\()_relocs_end
\prefix\()_relocs_end:
.endm

.macro CAVE_BEGIN id
.section SR_CAVE_BLOB_SEC, "dr"
.balign 4
.set _cid, \id
88:
.endm

.macro CAVE_END
89:
.pushsection SR_CAVE_DESC_SEC, "dr"
    .short _cid
    .short (89b - 88b)
    .long  (88b - SR_CAVE_BLOB_SYM)
.popsection
.endm

.macro REL_RIP32 tid, imm_tail, instr:vararg
    \instr
99:
.pushsection SR_CAVE_REL_SEC, "dr"
    .short _cid
    .short (99b - 88b) - 4 - (\imm_tail)
    .short (99b - 88b)
    .byte  1
    .byte  \tid
.popsection
.endm

.macro REL_JMP32 tid
    .byte 0xE9
    .long 0
99:
.pushsection SR_CAVE_REL_SEC, "dr"
    .short _cid
    .short (99b - 88b) - 4
    .short (99b - 88b)
    .byte  1
    .byte  \tid
.popsection
.endm

.macro REL_CALL32 tid
    .byte 0xE8
    .long 0
99:
.pushsection SR_CAVE_REL_SEC, "dr"
    .short _cid
    .short (99b - 88b) - 4
    .short (99b - 88b)
    .byte  1
    .byte  \tid
.popsection
.endm

.macro REL_ABS64_RAX tid
    movabs rax, 0
99:
.pushsection SR_CAVE_REL_SEC, "dr"
    .short _cid
    .short (99b - 88b) - 8
    .short (99b - 88b)
    .byte  2
    .byte  \tid
.popsection
.endm
