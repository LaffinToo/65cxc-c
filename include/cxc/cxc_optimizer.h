#ifndef CXC_OPTIMIZER_H
#define CXC_OPTIMIZER_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "cxc_parser.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    CXC_INLINE_AUTO = 0,      /* Auto: Cost-benefit size model (delta <= 0, N=1, micro-func) */
    CXC_INLINE_ALWAYS = 1,    /* Always: Force inline all inline-marked routines */
    CXC_INLINE_FUNCTIONS = 2  /* Functions: Force out-of-line subroutines to minimize size */
} CxCInlinePolicy;

typedef struct {
    int opt_level;              /* 0 = None, 1 = Basic, 2 = Aggressive */
    int inline_policy;          /* 0 = Auto, 1 = Always, 2 = Functions */
    int constants_folded;       /* Count of compile-time constants folded */
    int instructions_removed;   /* Count of redundant instructions removed */
    int idioms_matched;         /* Count of 65C02 idioms matched (STZ, INC, BRA) */
    int flags_optimized;        /* Count of status flag / bit checks optimized */
    int branches_collapsed;     /* Count of redundant flag comparison branches collapsed */
    int bit_branches_matched;   /* Count of 65C02 BBS/BBR bit branches matched */
    int functions_inlined;       /* Count of functions inlined */
    int functions_demoted;       /* Count of inline functions demoted to subroutines to prevent bloat */
    int bytes_saved;            /* Estimated machine code bytes saved */
    int cycles_saved;           /* Estimated CPU cycles saved */
} CxCOptimizerStats;

/* Run multi-pass optimization pipeline on CxCProgram IR */
int cxc_optimize_program(CxCProgram *prog, int opt_level, CxCOptimizerStats *stats);

/* Individual optimization passes */
int cxc_opt_pass_constant_folding(CxCProgram *prog, CxCOptimizerStats *stats);
int cxc_opt_pass_algebraic_simplification(CxCProgram *prog, CxCOptimizerStats *stats);
int cxc_opt_pass_redundant_load_store(CxCProgram *prog, CxCOptimizerStats *stats);
int cxc_opt_pass_status_flags(CxCProgram *prog, CxCOptimizerStats *stats);
int cxc_opt_pass_dead_code_elimination(CxCProgram *prog, CxCOptimizerStats *stats);
int cxc_opt_pass_compact_nops(CxCProgram *prog, CxCOptimizerStats *stats);

#ifdef __cplusplus
}
#endif

#endif /* CXC_OPTIMIZER_H */
