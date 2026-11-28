/*****************************************************************************/
/*                                                                           */
/*                          codegen_saffron.h                                */
/*                                                                           */
/*                   Saffron ISA 2026.6.1 code generator                         */
/*                                                                           */
/*****************************************************************************/

#ifndef CODEGEN_SAFFRON_H
#define CODEGEN_SAFFRON_H

#include <stdint.h>

/* cc65 */
#include "segments.h"
#include "strbuf.h"



/*****************************************************************************/
/*                         Saffron ABI constants                             */
/*****************************************************************************/

/* Saffron register assignments for the cc65 virtual machine:
**   r0  = zero (hardwired)
**   r1  = ra  (return address, written by CALL)
**   r2  = sp  (C stack pointer, used by native PUSH/POP)
**   r3  = a0  (first arg / return value from caller perspective)
**   r8  = primary accumulator (current value / function return)
**   r9  = secondary (popped TOS operand)
**   r10-r15 = scratch temporaries
**   r16 = frame pointer (callee-saved)
**   r17-r27 = callee-saved / cc65 register variables
*/

#define SAF_REG_ZERO   "r0"
#define SAF_REG_RA     "r1"
#define SAF_REG_SP     "r2"
#define SAF_REG_PRI    "r8"   /* primary accumulator */
#define SAF_REG_SEC    "r9"   /* secondary (TOS) */
#define SAF_REG_TMP0   "r10"
#define SAF_REG_TMP1   "r11"
#define SAF_REG_TMP2   "r12"
#define SAF_REG_FP     "r16"  /* frame pointer */



/*****************************************************************************/
/*                              Prototypes                                   */
/*****************************************************************************/

void Saffron_g_preamble (void);
void Saffron_g_fileinfo (const char* Name, unsigned long Size, unsigned long MTime);
void Saffron_g_userodata (void);
void Saffron_g_usedata (void);
void Saffron_g_usebss (void);
void Saffron_g_segname (segment_t Seg);
void Saffron_g_defcodelabel (unsigned label);
void Saffron_g_defdatalabel (unsigned label);
void Saffron_g_defgloblabel (const char* Name);
void Saffron_g_defliterallabel (unsigned label);
void Saffron_g_aliasliterallabel (unsigned label, unsigned baselabel, long offs);
void Saffron_g_defexport (const char* Name, int ZP);
void Saffron_g_defimport (const char* Name, int ZP);
void Saffron_g_importstartup (void);
void Saffron_g_importmainargs (void);
void Saffron_g_toslong (unsigned flags);
void Saffron_g_tosint (unsigned flags);
void Saffron_g_regint (unsigned from);
void Saffron_g_reglong (unsigned from);
unsigned Saffron_g_typeadjust (unsigned lhs, unsigned rhs);
unsigned Saffron_g_typecast (unsigned to, unsigned from);
void Saffron_g_scale (unsigned flags, long val);
void Saffron_g_enter (unsigned flags, unsigned argsize);
void Saffron_g_leave (int DoCleanup);
void Saffron_g_swap_regvars (int StackOffs, int RegOffs, unsigned Bytes);
void Saffron_g_save_regvars (int RegOffs, unsigned Bytes);
void Saffron_g_restore_regvars (int StackOffs, int RegOffs, unsigned Bytes);
void Saffron_g_getimmed (unsigned Flags, uintptr_t Val, long Offs);
void Saffron_g_getstatic (unsigned Flags, uintptr_t Label, long Offs);
void Saffron_g_getlocal (unsigned Flags, int Offs);
void Saffron_g_getind (unsigned Flags, unsigned Offs);
void Saffron_g_leasp (int Offs);
void Saffron_g_leavariadic (int Offs);
void Saffron_g_putstatic (unsigned flags, uintptr_t label, long offs);
void Saffron_g_putlocal (unsigned Flags, int Offs, long Val);
void Saffron_g_putind (unsigned flags, unsigned offs);
void Saffron_g_addlocal (unsigned flags, int offs);
void Saffron_g_addstatic (unsigned flags, uintptr_t label, long offs);
void Saffron_g_addeqstatic (unsigned flags, uintptr_t label, long offs,
                             unsigned long val);
void Saffron_g_addeqlocal (unsigned flags, int offs, unsigned long val);
void Saffron_g_addeqind (unsigned flags, unsigned offs, unsigned long val);
void Saffron_g_subeqstatic (unsigned flags, uintptr_t label, long offs,
                             unsigned long val);
void Saffron_g_subeqlocal (unsigned flags, int offs, unsigned long val);
void Saffron_g_subeqind (unsigned flags, unsigned offs, unsigned long val);
void Saffron_g_addaddr_local (unsigned flags, int offs);
void Saffron_g_addaddr_static (unsigned flags, uintptr_t label, long offs);
void Saffron_g_save (unsigned flags);
void Saffron_g_restore (unsigned flags);
void Saffron_g_cmp (unsigned flags, unsigned long val);
void Saffron_g_test (unsigned flags);
void Saffron_g_push (unsigned flags, unsigned long val);
void Saffron_g_swap (unsigned flags);
void Saffron_g_call (unsigned Flags, const char* Label, unsigned ArgSize);
void Saffron_g_callind (unsigned Flags, unsigned ArgSize, int Offs);
void Saffron_g_jump (unsigned Label);
void Saffron_g_truejump (unsigned flags, unsigned label);
void Saffron_g_falsejump (unsigned flags, unsigned label);
void Saffron_g_branch (unsigned Label);
void Saffron_g_lateadjustSP (unsigned label);
void Saffron_g_drop (unsigned Space);
void Saffron_g_space (int space);
void Saffron_g_cstackcheck (void);
void Saffron_g_stackcheck (void);
void Saffron_g_add (unsigned flags, unsigned long val);
void Saffron_g_sub (unsigned flags, unsigned long val);
void Saffron_g_rsub (unsigned flags, unsigned long val);
void Saffron_g_mul (unsigned flags, unsigned long val);
void Saffron_g_div (unsigned flags, unsigned long val);
void Saffron_g_mod (unsigned flags, unsigned long val);
void Saffron_g_or (unsigned flags, unsigned long val);
void Saffron_g_xor (unsigned flags, unsigned long val);
void Saffron_g_and (unsigned flags, unsigned long val);
void Saffron_g_asr (unsigned flags, unsigned long val);
void Saffron_g_asl (unsigned flags, unsigned long val);
void Saffron_g_neg (unsigned flags);
void Saffron_g_bneg (unsigned flags);
void Saffron_g_com (unsigned flags);
void Saffron_g_inc (unsigned flags, unsigned long n);
void Saffron_g_dec (unsigned flags, unsigned long n);
void Saffron_g_eq (unsigned flags, unsigned long val);
void Saffron_g_ne (unsigned flags, unsigned long val);
void Saffron_g_lt (unsigned flags, unsigned long val);
void Saffron_g_le (unsigned flags, unsigned long val);
void Saffron_g_gt (unsigned flags, unsigned long val);
void Saffron_g_ge (unsigned flags, unsigned long val);
void Saffron_g_res (unsigned n);
void Saffron_g_defdata (unsigned flags, uintptr_t val, long offs);
void Saffron_g_defbytes (const void* bytes, unsigned count);
void Saffron_g_zerobytes (unsigned Count);
void Saffron_g_initregister (unsigned Label, unsigned Reg, unsigned Size);
void Saffron_g_initauto (unsigned Label, unsigned Size);
void Saffron_g_initstatic (unsigned InitLabel, unsigned VarLabel, unsigned Size);
void Saffron_g_testbitfield (unsigned Flags, unsigned BitOffs, unsigned BitWidth);
void Saffron_g_extractbitfield (unsigned Flags, unsigned FullWidthFlags,
                                int IsSigned, unsigned BitOffs,
                                unsigned BitWidth);
void Saffron_g_switch (struct Collection* Nodes, unsigned DefaultLabel,
                       unsigned Depth);
void Saffron_g_asmcode (struct StrBuf* B);



/* End of codegen_saffron.h */
#endif
