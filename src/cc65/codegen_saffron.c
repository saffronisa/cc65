/*****************************************************************************/
/*                                                                           */
/*                         codegen_saffron.c                                 */
/*                                                                           */
/*                   Saffron ISA 2026.6.1 code generator                         */
/*                                                                           */
/* Pipeline: cc65 -> Saffron assembly text (vasm syntax) -> vasm -> ELF     */
/*                                                                           */
/* ABI register mapping:                                                     */
/*   r0  = zero (hardwired)                                                  */
/*   r1  = ra  (return address, written by CALL)                            */
/*   r2  = sp  (C stack pointer, native PUSH/POP)                           */
/*   r3  = a0  (first call arg / caller return)                              */
/*   r8  = primary accumulator (current value / function return)             */
/*   r9  = secondary (popped TOS operand)                                    */
/*   r10-r15 = scratch temporaries                                           */
/*   r16 = frame pointer (callee-saved)                                      */
/*   r17-r27 = callee-saved / cc65 register variables                       */
/*                                                                           */
/*****************************************************************************/

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* common */
#include "check.h"
#include "version.h"
#include "xsprintf.h"

/* cc65 */
#include "asmlabel.h"
#include "codeseg.h"
#include "codegen.h"
#include "dataseg.h"
#include "error.h"
#include "global.h"
#include "litpool.h"
#include "segments.h"
#include "stackptr.h"
#include "codegen_saffron.h"



/*****************************************************************************/
/*                           Local helpers                                   */
/*****************************************************************************/

/* Number of bytes in each size class */
static const char* SzSuffix (unsigned Flags)
{
    switch (Flags & CF_TYPEMASK) {
        case CF_CHAR:   return "8";
        case CF_INT:    return "16";
        case CF_LONG:   return "32";
        default:        return "64";
    }
}

/* Byte size of a cc65 type */
static unsigned SzBytes (unsigned Flags)
{
    switch (Flags & CF_TYPEMASK) {
        case CF_CHAR:   return 1;
        case CF_INT:    return 2;
        case CF_LONG:   return 4;
        default:        return 8;
    }
}

/* Generate a label name string for Flags/Label/Offs into a static buffer */
static const char* SaffronLabelName (unsigned Flags, uintptr_t Label, long Offs)
{
    static char Buf[256];

    switch (Flags & CF_ADDRMASK) {
        case CF_IMM:
            xsprintf (Buf, sizeof(Buf), "%lu", (unsigned long)(Offs));
            break;
        case CF_STATIC:
            if (Offs)
                xsprintf (Buf, sizeof(Buf), "%s%+ld", LocalDataLabelName(Label), Offs);
            else
                xsprintf (Buf, sizeof(Buf), "%s", LocalDataLabelName(Label));
            break;
        case CF_EXTERNAL:
            if (Offs)
                xsprintf (Buf, sizeof(Buf), "_%s%+ld", (char*)Label, Offs);
            else
                xsprintf (Buf, sizeof(Buf), "_%s", (char*)Label);
            break;
        case CF_LITERAL:
            if (Offs)
                xsprintf (Buf, sizeof(Buf), "%s%+ld", PooledLiteralLabelName(Label), Offs);
            else
                xsprintf (Buf, sizeof(Buf), "%s", PooledLiteralLabelName(Label));
            break;
        case CF_ABSOLUTE:
            xsprintf (Buf, sizeof(Buf), "%lu", (unsigned long)(Label + Offs));
            break;
        default:
            xsprintf (Buf, sizeof(Buf), "?label?");
            break;
    }
    return Buf;
}

/* Emit a two-instruction 48-bit address load into a register.
** For userspace ELF, two instructions cover the full address range. */
static void EmitAddrLoad (const char* reg, const char* label)
{
    AddCodeLine ("ldiu\t%s, #%s", reg, label);
    AddCodeLine ("ldiuh\t%s, #(%s >> 24)", reg, label);
}

/* Emit a 64-bit immediate into r8 (primary).
** Values ≤ 24-bit signed fit in a single LDI. Larger values need LDI+LDIH. */
static void EmitImm64 (unsigned long val)
{
    long sv = (long)val;
    if (sv >= -(1L << 23) && sv < (1L << 23)) {
        AddCodeLine ("ldi\t" SAF_REG_PRI ", #%ld", sv);
    } else {
        AddCodeLine ("ldi\t" SAF_REG_PRI ", #%ld", sv & 0xFFFFFF);
        AddCodeLine ("ldih\t" SAF_REG_PRI ", #%ld", (sv >> 24) & 0xFFFFFF);
    }
}

/* Saved funcargs from g_enter, used by g_leave */
static int Saffron_funcargs = 0;



/*****************************************************************************/
/*                       Preamble and segment control                        */
/*****************************************************************************/

void Saffron_g_preamble (void)
{
    AddTextLine ("; Saffron ISA 2026.6.1 -- generated by cc65 v%s",
                 GetVersionAsString ());
    AddTextLine ("; vasm syntax: assemble with vasmSAFFRON_elf -Felf");
    AddTextLine ("");
    /* No .setcpu/.smart/.importzp needed for vasm Saffron backend */
}

void Saffron_g_fileinfo (const char* Name, unsigned long Size, unsigned long MTime)
{
    /* Emit a comment with source file info for debugging */
    AddTextLine ("; File: %s  size=%lu  mtime=%lu", Name, Size, MTime);
}

void Saffron_g_userodata (void)
{
    UseDataSeg (SEG_RODATA);
    AddTextLine (".section .rodata");
}

void Saffron_g_usedata (void)
{
    UseDataSeg (SEG_DATA);
    AddTextLine (".section .data");
}

void Saffron_g_usebss (void)
{
    UseDataSeg (SEG_BSS);
    AddTextLine (".section .bss");
}

void Saffron_g_segname (segment_t Seg)
{
    /* Emit a section switch directive */
    switch (Seg) {
        case SEG_CODE:   AddTextLine (".section .text");   break;
        case SEG_RODATA: AddTextLine (".section .rodata"); break;
        case SEG_DATA:   AddTextLine (".section .data");   break;
        case SEG_BSS:    AddTextLine (".section .bss");    break;
        default:         break;
    }
}



/*****************************************************************************/
/*                              Label definitions                            */
/*****************************************************************************/

void Saffron_g_defcodelabel (unsigned label)
{
    /* Add to CodeSeg so GetCodePos/MoveCode tracks this position correctly */
    CS_AddLabel (CS->Code, LocalLabelName (label));
}

void Saffron_g_defdatalabel (unsigned label)
{
    AddDataLine ("%s:", LocalDataLabelName (label));
}

void Saffron_g_defgloblabel (const char* Name)
{
    AddDataLine ("_%s:", Name);
}

void Saffron_g_defliterallabel (unsigned label)
{
    AddDataLine ("%s:", PooledLiteralLabelName (label));
}

void Saffron_g_aliasliterallabel (unsigned label, unsigned baselabel, long offs)
{
    /* vasm supports EQU via = operator */
    AddDataLine ("%s = %s+%ld",
                 PooledLiteralLabelName (label),
                 PooledLiteralLabelName (baselabel),
                 offs);
}

void Saffron_g_defexport (const char* Name, int ZP)
{
    /* ZP has no meaning for Saffron (no zero page) */
    (void)ZP;
    AddTextLine (".global _%s", Name);
}

void Saffron_g_defimport (const char* Name, int ZP)
{
    (void)ZP;
    AddTextLine (".extern _%s", Name);
}

void Saffron_g_importstartup (void)
{
    AddTextLine (".extern __STARTUP__");
}

void Saffron_g_importmainargs (void)
{
    AddTextLine (".extern _initmainargs");
}



/*****************************************************************************/
/*                            Type conversion                                */
/*****************************************************************************/

void Saffron_g_toslong (unsigned flags)
{
    /* Sign/zero extend primary (r8) to 32 bits.
    ** On Saffron the register already holds the full value; we just mask. */
    if (flags & CF_UNSIGNED) {
        /* Zero-extend: mask to 32 bits */
        AddCodeLine ("and.64\t" SAF_REG_PRI ", " SAF_REG_PRI ", #0xFFFFFFFF");
    } else {
        /* Sign-extend from 16-bit: left shift 48, arithmetic right shift 48 */
        AddCodeLine ("shl.64\t" SAF_REG_PRI ", " SAF_REG_PRI ", #48");
        AddCodeLine ("sar.64\t" SAF_REG_PRI ", " SAF_REG_PRI ", #48");
    }
}

void Saffron_g_tosint (unsigned flags)
{
    if (flags & CF_UNSIGNED) {
        AddCodeLine ("and.64\t" SAF_REG_PRI ", " SAF_REG_PRI ", #0xFFFF");
    } else {
        AddCodeLine ("shl.64\t" SAF_REG_PRI ", " SAF_REG_PRI ", #48");
        AddCodeLine ("sar.64\t" SAF_REG_PRI ", " SAF_REG_PRI ", #48");
    }
}

void Saffron_g_regint (unsigned from)
{
    (void)from;
    /* Primary already holds the value; nothing to do on Saffron */
}

void Saffron_g_reglong (unsigned from)
{
    (void)from;
}

unsigned Saffron_g_typeadjust (unsigned lhs, unsigned rhs)
{
    /* Return the wider type, same as the default cc65 logic */
    unsigned lt = lhs & CF_TYPEMASK;
    unsigned rt = rhs & CF_TYPEMASK;
    if (lt < rt) return (lhs & ~CF_TYPEMASK) | rt;
    return lhs;
}

unsigned Saffron_g_typecast (unsigned to, unsigned from)
{
    (void)from;
    return to;
}

void Saffron_g_scale (unsigned flags, long val)
{
    if (val > 0) {
        AddCodeLine ("shl.%s\t" SAF_REG_PRI ", " SAF_REG_PRI ", #%ld",
                     SzSuffix(flags), val);
    } else if (val < 0) {
        if (flags & CF_UNSIGNED)
            AddCodeLine ("shr.%s\t" SAF_REG_PRI ", " SAF_REG_PRI ", #%ld",
                         SzSuffix(flags), -val);
        else
            AddCodeLine ("sar.%s\t" SAF_REG_PRI ", " SAF_REG_PRI ", #%ld",
                         SzSuffix(flags), -val);
    }
}



/*****************************************************************************/
/*                          Function entry and exit                          */
/*****************************************************************************/

void Saffron_g_enter (unsigned flags, unsigned argsize)
{
    if ((flags & CF_FIXARGC) != 0) {
        Saffron_funcargs = (int)argsize;
    } else {
        Saffron_funcargs = -1;
    }

    /* Save frame pointer and establish new frame */
    AddCodeLine ("push\t" SAF_REG_FP);
    AddCodeLine ("mov\t" SAF_REG_FP ", " SAF_REG_SP);
}

void Saffron_g_leave (int DoCleanup)
{
    if (DoCleanup) {
        unsigned ToDrop = (unsigned)-StackPtr;
        unsigned Total  = ToDrop + (Saffron_funcargs >= 0 ? (unsigned)Saffron_funcargs : 0);
        if (Total > 0) {
            AddCodeLine ("add.64\t" SAF_REG_SP ", " SAF_REG_SP ", #%u", Total);
        }
    }
    /* Restore frame pointer and return */
    AddCodeLine ("mov\t" SAF_REG_SP ", " SAF_REG_FP);
    AddCodeLine ("pop\t" SAF_REG_FP);
    AddCodeLine ("ret");
}



/*****************************************************************************/
/*                           Register variables                              */
/*****************************************************************************/

void Saffron_g_swap_regvars (int StackOffs, int RegOffs, unsigned Bytes)
{
    Internal ("Saffron: g_swap_regvars not implemented");
    (void)StackOffs; (void)RegOffs; (void)Bytes;
}

void Saffron_g_save_regvars (int RegOffs, unsigned Bytes)
{
    Internal ("Saffron: g_save_regvars not implemented");
    (void)RegOffs; (void)Bytes;
}

void Saffron_g_restore_regvars (int StackOffs, int RegOffs, unsigned Bytes)
{
    Internal ("Saffron: g_restore_regvars not implemented");
    (void)StackOffs; (void)RegOffs; (void)Bytes;
}



/*****************************************************************************/
/*                            Load operations                                */
/*****************************************************************************/

void Saffron_g_getimmed (unsigned Flags, uintptr_t Val, long Offs)
{
    if (Flags & CF_CONST) {
        EmitImm64 ((unsigned long)(Val + Offs));
    } else {
        /* Address of a label — load its address */
        const char* lbuf = SaffronLabelName (Flags, Val, Offs);
        EmitAddrLoad (SAF_REG_PRI, lbuf);
    }
}

void Saffron_g_getstatic (unsigned Flags, uintptr_t Label, long Offs)
{
    const char* lbuf = SaffronLabelName (Flags, Label, Offs);
    /* Load address of variable into r10, then load value */
    EmitAddrLoad (SAF_REG_TMP0, lbuf);
    AddCodeLine ("ld.%s\t" SAF_REG_PRI ", [" SAF_REG_TMP0 "]", SzSuffix(Flags));
}

void Saffron_g_getlocal (unsigned Flags, int Offs)
{
    /* Locals are at [fp + offset]; StackPtr is negative of current depth */
    int FPOffs = Offs - StackPtr;  /* offset from frame pointer */
    if (FPOffs == 0) {
        AddCodeLine ("ld.%s\t" SAF_REG_PRI ", [" SAF_REG_FP "]", SzSuffix(Flags));
    } else {
        AddCodeLine ("ld.%s\t" SAF_REG_PRI ", [" SAF_REG_FP " + %d]", SzSuffix(Flags), FPOffs);
    }
}

void Saffron_g_getind (unsigned Flags, unsigned Offs)
{
    /* Primary holds a pointer; load through it */
    if (Offs == 0) {
        AddCodeLine ("ld.%s\t" SAF_REG_PRI ", [" SAF_REG_PRI "]", SzSuffix(Flags));
    } else {
        AddCodeLine ("ld.%s\t" SAF_REG_PRI ", [" SAF_REG_PRI " + %u]", SzSuffix(Flags), Offs);
    }
}

void Saffron_g_leasp (int Offs)
{
    /* Load effective address of a local (sp + Offs) into primary */
    int FPOffs = Offs - StackPtr;
    if (FPOffs == 0) {
        AddCodeLine ("mov\t" SAF_REG_PRI ", " SAF_REG_FP);
    } else {
        AddCodeLine ("add.64\t" SAF_REG_PRI ", " SAF_REG_FP ", #%d", FPOffs);
    }
}

void Saffron_g_leavariadic (int Offs)
{
    /* Load EA of variadic arg area */
    int FPOffs = Offs - StackPtr;
    AddCodeLine ("add.64\t" SAF_REG_PRI ", " SAF_REG_FP ", #%d", FPOffs);
}



/*****************************************************************************/
/*                            Store operations                               */
/*****************************************************************************/

void Saffron_g_putstatic (unsigned flags, uintptr_t label, long offs)
{
    const char* lbuf = SaffronLabelName (flags, label, offs);
    EmitAddrLoad (SAF_REG_TMP0, lbuf);
    AddCodeLine ("st.%s\t[" SAF_REG_TMP0 "], " SAF_REG_PRI, SzSuffix(flags));
}

void Saffron_g_putlocal (unsigned Flags, int Offs, long Val)
{
    int FPOffs = Offs - StackPtr;
    if (Flags & CF_CONST) {
        EmitImm64 ((unsigned long)Val);
    }
    if (FPOffs == 0) {
        AddCodeLine ("st.%s\t[" SAF_REG_FP "], " SAF_REG_PRI, SzSuffix(Flags));
    } else {
        AddCodeLine ("st.%s\t[" SAF_REG_FP " + %d], " SAF_REG_PRI, SzSuffix(Flags), FPOffs);
    }
}

void Saffron_g_putind (unsigned flags, unsigned offs)
{
    /* Primary = value to store; secondary = pointer */
    if (offs == 0) {
        AddCodeLine ("st.%s\t[" SAF_REG_SEC "], " SAF_REG_PRI, SzSuffix(flags));
    } else {
        AddCodeLine ("st.%s\t[" SAF_REG_SEC " + %u], " SAF_REG_PRI, SzSuffix(flags), offs);
    }
}



/*****************************************************************************/
/*                         Compound assignment helpers                       */
/*****************************************************************************/

void Saffron_g_addlocal (unsigned flags, int offs)
{
    /* Add local at offs to primary */
    int FPOffs = offs - StackPtr;
    AddCodeLine ("ld.%s\t" SAF_REG_SEC ", [" SAF_REG_FP " + %d]", SzSuffix(flags), FPOffs);
    AddCodeLine ("add.%s\t" SAF_REG_PRI ", " SAF_REG_PRI ", " SAF_REG_SEC, SzSuffix(flags));
}

void Saffron_g_addstatic (unsigned flags, uintptr_t label, long offs)
{
    const char* lbuf = SaffronLabelName (flags, label, offs);
    EmitAddrLoad (SAF_REG_TMP0, lbuf);
    AddCodeLine ("ld.%s\t" SAF_REG_SEC ", [" SAF_REG_TMP0 "]", SzSuffix(flags));
    AddCodeLine ("add.%s\t" SAF_REG_PRI ", " SAF_REG_PRI ", " SAF_REG_SEC, SzSuffix(flags));
}

void Saffron_g_addeqstatic (unsigned flags, uintptr_t label, long offs, unsigned long val)
{
    /* Load static, add val (or primary if not const), store back, leave result in primary */
    const char* lbuf = SaffronLabelName (flags, label, offs);
    EmitAddrLoad (SAF_REG_TMP0, lbuf);
    AddCodeLine ("ld.%s\t" SAF_REG_PRI ", [" SAF_REG_TMP0 "]", SzSuffix(flags));
    if (flags & CF_CONST) {
        AddCodeLine ("add.%s\t" SAF_REG_PRI ", " SAF_REG_PRI ", #%lu", SzSuffix(flags), val);
    } else {
        AddCodeLine ("add.%s\t" SAF_REG_PRI ", " SAF_REG_PRI ", " SAF_REG_SEC, SzSuffix(flags));
    }
    EmitAddrLoad (SAF_REG_TMP1, lbuf);
    AddCodeLine ("st.%s\t[" SAF_REG_TMP1 "], " SAF_REG_PRI, SzSuffix(flags));
}

void Saffron_g_addeqlocal (unsigned flags, int offs, unsigned long val)
{
    /* Load local, add val (or primary if not const), store back, leave result in primary */
    int FPOffs = offs - StackPtr;
    if (FPOffs == 0) {
        AddCodeLine ("ld.%s\t" SAF_REG_PRI ", [" SAF_REG_FP "]", SzSuffix(flags));
        if (flags & CF_CONST)
            AddCodeLine ("add.%s\t" SAF_REG_PRI ", " SAF_REG_PRI ", #%lu", SzSuffix(flags), val);
        else
            AddCodeLine ("add.%s\t" SAF_REG_PRI ", " SAF_REG_PRI ", " SAF_REG_SEC, SzSuffix(flags));
        AddCodeLine ("st.%s\t[" SAF_REG_FP "], " SAF_REG_PRI, SzSuffix(flags));
    } else {
        AddCodeLine ("ld.%s\t" SAF_REG_PRI ", [" SAF_REG_FP " + %d]", SzSuffix(flags), FPOffs);
        if (flags & CF_CONST)
            AddCodeLine ("add.%s\t" SAF_REG_PRI ", " SAF_REG_PRI ", #%lu", SzSuffix(flags), val);
        else
            AddCodeLine ("add.%s\t" SAF_REG_PRI ", " SAF_REG_PRI ", " SAF_REG_SEC, SzSuffix(flags));
        AddCodeLine ("st.%s\t[" SAF_REG_FP " + %d], " SAF_REG_PRI, SzSuffix(flags), FPOffs);
    }
}

void Saffron_g_addeqind (unsigned flags, unsigned offs, unsigned long val)
{
    /* Primary = pointer; add val to *pointer and leave result in primary */
    if (offs == 0) {
        AddCodeLine ("ld.%s\t" SAF_REG_SEC ", [" SAF_REG_PRI "]", SzSuffix(flags));
        if (flags & CF_CONST)
            AddCodeLine ("add.%s\t" SAF_REG_SEC ", " SAF_REG_SEC ", #%lu", SzSuffix(flags), val);
        else
            AddCodeLine ("add.%s\t" SAF_REG_SEC ", " SAF_REG_SEC ", " SAF_REG_PRI, SzSuffix(flags));
        AddCodeLine ("st.%s\t[" SAF_REG_PRI "], " SAF_REG_SEC, SzSuffix(flags));
    } else {
        AddCodeLine ("ld.%s\t" SAF_REG_SEC ", [" SAF_REG_PRI " + %u]", SzSuffix(flags), offs);
        if (flags & CF_CONST)
            AddCodeLine ("add.%s\t" SAF_REG_SEC ", " SAF_REG_SEC ", #%lu", SzSuffix(flags), val);
        AddCodeLine ("st.%s\t[" SAF_REG_PRI " + %u], " SAF_REG_SEC, SzSuffix(flags), offs);
    }
    AddCodeLine ("mov\t" SAF_REG_PRI ", " SAF_REG_SEC);
}

void Saffron_g_subeqstatic (unsigned flags, uintptr_t label, long offs, unsigned long val)
{
    const char* lbuf = SaffronLabelName (flags, label, offs);
    EmitAddrLoad (SAF_REG_TMP0, lbuf);
    AddCodeLine ("ld.%s\t" SAF_REG_PRI ", [" SAF_REG_TMP0 "]", SzSuffix(flags));
    if (flags & CF_CONST)
        AddCodeLine ("sub.%s\t" SAF_REG_PRI ", " SAF_REG_PRI ", #%lu", SzSuffix(flags), val);
    else
        AddCodeLine ("sub.%s\t" SAF_REG_PRI ", " SAF_REG_PRI ", " SAF_REG_SEC, SzSuffix(flags));
    EmitAddrLoad (SAF_REG_TMP1, lbuf);
    AddCodeLine ("st.%s\t[" SAF_REG_TMP1 "], " SAF_REG_PRI, SzSuffix(flags));
}

void Saffron_g_subeqlocal (unsigned flags, int offs, unsigned long val)
{
    int FPOffs = offs - StackPtr;
    if (FPOffs == 0) {
        AddCodeLine ("ld.%s\t" SAF_REG_PRI ", [" SAF_REG_FP "]", SzSuffix(flags));
        if (flags & CF_CONST)
            AddCodeLine ("sub.%s\t" SAF_REG_PRI ", " SAF_REG_PRI ", #%lu", SzSuffix(flags), val);
        else
            AddCodeLine ("sub.%s\t" SAF_REG_PRI ", " SAF_REG_PRI ", " SAF_REG_SEC, SzSuffix(flags));
        AddCodeLine ("st.%s\t[" SAF_REG_FP "], " SAF_REG_PRI, SzSuffix(flags));
    } else {
        AddCodeLine ("ld.%s\t" SAF_REG_PRI ", [" SAF_REG_FP " + %d]", SzSuffix(flags), FPOffs);
        if (flags & CF_CONST)
            AddCodeLine ("sub.%s\t" SAF_REG_PRI ", " SAF_REG_PRI ", #%lu", SzSuffix(flags), val);
        else
            AddCodeLine ("sub.%s\t" SAF_REG_PRI ", " SAF_REG_PRI ", " SAF_REG_SEC, SzSuffix(flags));
        AddCodeLine ("st.%s\t[" SAF_REG_FP " + %d], " SAF_REG_PRI, SzSuffix(flags), FPOffs);
    }
}

void Saffron_g_subeqind (unsigned flags, unsigned offs, unsigned long val)
{
    if (offs == 0) {
        AddCodeLine ("ld.%s\t" SAF_REG_SEC ", [" SAF_REG_PRI "]", SzSuffix(flags));
        if (flags & CF_CONST)
            AddCodeLine ("sub.%s\t" SAF_REG_SEC ", " SAF_REG_SEC ", #%lu", SzSuffix(flags), val);
        AddCodeLine ("st.%s\t[" SAF_REG_PRI "], " SAF_REG_SEC, SzSuffix(flags));
    } else {
        AddCodeLine ("ld.%s\t" SAF_REG_SEC ", [" SAF_REG_PRI " + %u]", SzSuffix(flags), offs);
        if (flags & CF_CONST)
            AddCodeLine ("sub.%s\t" SAF_REG_SEC ", " SAF_REG_SEC ", #%lu", SzSuffix(flags), val);
        AddCodeLine ("st.%s\t[" SAF_REG_PRI " + %u], " SAF_REG_SEC, SzSuffix(flags), offs);
    }
    AddCodeLine ("mov\t" SAF_REG_PRI ", " SAF_REG_SEC);
}

void Saffron_g_addaddr_local (unsigned flags, int offs)
{
    /* Primary = primary + addr(local at offs) */
    int FPOffs = offs - StackPtr;
    (void)flags;
    if (FPOffs == 0) {
        AddCodeLine ("add.64\t" SAF_REG_PRI ", " SAF_REG_PRI ", " SAF_REG_FP);
    } else {
        AddCodeLine ("add.64\t" SAF_REG_PRI ", " SAF_REG_PRI ", " SAF_REG_FP);
        AddCodeLine ("add.64\t" SAF_REG_PRI ", " SAF_REG_PRI ", #%d", FPOffs);
    }
}

void Saffron_g_addaddr_static (unsigned flags, uintptr_t label, long offs)
{
    const char* lbuf = SaffronLabelName (flags, label, offs);
    (void)flags;
    EmitAddrLoad (SAF_REG_TMP0, lbuf);
    AddCodeLine ("add.64\t" SAF_REG_PRI ", " SAF_REG_PRI ", " SAF_REG_TMP0);
}



/*****************************************************************************/
/*                            Save / restore                                 */
/*****************************************************************************/

void Saffron_g_save (unsigned flags)
{
    (void)flags;
    AddCodeLine ("push\t" SAF_REG_PRI);
}

void Saffron_g_restore (unsigned flags)
{
    (void)flags;
    AddCodeLine ("pop\t" SAF_REG_PRI);
}



/*****************************************************************************/
/*                          Compare and test                                 */
/*****************************************************************************/

void Saffron_g_cmp (unsigned flags, unsigned long val)
{
    if (flags & CF_CONST) {
        AddCodeLine ("ldi\t" SAF_REG_SEC ", #%lu", val);
        AddCodeLine ("cmp.%s\t" SAF_REG_PRI ", " SAF_REG_SEC, SzSuffix(flags));
    } else {
        /* TOS is in secondary (already popped) */
        AddCodeLine ("cmp.%s\t" SAF_REG_PRI ", " SAF_REG_SEC, SzSuffix(flags));
    }
}

void Saffron_g_test (unsigned flags)
{
    AddCodeLine ("cmp.%s\t" SAF_REG_PRI ", " SAF_REG_ZERO, SzSuffix(flags));
}



/*****************************************************************************/
/*                           Stack operations                                */
/*****************************************************************************/

void Saffron_g_push (unsigned flags, unsigned long val)
{
    unsigned sz = SzBytes (flags);
    if (flags & CF_CONST) {
        EmitImm64 (val);
    }
    /* Adjust sp by exactly the cc65 type size, then store the value.
    ** This keeps StackPtr tracking consistent with cc65 internals. */
    AddCodeLine ("sub.64\t" SAF_REG_SP ", " SAF_REG_SP ", #%u", sz);
    AddCodeLine ("st.%s\t[" SAF_REG_SP "], " SAF_REG_PRI, SzSuffix (flags));
    StackPtr -= (int)sz;
}

void Saffron_g_swap (unsigned flags)
{
    unsigned sz = SzBytes (flags);
    /* Load TOS into secondary, swap with primary */
    AddCodeLine ("ld.%s\t" SAF_REG_SEC ", [" SAF_REG_SP "]", SzSuffix (flags));
    AddCodeLine ("st.%s\t[" SAF_REG_SP "], " SAF_REG_PRI, SzSuffix (flags));
    AddCodeLine ("mov\t" SAF_REG_PRI ", " SAF_REG_SEC);
    (void)sz;
}



/*****************************************************************************/
/*                          Call and jump                                    */
/*****************************************************************************/

void Saffron_g_call (unsigned Flags, const char* Label, unsigned ArgSize)
{
    AddCodeLine ("call\t_%s", Label);
    if (Flags & CF_FIXARGC) {
        /* Callee cleans up its args; update our StackPtr to match */
        StackPtr += (int)ArgSize;
    } else {
        /* Variable args: caller cleans up */
        if (ArgSize > 0) {
            AddCodeLine ("add.64\t" SAF_REG_SP ", " SAF_REG_SP ", #%u", ArgSize);
            StackPtr += (int)ArgSize;
        }
    }
}

void Saffron_g_callind (unsigned Flags, unsigned ArgSize, int Offs)
{
    (void)Offs;
    AddCodeLine ("call\t" SAF_REG_PRI);
    if (Flags & CF_FIXARGC) {
        StackPtr += (int)ArgSize;
    } else if (ArgSize > 0) {
        AddCodeLine ("add.64\t" SAF_REG_SP ", " SAF_REG_SP ", #%u", ArgSize);
        StackPtr += (int)ArgSize;
    }
}

void Saffron_g_jump (unsigned Label)
{
    AddCodeLine ("jmp\t%s", LocalLabelName (Label));
}

void Saffron_g_truejump (unsigned flags, unsigned label)
{
    (void)flags;
    /* Jump if primary != 0 (i.e., if last cmp left NE) */
    AddCodeLine ("cmp.64\t" SAF_REG_PRI ", " SAF_REG_ZERO);
    AddCodeLine ("bne\t%s", LocalLabelName (label));
}

void Saffron_g_falsejump (unsigned flags, unsigned label)
{
    (void)flags;
    AddCodeLine ("cmp.64\t" SAF_REG_PRI ", " SAF_REG_ZERO);
    AddCodeLine ("beq\t%s", LocalLabelName (label));
}

void Saffron_g_branch (unsigned Label)
{
    AddCodeLine ("jmp\t%s", LocalLabelName (Label));
}

void Saffron_g_lateadjustSP (unsigned label)
{
    /* Placeholder: late stack adjustment after a function call with unknown
    ** arg size. Saffron: emit a label that gets patched later. */
    AddCodeLine ("; lateadjustSP %s", LocalLabelName (label));
}

void Saffron_g_drop (unsigned Space)
{
    if (Space > 0) {
        AddCodeLine ("add.64\t" SAF_REG_SP ", " SAF_REG_SP ", #%u", Space);
        StackPtr += (int)Space;
    }
}

void Saffron_g_space (int space)
{
    if (space < 0) {
        AddCodeLine ("sub.64\t" SAF_REG_SP ", " SAF_REG_SP ", #%u", (unsigned)-space);
        StackPtr += space;
    } else if (space > 0) {
        AddCodeLine ("add.64\t" SAF_REG_SP ", " SAF_REG_SP ", #%u", (unsigned)space);
        StackPtr += space;
    }
}

void Saffron_g_cstackcheck (void)
{
    /* No C-stack overflow check for now */
}

void Saffron_g_stackcheck (void)
{
    /* No stack check for now */
}



/*****************************************************************************/
/*                           Arithmetic / logic                              */
/*****************************************************************************/

/* Helper: pop TOS into r9, then emit a two-register op */
static void BinOp (const char* op, unsigned flags)
{
    unsigned sz = SzBytes (flags);
    AddCodeLine ("ld.%s\t" SAF_REG_SEC ", [" SAF_REG_SP "]", SzSuffix(flags));
    AddCodeLine ("add.64\t" SAF_REG_SP ", " SAF_REG_SP ", #%u", sz);
    StackPtr += (int)sz;
    AddCodeLine ("%s.%s\t" SAF_REG_PRI ", " SAF_REG_SEC ", " SAF_REG_PRI,
                 op, SzSuffix(flags));
}

/* Helper: emit immediate op with constant */
static void BinOpImm (const char* op, unsigned flags, unsigned long val)
{
    AddCodeLine ("ldi\t" SAF_REG_SEC ", #%lu", val);
    AddCodeLine ("%s.%s\t" SAF_REG_PRI ", " SAF_REG_PRI ", " SAF_REG_SEC,
                 op, SzSuffix(flags));
}

void Saffron_g_add (unsigned flags, unsigned long val)
{
    if (flags & CF_CONST)
        BinOpImm ("add", flags, val);
    else
        BinOp ("add", flags);
}

void Saffron_g_sub (unsigned flags, unsigned long val)
{
    if (flags & CF_CONST)
        BinOpImm ("sub", flags, val);
    else
        BinOp ("sub", flags);
}

void Saffron_g_rsub (unsigned flags, unsigned long val)
{
    /* Reversed subtract: val - primary */
    if (flags & CF_CONST) {
        AddCodeLine ("ldi\t" SAF_REG_SEC ", #%lu", val);
        AddCodeLine ("sub.%s\t" SAF_REG_PRI ", " SAF_REG_SEC ", " SAF_REG_PRI,
                     SzSuffix(flags));
    } else {
        AddCodeLine ("ld.%s\t" SAF_REG_SEC ", [" SAF_REG_SP "]", SzSuffix(flags));
        AddCodeLine ("add.64\t" SAF_REG_SP ", " SAF_REG_SP ", #%u", SzBytes(flags));
        StackPtr += (int)SzBytes(flags);
        AddCodeLine ("sub.%s\t" SAF_REG_PRI ", " SAF_REG_SEC ", " SAF_REG_PRI,
                     SzSuffix(flags));
    }
}

void Saffron_g_mul (unsigned flags, unsigned long val)
{
    if (flags & CF_CONST)
        BinOpImm ("mul", flags, val);
    else
        BinOp ("mul", flags);
}

void Saffron_g_div (unsigned flags, unsigned long val)
{
    if (flags & CF_CONST)
        BinOpImm ("div", flags, val);
    else
        BinOp ("div", flags);
}

void Saffron_g_mod (unsigned flags, unsigned long val)
{
    if (flags & CF_CONST)
        BinOpImm ("mod", flags, val);
    else
        BinOp ("mod", flags);
}

void Saffron_g_or (unsigned flags, unsigned long val)
{
    if (flags & CF_CONST)
        BinOpImm ("or", flags, val);
    else
        BinOp ("or", flags);
}

void Saffron_g_xor (unsigned flags, unsigned long val)
{
    if (flags & CF_CONST)
        BinOpImm ("xor", flags, val);
    else
        BinOp ("xor", flags);
}

void Saffron_g_and (unsigned flags, unsigned long val)
{
    if (flags & CF_CONST)
        BinOpImm ("and", flags, val);
    else
        BinOp ("and", flags);
}

void Saffron_g_asr (unsigned flags, unsigned long val)
{
    if (flags & CF_CONST) {
        if (flags & CF_UNSIGNED)
            BinOpImm ("shr", flags, val);
        else
            BinOpImm ("sar", flags, val);
    } else {
        AddCodeLine ("ld.%s\t" SAF_REG_SEC ", [" SAF_REG_SP "]", SzSuffix(flags));
        AddCodeLine ("add.64\t" SAF_REG_SP ", " SAF_REG_SP ", #%u", SzBytes(flags));
        StackPtr += (int)SzBytes(flags);
        if (flags & CF_UNSIGNED)
            AddCodeLine ("shr.%s\t" SAF_REG_PRI ", " SAF_REG_SEC ", " SAF_REG_PRI,
                         SzSuffix(flags));
        else
            AddCodeLine ("sar.%s\t" SAF_REG_PRI ", " SAF_REG_SEC ", " SAF_REG_PRI,
                         SzSuffix(flags));
    }
}

void Saffron_g_asl (unsigned flags, unsigned long val)
{
    if (flags & CF_CONST)
        BinOpImm ("shl", flags, val);
    else
        BinOp ("shl", flags);
}

void Saffron_g_neg (unsigned flags)
{
    /* Negate: 0 - primary */
    AddCodeLine ("sub.%s\t" SAF_REG_PRI ", " SAF_REG_ZERO ", " SAF_REG_PRI,
                 SzSuffix(flags));
}

void Saffron_g_bneg (unsigned flags)
{
    /* Boolean negate: primary = (primary == 0) ? 1 : 0 */
    unsigned L = GetLocalLabel();
    AddCodeLine ("cmp.%s\t" SAF_REG_PRI ", " SAF_REG_ZERO, SzSuffix(flags));
    AddCodeLine ("ldi\t" SAF_REG_PRI ", #1");
    AddCodeLine ("beq\t%s", LocalLabelName (L));
    AddCodeLine ("ldi\t" SAF_REG_PRI ", #0");
    g_defcodelabel (L);
}

void Saffron_g_com (unsigned flags)
{
    /* Bitwise complement: XOR with all-ones */
    AddCodeLine ("not.%s\t" SAF_REG_PRI ", " SAF_REG_PRI, SzSuffix(flags));
}

void Saffron_g_inc (unsigned flags, unsigned long n)
{
    AddCodeLine ("add.%s\t" SAF_REG_PRI ", " SAF_REG_PRI ", #%lu", SzSuffix(flags), n);
}

void Saffron_g_dec (unsigned flags, unsigned long n)
{
    AddCodeLine ("sub.%s\t" SAF_REG_PRI ", " SAF_REG_PRI ", #%lu", SzSuffix(flags), n);
}



/*****************************************************************************/
/*                             Comparisons                                   */
/*****************************************************************************/

/* Emit a comparison that leaves 0 or 1 in primary.
** Strategy: CMP sets flags, then conditional branch to set 0/1. */
static void EmitCmpBool (unsigned flags, unsigned long val,
                         const char* brtrue, const char* brfalse)
{
    unsigned L = GetLocalLabel();
    (void)brfalse;

    if (flags & CF_CONST) {
        AddCodeLine ("ldi\t" SAF_REG_SEC ", #%lu", val);
        AddCodeLine ("cmp.%s\t" SAF_REG_PRI ", " SAF_REG_SEC, SzSuffix(flags));
    } else {
        AddCodeLine ("ld.%s\t" SAF_REG_SEC ", [" SAF_REG_SP "]", SzSuffix(flags));
        AddCodeLine ("add.64\t" SAF_REG_SP ", " SAF_REG_SP ", #%u", SzBytes(flags));
        StackPtr += (int)SzBytes(flags);
        AddCodeLine ("cmp.%s\t" SAF_REG_SEC ", " SAF_REG_PRI, SzSuffix(flags));
    }
    AddCodeLine ("ldi\t" SAF_REG_PRI ", #0");
    AddCodeLine ("%s\t%s", brtrue, LocalLabelName(L));
    AddCodeLine ("ldi\t" SAF_REG_PRI ", #1");
    g_defcodelabel (L);
}

void Saffron_g_eq (unsigned flags, unsigned long val)
{
    EmitCmpBool (flags, val, "beq", "bne");
}

void Saffron_g_ne (unsigned flags, unsigned long val)
{
    EmitCmpBool (flags, val, "bne", "beq");
}

void Saffron_g_lt (unsigned flags, unsigned long val)
{
    const char* br = (flags & CF_UNSIGNED) ? "bltu" : "blt";
    EmitCmpBool (flags, val, br, "bge");
}

void Saffron_g_le (unsigned flags, unsigned long val)
{
    /* a <= b  <==>  NOT (a > b) */
    const char* br = (flags & CF_UNSIGNED) ? "bleu" : "ble";
    EmitCmpBool (flags, val, br, "bgt");
}

void Saffron_g_gt (unsigned flags, unsigned long val)
{
    const char* br = (flags & CF_UNSIGNED) ? "bgtu" : "bgt";
    EmitCmpBool (flags, val, br, "ble");
}

void Saffron_g_ge (unsigned flags, unsigned long val)
{
    const char* br = (flags & CF_UNSIGNED) ? "bgeu" : "bge";
    EmitCmpBool (flags, val, br, "blt");
}



/*****************************************************************************/
/*                          Data definitions                                 */
/*****************************************************************************/

void Saffron_g_res (unsigned n)
{
    AddDataLine ("\t.res\t%u", n);
}

void Saffron_g_defdata (unsigned flags, uintptr_t val, long offs)
{
    const char* lbuf;

    if (flags & CF_CONST) {
        switch (flags & CF_TYPEMASK) {
            case CF_CHAR:  AddDataLine ("\t.byte\t%lu",   (unsigned long)((val+offs) & 0xFF)); break;
            case CF_INT:   AddDataLine ("\t.word\t%lu",   (unsigned long)((val+offs) & 0xFFFF)); break;
            case CF_LONG:  AddDataLine ("\t.dword\t%lu",  (unsigned long)((val+offs) & 0xFFFFFFFF)); break;
            default:       AddDataLine ("\t.qword\t%lu",  (unsigned long)(val+offs)); break;
        }
    } else {
        lbuf = SaffronLabelName (flags, val, offs);
        /* Emit as a pointer-sized word */
        AddDataLine ("\t.qword\t%s", lbuf);
    }
}

void Saffron_g_defbytes (const void* bytes, unsigned count)
{
    const unsigned char* p = (const unsigned char*)bytes;
    while (count--) {
        AddDataLine ("\t.byte\t$%02X", *p++);
    }
}

void Saffron_g_zerobytes (unsigned Count)
{
    AddDataLine ("\t.res\t%u", Count);
}



/*****************************************************************************/
/*                       Init / copy helpers                                 */
/*****************************************************************************/

void Saffron_g_initregister (unsigned Label, unsigned Reg, unsigned Size)
{
    Internal ("Saffron: g_initregister not implemented");
    (void)Label; (void)Reg; (void)Size;
}

void Saffron_g_initauto (unsigned Label, unsigned Size)
{
    Internal ("Saffron: g_initauto not implemented");
    (void)Label; (void)Size;
}

void Saffron_g_initstatic (unsigned InitLabel, unsigned VarLabel, unsigned Size)
{
    Internal ("Saffron: g_initstatic not implemented");
    (void)InitLabel; (void)VarLabel; (void)Size;
}



/*****************************************************************************/
/*                            Bit fields                                     */
/*****************************************************************************/

void Saffron_g_testbitfield (unsigned Flags, unsigned BitOffs, unsigned BitWidth)
{
    Internal ("Saffron: g_testbitfield not implemented");
    (void)Flags; (void)BitOffs; (void)BitWidth;
}

void Saffron_g_extractbitfield (unsigned Flags, unsigned FullWidthFlags,
                                int IsSigned, unsigned BitOffs, unsigned BitWidth)
{
    Internal ("Saffron: g_extractbitfield not implemented");
    (void)Flags; (void)FullWidthFlags; (void)IsSigned; (void)BitOffs; (void)BitWidth;
}



/*****************************************************************************/
/*                              Switch statement                             */
/*****************************************************************************/

void Saffron_g_switch (struct Collection* Nodes, unsigned DefaultLabel, unsigned Depth)
{
    Internal ("Saffron: g_switch not implemented");
    (void)Nodes; (void)DefaultLabel; (void)Depth;
}



/*****************************************************************************/
/*                            Inline assembly                                */
/*****************************************************************************/

void Saffron_g_asmcode (struct StrBuf* B)
{
    /* Pass inline asm through verbatim */
    AddCodeLine ("%.*s", (int)SB_GetLen(B), SB_GetConstBuf(B));
}
