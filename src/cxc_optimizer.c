#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "cxc_optimizer.h"

static inline bool is_cond_branch_op(uint8_t op) {
    return op == OP_JZ || op == OP_JNZ || op == OP_JZ32 || op == OP_JNZ32 ||
           (op >= OP_BR_EQ && op <= OP_BR_SGE);
}

static uint8_t s_ir_target_map[CXC_MAX_CODE_SIZE];

static void rebuild_ir_target_map(const CxCProgram *prog) {
    if (!prog) return;
    int n = prog->code_len;
    if (n > CXC_MAX_CODE_SIZE) n = CXC_MAX_CODE_SIZE;
    memset(s_ir_target_map, 0, (size_t)n);
    if (prog->entry_ip >= 0 && prog->entry_ip < n) s_ir_target_map[prog->entry_ip] = 1;
    for (int s = 0; s < prog->symbols.count; s++) {
        if (prog->symbols.symbols[s].type == SYM_FUNC) {
            int fip = prog->symbols.symbols[s].func_entry_ip;
            if (fip >= 0 && fip < n) s_ir_target_map[fip] = 1;
        }
    }
    for (int i = 0; i < n; i++) {
        const CxCInstr *in = &prog->code[i];
        if (in->opcode == OP_JMP || is_cond_branch_op(in->opcode) ||
            in->opcode == OP_CALL_INTERNAL ||
            (in->opcode == OP_LOAD_IMM && in->r_src == 1)) {
            int tip = (int)in->imm_or_offset;
            if (tip >= 0 && tip < n) s_ir_target_map[tip] = 1;
        }
    }
}

/* Helper: Check if an IP is a branch/call/entry/indirect target (O(1) lookup) */
static inline bool is_ir_target(const CxCProgram *prog, int target_ip) {
    if (!prog || target_ip < 0 || target_ip >= prog->code_len || target_ip >= CXC_MAX_CODE_SIZE) return false;
    return s_ir_target_map[target_ip] != 0;
}

/* Helper: Find next active (non-NOP, non-STACK_CHECK) instruction without crossing an IR target */
static int next_active_instr(const CxCProgram *prog, int idx) {
    int j = idx + 1;
    while (j < prog->code_len) {
        if (is_ir_target(prog, j)) return -1;
        if (prog->code[j].opcode != OP_NOP && prog->code[j].opcode != OP_STACK_CHECK) {
            return j;
        }
        j++;
    }
    return -1;
}

/* Pass 1: Constant Folding across immediate patterns */
int cxc_opt_pass_constant_folding(CxCProgram *prog, CxCOptimizerStats *stats) {
    if (!prog) return 0;
    rebuild_ir_target_map(prog);
    int folded = 0;

    for (int i = 0; i < prog->code_len; i++) {
        if (prog->code[i].opcode == OP_NOP || prog->code[i].opcode == OP_STACK_CHECK) continue;
        int i1 = next_active_instr(prog, i);
        if (i1 < 0) continue;
        int i2 = next_active_instr(prog, i1);
        if (i2 < 0) continue;
        CxCInstr *in0 = &prog->code[i];
        CxCInstr *in1 = &prog->code[i1];
        CxCInstr *in2 = &prog->code[i2];

        /* Pattern:
         *   LOAD_IMM rA, imm1
         *   LOAD_IMM rB, imm2
         *   OP       rA, rB
         */
        if (in0->opcode == OP_LOAD_IMM && in0->r_src == 0 &&
            in1->opcode == OP_LOAD_IMM && in1->r_src == 0) {
            uint8_t rA = in0->r_dst;
            uint8_t rB = in1->r_dst;
            uint16_t imm1 = in0->imm_or_offset;
            uint16_t imm2 = in1->imm_or_offset;

            if (in2->r_dst == rA && in2->r_src == rB) {
                uint16_t res = 0;
                bool can_fold = true;

                /* Immediate-form SHL/SHR encode the shift count in
                 * imm_or_offset with r_src == 0 (parser scaling loops and
                 * the strength-reduction above). r_src == 0 there is NOT
                 * register t0, so treating it as rB==0 folds idx << val
                 * and deletes the intervening value load (local-array
                 * store miscompile: 1<<(20&15)=16 etc.). Only fold the
                 * register form (imm_or_offset == 0). */
                if ((in2->opcode == OP_SHL || in2->opcode == OP_SHR) && in2->imm_or_offset != 0) {
                    can_fold = false;
                }

                switch (in2->opcode) {
                    case OP_ADD: res = (uint16_t)(imm1 + imm2); break;
                    case OP_SUB: res = (uint16_t)(imm1 - imm2); break;
                    case OP_MUL: res = (uint16_t)(imm1 * imm2); break;
                    case OP_DIV:
                        if (imm2 != 0) res = (uint16_t)(imm1 / imm2);
                        else can_fold = false;
                        break;
                    case OP_MOD:
                        if (imm2 != 0) res = (uint16_t)(imm1 % imm2);
                        else can_fold = false;
                        break;
                    case OP_AND: res = (uint16_t)(imm1 & imm2); break;
                    case OP_OR:  res = (uint16_t)(imm1 | imm2); break;
                    case OP_XOR: res = (uint16_t)(imm1 ^ imm2); break;
                    case OP_SHL: res = (uint16_t)(imm1 << (imm2 & 0x0F)); break;
                    case OP_SHR: res = (uint16_t)(imm1 >> (imm2 & 0x0F)); break;
                    case OP_CMP_EQ: res = (imm1 == imm2) ? 1 : 0; break;
                    case OP_CMP_NE: res = (imm1 != imm2) ? 1 : 0; break;
                    case OP_CMP_LT: res = (imm1 < imm2) ? 1 : 0; break;
                    case OP_CMP_LE: res = (imm1 <= imm2) ? 1 : 0; break;
                    case OP_CMP_GT: res = (imm1 > imm2) ? 1 : 0; break;
                    case OP_CMP_GE: res = (imm1 >= imm2) ? 1 : 0; break;
                    case OP_CMP_SLT: res = ((int16_t)imm1 < (int16_t)imm2) ? 1 : 0; break;
                    case OP_CMP_SLE: res = ((int16_t)imm1 <= (int16_t)imm2) ? 1 : 0; break;
                    case OP_CMP_SGT: res = ((int16_t)imm1 > (int16_t)imm2) ? 1 : 0; break;
                    case OP_CMP_SGE: res = ((int16_t)imm1 >= (int16_t)imm2) ? 1 : 0; break;
                    default: can_fold = false; break;
                }

                if (can_fold) {
                    in0->imm_or_offset = res;
                    in1->opcode = OP_NOP;
                    in2->opcode = OP_NOP;
                    folded++;
                    if (stats) {
                        stats->constants_folded++;
                        stats->bytes_saved += 16; /* Two 6502 instructions eliminated */
                        stats->cycles_saved += 18;
                    }
                }
            }
        }
    }

    return folded;
}

int cxc_opt_pass_algebraic_simplification(CxCProgram *prog, CxCOptimizerStats *stats) {
    if (!prog) return 0;
    rebuild_ir_target_map(prog);
    int simplified = 0;

    for (int i = 0; i < prog->code_len; i++) {
        if (prog->code[i].opcode == OP_NOP || prog->code[i].opcode == OP_STACK_CHECK) continue;
        int i1 = next_active_instr(prog, i);
        if (i1 < 0) continue;
        CxCInstr *in0 = &prog->code[i];
        CxCInstr *in1 = &prog->code[i1];

        /* Pattern:
         *   LOAD_IMM rB, imm
         *   OP       rA, rB
         */
        if (in0->opcode == OP_LOAD_IMM && in0->r_src == 0 && in1->r_src == in0->r_dst) {
            uint16_t imm = in0->imm_or_offset;

            /* Identity: x + 0 -> x, x - 0 -> x */
            if ((in1->opcode == OP_ADD || in1->opcode == OP_SUB) && imm == 0) {
                in0->opcode = OP_NOP;
                in1->opcode = OP_NOP;
                simplified++;
                if (stats) {
                    stats->instructions_removed += 2;
                    stats->bytes_saved += 20;
                    stats->cycles_saved += 22;
                }
            }
            /* Identity: x * 1 -> x, x / 1 -> x */
            else if ((in1->opcode == OP_MUL || in1->opcode == OP_DIV) && imm == 1) {
                in0->opcode = OP_NOP;
                in1->opcode = OP_NOP;
                simplified++;
                if (stats) {
                    stats->instructions_removed += 2;
                    stats->bytes_saved += 40;
                    stats->cycles_saved += 60;
                }
            }
            /* Strength Reduction: x * 2 -> x << 1 */
            else if (in1->opcode == OP_MUL && imm == 2) {
                in0->opcode        = OP_NOP;
                in1->opcode        = OP_SHL;
                in1->r_src         = 0;
                in1->imm_or_offset = 1;
                simplified++;
                if (stats) {
                    stats->idioms_matched++;
                    stats->bytes_saved += 35;
                    stats->cycles_saved += 50;
                }
            }
            /* Strength Reduction: x * 4 -> (x << 1) << 1 */
            else if (in1->opcode == OP_MUL && imm == 4) {
                in0->opcode        = OP_SHL;
                in0->r_dst         = in1->r_dst;
                in0->r_src         = 0;
                in0->imm_or_offset = 1;
                in1->opcode        = OP_SHL;
                in1->r_src         = 0;
                in1->imm_or_offset = 1;
                simplified++;
                if (stats) {
                    stats->idioms_matched++;
                    stats->bytes_saved += 35;
                    stats->cycles_saved += 50;
                }
            }
            /* Strength Reduction: x / 2 -> x >> 1 */
            else if (in1->opcode == OP_DIV && imm == 2) {
                in0->opcode        = OP_NOP;
                in1->opcode        = OP_SHR;
                in1->r_src         = 0;
                in1->imm_or_offset = 1;
                simplified++;
                if (stats) {
                    stats->idioms_matched++;
                    stats->bytes_saved += 35;
                    stats->cycles_saved += 50;
                }
            }
            /* Strength Reduction: x % (power of 2) -> x & (imm - 1) */
            else if (in1->opcode == OP_MOD && imm > 0 && (imm & (imm - 1)) == 0) {
                in0->imm_or_offset = (uint16_t)(imm - 1);
                in1->opcode = OP_AND;
                simplified++;
                if (stats) {
                    stats->idioms_matched++;
                    stats->bytes_saved += 35;
                    stats->cycles_saved += 50;
                }
            }
            /* Identity: x & 65535 -> x, x | 0 -> x, x ^ 0 -> x, x << 0 -> x, x >> 0 -> x (shifts: register form only; r_src==0 is the immediate-form sentinel) */
            else if ((in1->opcode == OP_AND && imm == 65535) ||
                     ((in1->opcode == OP_OR || in1->opcode == OP_XOR ||
                       in1->opcode == OP_SHL || in1->opcode == OP_SHR) && imm == 0 && in1->imm_or_offset == 0)) {
                in0->opcode = OP_NOP;
                in1->opcode = OP_NOP;
                simplified++;
                if (stats) {
                    stats->instructions_removed += 2;
                    stats->bytes_saved += 20;
                    stats->cycles_saved += 20;
                }
            }
        }
    }

    return simplified;
}

/* Pass 3: Redundant Load/Store, Stack Frame & Constant Tracking Elimination */
int cxc_opt_pass_redundant_load_store(CxCProgram *prog, CxCOptimizerStats *stats) {
    if (!prog) return 0;
    rebuild_ir_target_map(prog);
    int eliminated = 0;

    /* Basic-block redundant immediate load elimination */
    bool reg_is_const[8];
    uint16_t reg_const_val[8];
    memset(reg_is_const, 0, sizeof(reg_is_const));

    for (int i = 0; i < prog->code_len; i++) {
        if (is_ir_target(prog, i)) {
            memset(reg_is_const, 0, sizeof(reg_is_const));
        }
        CxCInstr *in = &prog->code[i];
        if (in->opcode == OP_NOP || in->opcode == OP_STACK_CHECK) continue;

        if (in->opcode == OP_LOAD_IMM && in->r_src == 0 && in->r_dst < 8) {
            if (reg_is_const[in->r_dst] && reg_const_val[in->r_dst] == in->imm_or_offset) {
                in->opcode = OP_NOP;
                eliminated++;
                if (stats) {
                    stats->instructions_removed++;
                    stats->bytes_saved += 8;
                    stats->cycles_saved += 10;
                }
                continue;
            }
            reg_is_const[in->r_dst] = true;
            reg_const_val[in->r_dst] = in->imm_or_offset;
        } else if (in->opcode == OP_MOV && in->r_dst < 8 && in->r_src < 8) {
            if (in->r_dst == in->r_src) {
                in->opcode = OP_NOP;
                eliminated++;
                if (stats) {
                    stats->instructions_removed++;
                    stats->bytes_saved += 8;
                    stats->cycles_saved += 10;
                }
                continue;
            }
            reg_is_const[in->r_dst] = reg_is_const[in->r_src];
            reg_const_val[in->r_dst] = reg_const_val[in->r_src];
        } else if (in->opcode == OP_STORE_FIELD || in->opcode == OP_STORE_STACK ||
                   in->opcode == OP_STORE_ZP || in->opcode == OP_STORE_ZP_U8 ||
                   in->opcode == OP_PUSH_ARG || in->opcode == OP_POP_ARGS ||
                   in->opcode == OP_SP_SUB || in->opcode == OP_SP_ADD) {
            /* Reads register or adjusts SP only; registers unchanged */
        } else if (in->opcode == OP_JMP || is_cond_branch_op(in->opcode) ||
                   in->opcode == OP_CALL_INTERNAL || in->opcode == OP_CALL_IND ||
                   in->opcode == OP_CALL_CODEX || in->opcode == OP_RET ||
                   in->opcode == OP_HALT || in->opcode == OP_RAW_ASM) {
            memset(reg_is_const, 0, sizeof(reg_is_const));
        } else {
            if (in->r_dst < 8) reg_is_const[in->r_dst] = false;
            if (((in->opcode >= OP_CMP_EQ && in->opcode <= OP_CMP_GE) ||
                 (in->opcode >= OP_CMP_SLT && in->opcode <= OP_CMP_SGE) ||
                 in->opcode == OP_ADD || in->opcode == OP_SUB ||
                 in->opcode == OP_AND || in->opcode == OP_OR || in->opcode == OP_XOR) && in->r_src < 8) {
                reg_is_const[in->r_src] = false;
            }
            if (in->opcode == OP_MUL || in->opcode == OP_DIV || in->opcode == OP_MOD) {
                memset(reg_is_const, 0, sizeof(reg_is_const));
            }
        }
    }

    for (int i = 0; i < prog->code_len; i++) {
        if (prog->code[i].opcode == OP_NOP || prog->code[i].opcode == OP_STACK_CHECK) continue;
        int i1 = next_active_instr(prog, i);
        if (i1 < 0) continue;
        CxCInstr *in0 = &prog->code[i];
        CxCInstr *in1 = &prog->code[i1];

        /* Pattern:
         *   STORE_FIELD rA, offset
         *   LOAD_FIELD  rA, offset  (Same register, width & offset immediately reloaded!)
         *
         * DISABLED: the 6502 backend fuses the arithmetic producing the
         * stored value into direct memory ops (LOAD_FIELD+ADD+STORE_FIELD)
         * without materializing rA, so removing this reload leaves a stale
         * register.  (STORE_STACK/ZP variants below have no such fusion.)
         */
        if (0 && in0->opcode == OP_STORE_FIELD && in1->opcode == OP_LOAD_FIELD && in0->r_src == in1->r_src) {
            if (in0->imm_or_offset == in1->imm_or_offset && in0->r_dst == in1->r_dst) {
                in1->opcode = OP_NOP;
                eliminated++;
                if (stats) {
                    stats->instructions_removed++;
                    stats->bytes_saved += 8;
                    stats->cycles_saved += 8;
                }
            }
            /* If reloading into different register: MOV rB, rA */
            else if (in0->imm_or_offset == in1->imm_or_offset && in0->r_dst != in1->r_dst) {
                in1->opcode = OP_MOV;
                in1->r_src  = in0->r_dst;
                eliminated++;
                if (stats) {
                    stats->idioms_matched++;
                    stats->bytes_saved += 2;
                    stats->cycles_saved += 2;
                }
            }
        }

        /* Pattern:
         *   STORE_STACK rA, width, offset
         *   LOAD_STACK  rA, width, offset  (Same width & offset immediately reloaded!)
         */
        if (in0->opcode == OP_STORE_STACK && in1->opcode == OP_LOAD_STACK &&
            in0->imm_or_offset == in1->imm_or_offset &&
            ((in0->r_src == 1) == (in1->r_src == 1))) {
            if (in0->r_dst == in1->r_dst) {
                in1->opcode = OP_NOP;
                eliminated++;
                if (stats) {
                    stats->instructions_removed++;
                    stats->bytes_saved += (in0->r_src == 1) ? 7 : 12;
                    stats->cycles_saved += (in0->r_src == 1) ? 10 : 18;
                }
            } else {
                in1->opcode = OP_MOV;
                in1->r_src  = in0->r_dst;
                eliminated++;
                if (stats) {
                    stats->idioms_matched++;
                    stats->bytes_saved += 4;
                    stats->cycles_saved += 6;
                }
            }
        }

        /* Pattern:
         *   STORE_ZP / STORE_ZP_U8 followed by LOAD_ZP / LOAD_ZP_U8 at same ZP address
         */
        if (((in0->opcode == OP_STORE_ZP && in1->opcode == OP_LOAD_ZP) ||
             (in0->opcode == OP_STORE_ZP_U8 && in1->opcode == OP_LOAD_ZP_U8)) &&
            in0->imm_or_offset == in1->imm_or_offset) {
            if (in0->r_dst == in1->r_dst) {
                in1->opcode = OP_NOP;
                eliminated++;
                if (stats) {
                    stats->instructions_removed++;
                    stats->bytes_saved += (in0->opcode == OP_STORE_ZP_U8) ? 6 : 8;
                    stats->cycles_saved += (in0->opcode == OP_STORE_ZP_U8) ? 8 : 12;
                }
            } else {
                in1->opcode = OP_MOV;
                in1->r_src  = in0->r_dst;
                eliminated++;
                if (stats) {
                    stats->idioms_matched++;
                    stats->bytes_saved += 2;
                    stats->cycles_saved += 2;
                }
            }
        }

        if ((in0->opcode == OP_STORE_STACK32 && in1->opcode == OP_LOAD_STACK32 &&
             in0->imm_or_offset == in1->imm_or_offset) ||
            (in0->opcode == OP_STORE_ZP32 && in1->opcode == OP_LOAD_ZP32 &&
             in0->imm_or_offset == in1->imm_or_offset)) {
            uint8_t src_r = (in0->opcode == OP_STORE_ZP32) ? in0->r_src : in0->r_dst;
            if (src_r == in1->r_dst) {
                in1->opcode = OP_NOP;
            } else {
                in1->opcode = OP_MOV32;
                in1->r_src  = src_r;
            }
            eliminated++;
            if (stats) stats->instructions_removed++;
        }

        /* Pattern:
         *   LOAD_STACK rA, width, offset
         *   LOAD_STACK rA, width, offset  (Consecutive identical load into same register)
         *   (LOAD_FIELD variant disabled: the first load may be absorbed by a
         *    backend fusion that does not materialize the register.)
         */
        if (in0->opcode == OP_LOAD_STACK &&
            in1->opcode == in0->opcode &&
            in0->r_dst == in1->r_dst &&
            in0->r_src == in1->r_src &&
            in0->imm_or_offset == in1->imm_or_offset) {
            in1->opcode = OP_NOP;
            eliminated++;
            if (stats) {
                stats->instructions_removed++;
                stats->bytes_saved += (in0->opcode == OP_LOAD_STACK) ? 14 : 6;
                stats->cycles_saved += (in0->opcode == OP_LOAD_STACK) ? 20 : 8;
            }
        }

        /* Pattern: Double Store to same offset without read */
        if (in0->opcode == OP_STORE_FIELD && in1->opcode == OP_STORE_FIELD) {
            if (in0->imm_or_offset == in1->imm_or_offset) {
                in0->opcode = OP_NOP;
                eliminated++;
                if (stats) {
                    stats->instructions_removed++;
                    stats->bytes_saved += 8;
                    stats->cycles_saved += 8;
                }
            }
        }
        if (in0->opcode == OP_STORE_STACK && in1->opcode == OP_STORE_STACK &&
            in0->imm_or_offset == in1->imm_or_offset &&
            (in1->r_src != 1 || in0->r_src == 1)) {
            in0->opcode = OP_NOP;
            eliminated++;
            if (stats) {
                stats->instructions_removed++;
                stats->bytes_saved += 12;
                stats->cycles_saved += 18;
            }
        }

        /* Pattern: Adjacent SP_ADD / SP_SUB cancellation and combining */
        if ((in0->opcode == OP_SP_ADD || in0->opcode == OP_SP_SUB) &&
            (in1->opcode == OP_SP_ADD || in1->opcode == OP_SP_SUB)) {
            uint16_t n = in0->imm_or_offset;
            uint16_t m = in1->imm_or_offset;
            if (in0->opcode == in1->opcode) {
                if ((uint32_t)n + (uint32_t)m <= 255u) {
                    in0->imm_or_offset = (uint16_t)(n + m);
                    in1->opcode = OP_NOP;
                    eliminated++;
                    if (stats) {
                        stats->instructions_removed++;
                        stats->bytes_saved += 5;
                        stats->cycles_saved += 22;
                    }
                }
            } else {
                if (n == m) {
                    in0->opcode = OP_NOP;
                    in1->opcode = OP_NOP;
                    eliminated += 2;
                    if (stats) {
                        stats->instructions_removed += 2;
                        stats->bytes_saved += 10;
                        stats->cycles_saved += 44;
                    }
                } else if (n > m) {
                    in0->imm_or_offset = (uint16_t)(n - m);
                    in1->opcode = OP_NOP;
                    eliminated++;
                    if (stats) {
                        stats->instructions_removed++;
                        stats->bytes_saved += 5;
                        stats->cycles_saved += 22;
                    }
                } else {
                    in0->opcode = in1->opcode;
                    in0->imm_or_offset = (uint16_t)(m - n);
                    in1->opcode = OP_NOP;
                    eliminated++;
                    if (stats) {
                        stats->instructions_removed++;
                        stats->bytes_saved += 5;
                        stats->cycles_saved += 22;
                    }
                }
            }
        }

        /* Pattern: (expr & 255) stored immediately into 8-bit field/stack (r_src == 1) */
        int i2 = next_active_instr(prog, i1);
        if (i2 >= 0) {
            CxCInstr *in2 = &prog->code[i2];
            int i3 = next_active_instr(prog, i2);
            if (in0->opcode == OP_LOAD_IMM && in0->r_src == 0 && in0->imm_or_offset == 255 &&
                in1->opcode == OP_AND && in1->r_src == in0->r_dst && in1->r_dst != in0->r_dst &&
                (in2->opcode == OP_STORE_FIELD || in2->opcode == OP_STORE_STACK) &&
                in2->r_dst == in1->r_dst && in2->r_src == 1 &&
                (i3 < 0 || prog->code[i3].opcode != OP_RET)) {
                in0->opcode = OP_NOP;
                in1->opcode = OP_NOP;
                eliminated += 2;
                if (stats) {
                    stats->instructions_removed += 2;
                    stats->bytes_saved += 20;
                    stats->cycles_saved += 20;
                }
            }
        }
    }

    return eliminated;
}

/* Pass 4: Status Flag Check, Bit Branch & Condition Optimization */
int cxc_opt_pass_status_flags(CxCProgram *prog, CxCOptimizerStats *stats) {
    if (!prog) return 0;
    rebuild_ir_target_map(prog);
    int optimized = 0;

    for (int i = 0; i < prog->code_len; i++) {
        if (prog->code[i].opcode == OP_NOP || prog->code[i].opcode == OP_STACK_CHECK) continue;
        int i1 = next_active_instr(prog, i);
        if (i1 < 0) continue;
        int i2 = next_active_instr(prog, i1);
        if (i2 < 0) continue;
        CxCInstr *in0 = &prog->code[i];
        CxCInstr *in1 = &prog->code[i1];
        CxCInstr *in2 = &prog->code[i2];

        /* Pattern 1: Redundant comparison against zero before branch on flag/expression:
         *   LOAD_IMM rB, 0
         *   CMP_NE   rA, rB
         *   JNZ      rA, target  --> eliminates LOAD_IMM and CMP_NE, jumps directly
         */
        if (in0->opcode == OP_LOAD_IMM && in0->r_src == 0 && in0->imm_or_offset == 0) {
            uint8_t zero_reg = in0->r_dst;
            if (in1->opcode == OP_CMP_NE && in1->r_src == zero_reg) {
                uint8_t flag_reg = in1->r_dst;
                if ((in2->opcode == OP_JNZ || in2->opcode == OP_JZ) && in2->r_dst == flag_reg) {
                    in0->opcode = OP_NOP;
                    in1->opcode = OP_NOP;
                    optimized += 2;
                    if (stats) {
                        stats->flags_optimized++;
                        stats->branches_collapsed++;
                        stats->bytes_saved += 4;
                        stats->cycles_saved += 6;
                    }
                }
            }
        }

        /* Pattern 2: Single-bit mask / status flag check */
        if (in0->opcode == OP_LOAD_IMM && in0->r_src == 0) {
            uint16_t mask = in0->imm_or_offset;
            if (mask > 0 && (mask & (mask - 1)) == 0) {
                uint8_t mask_reg = in0->r_dst;
                if (in1->opcode == OP_AND && in1->r_src == mask_reg) {
                    uint8_t flag_reg = in1->r_dst;
                    if ((in2->opcode == OP_JZ || in2->opcode == OP_JNZ) && in2->r_dst == flag_reg) {
                        if (stats) {
                            stats->flags_optimized++;
                            if (mask <= 0x80) {
                                stats->bit_branches_matched++;
                            }
                            stats->bytes_saved += 2;
                            stats->cycles_saved += 4;
                        }
                    }
                }
            }
        }
    }

    /* Pattern 3: Inversion followed by conditional jump */
    for (int i = 0; i < prog->code_len; i++) {
        if (prog->code[i].opcode == OP_NOP || prog->code[i].opcode == OP_STACK_CHECK) continue;
        int i1 = next_active_instr(prog, i);
        if (i1 < 0) continue;
        CxCInstr *in0 = &prog->code[i];
        CxCInstr *in1 = &prog->code[i1];

        if (in0->opcode == OP_NOT) {
            if (in1->opcode == OP_JZ && in1->r_dst == in0->r_dst) {
                in0->opcode = OP_NOP;
                in1->opcode = OP_JNZ;
                optimized++;
                if (stats) {
                    stats->branches_collapsed++;
                    stats->bytes_saved += 2;
                    stats->cycles_saved += 2;
                }
            } else if (in1->opcode == OP_JNZ && in1->r_dst == in0->r_dst) {
                in0->opcode = OP_NOP;
                in1->opcode = OP_JZ;
                optimized++;
                if (stats) {
                    stats->branches_collapsed++;
                    stats->bytes_saved += 2;
                    stats->cycles_saved += 2;
                }
            }
        }
    }

    return optimized;
}

/* Pre-DCE Static printf() Format-String Call Lowering */
static int find_func_ip_by_name(const CxCProgram *prog, const char *name) {
    for (int s = 0; s < prog->symbols.count; s++) {
        if (prog->symbols.symbols[s].type == SYM_FUNC &&
            strcmp(prog->symbols.symbols[s].name, name) == 0) {
            return prog->symbols.symbols[s].func_entry_ip;
        }
    }
    return -1;
}

/* Pass 5: Dead Code & Redundant Jump Elimination */
int cxc_opt_pass_dead_code_elimination(CxCProgram *prog, CxCOptimizerStats *stats) {
    if (!prog) return 0;
    int eliminated = 0;

    for (int i = 0; i < prog->code_len; i++) {
        CxCInstr *in = &prog->code[i];

        /* Jump threading: JMP/cond-branch targeting an unconditional JMP */
        if (in->opcode == OP_JMP || is_cond_branch_op(in->opcode)) {
            int t = (int)in->imm_or_offset;
            if (t >= 0 && t < prog->code_len && prog->code[t].opcode == OP_JMP &&
                (int)prog->code[t].imm_or_offset != t) {
                in->imm_or_offset = prog->code[t].imm_or_offset;
                eliminated++;
                if (stats) {
                    stats->branches_collapsed++;
                    stats->cycles_saved += 3;
                }
            }
        }

        /* JMP / cond-branch to immediately next active instruction */
        if (in->opcode == OP_JMP || is_cond_branch_op(in->opcode)) {
            int next_valid = i + 1;
            while (next_valid < prog->code_len &&
                   (prog->code[next_valid].opcode == OP_NOP || prog->code[next_valid].opcode == OP_STACK_CHECK)) {
                next_valid++;
            }
            if ((int)in->imm_or_offset == next_valid) {
                in->opcode = OP_NOP;
                eliminated++;
                if (stats) {
                    stats->instructions_removed++;
                    stats->bytes_saved += 3;
                    stats->cycles_saved += 3;
                }
                continue;
            }
        }

        /* Branch-over-jump: JZ L_A; JMP L_B; L_A: -> JNZ L_B */
        if (in->opcode == OP_JZ || in->opcode == OP_JNZ) {
            int i1 = next_active_instr(prog, i);
            if (i1 >= 0 && !is_ir_target(prog, i1) && prog->code[i1].opcode == OP_JMP) {
                int after_jmp = i1 + 1;
                while (after_jmp < prog->code_len &&
                       (prog->code[after_jmp].opcode == OP_NOP || prog->code[after_jmp].opcode == OP_STACK_CHECK)) {
                    after_jmp++;
                }
                if ((int)in->imm_or_offset == after_jmp) {
                    in->opcode = (in->opcode == OP_JZ) ? OP_JNZ : OP_JZ;
                    in->imm_or_offset = prog->code[i1].imm_or_offset;
                    prog->code[i1].opcode = OP_NOP;
                    eliminated++;
                    if (stats) {
                        stats->branches_collapsed++;
                        stats->instructions_removed++;
                        stats->bytes_saved += 3;
                        stats->cycles_saved += 3;
                    }
                }
            }
        }
    }

    /* Uncalled Function & Reachability Analysis */
    if (prog->entry_ip >= 0 && prog->entry_ip < prog->code_len) {
        rebuild_ir_target_map(prog);
        static bool reachable[CXC_MAX_CODE_SIZE];
        memset(reachable, 0, sizeof(reachable));

        static int queue[CXC_MAX_CODE_SIZE];
        int q_head = 0, q_tail = 0;

        /* Seed queue with program entry point */
        queue[q_tail++] = prog->entry_ip;
        reachable[prog->entry_ip] = true;

        /* Seed queue with exported or indirect-referenced function entry points */
        for (int s = 0; s < prog->symbols.count; s++) {
            if (prog->symbols.symbols[s].type == SYM_FUNC &&
                (prog->symbols.symbols[s].is_exported || prog->symbols.symbols[s].is_referenced)) {
                int f_ip = prog->symbols.symbols[s].func_entry_ip;
                if (f_ip >= 0 && f_ip < prog->code_len && !reachable[f_ip]) {
                    queue[q_tail++] = f_ip;
                    reachable[f_ip] = true;
                }
            }
        }

        /* Seed queue with function targets stored in jump tables */
        for (int f = 0; f < prog->packet.field_count; f++) {
            const CxCPacketField *pf = &prog->packet.fields[f];
            if (pf->is_table && pf->table_len > 0) {
                for (int t = 0; t < pf->table_len; t++) {
                    uint32_t rv = (uint32_t)pf->table_data[t];
                    if (rv & CXC_TBL_FUNC_TAG) {
                        int f_ip = (int)(rv & 0xFFFFu);
                        if (f_ip >= 0 && f_ip < prog->code_len && !reachable[f_ip]) {
                            queue[q_tail++] = f_ip;
                            reachable[f_ip] = true;
                        }
                    }
                }
            }
        }

        /* Seed queue with scalar function-address loads (OP_LOAD_IMM r_src == 1) */
        for (int i = 0; i < prog->code_len; i++) {
            if (prog->code[i].opcode == OP_LOAD_IMM && prog->code[i].r_src == 1) {
                int f_ip = (int)prog->code[i].imm_or_offset;
                if (f_ip >= 0 && f_ip < prog->code_len && !reachable[f_ip]) {
                    queue[q_tail++] = f_ip;
                    reachable[f_ip] = true;
                }
            }
        }

        /* Traverse control flow graph */
        while (q_head < q_tail) {
            int ip = queue[q_head++];
            if (ip < 0 || ip >= prog->code_len) continue;

            CxCInstr *in = &prog->code[ip];
            if (in->opcode == OP_NOP) {
                if (ip + 1 < prog->code_len && !reachable[ip + 1]) {
                    reachable[ip + 1] = true;
                    queue[q_tail++] = ip + 1;
                }
                continue;
            }

            if (in->opcode == OP_RET || in->opcode == OP_HALT) {
                continue;
            } else if (in->opcode == OP_JMP) {
                int target = in->imm_or_offset;
                if (target >= 0 && target < prog->code_len && !reachable[target]) {
                    reachable[target] = true;
                    queue[q_tail++] = target;
                }
            } else if (is_cond_branch_op(in->opcode)) {
                int target = in->imm_or_offset;
                if (target >= 0 && target < prog->code_len && !reachable[target]) {
                    reachable[target] = true;
                    queue[q_tail++] = target;
                }
                if (ip + 1 < prog->code_len && !reachable[ip + 1]) {
                    reachable[ip + 1] = true;
                    queue[q_tail++] = ip + 1;
                }
            } else if (in->opcode == OP_CALL_INTERNAL) {
                int callee = in->imm_or_offset;
                if (callee >= 0 && callee < prog->code_len && !reachable[callee]) {
                    reachable[callee] = true;
                    queue[q_tail++] = callee;
                }
                if (ip + 1 < prog->code_len && !reachable[ip + 1]) {
                    reachable[ip + 1] = true;
                    queue[q_tail++] = ip + 1;
                }
            } else if (in->opcode == OP_RAW_ASM) {
                if (in->imm_or_offset < (uint16_t)prog->asm_count) {
                    const char *ap = prog->asm_table[in->imm_or_offset];
                    while (*ap) {
                        while (*ap && (*ap == ' ' || *ap == '\t' || *ap == '\r' || *ap == '\n')) ap++;
                        if (!*ap) break;
                        if ((ap[0] == 'j' || ap[0] == 'J') &&
                            (ap[1] == 's' || ap[1] == 'S' || ap[1] == 'm' || ap[1] == 'M') &&
                            (ap[2] == 'r' || ap[2] == 'R' || ap[2] == 'p' || ap[2] == 'P') &&
                            (ap[3] == ' ' || ap[3] == '\t')) {
                            const char *tp = ap + 4;
                            while (*tp == ' ' || *tp == '\t') tp++;
                            char sym_name[48]; int si = 0;
                            while (*tp && (isalnum((unsigned char)*tp) || *tp == '_') && si < 47) {
                                sym_name[si++] = *tp++;
                            }
                            sym_name[si] = '\0';
                            if (si > 0) {
                                int f_ip = find_func_ip_by_name(prog, sym_name);
                                if (f_ip >= 0 && f_ip < prog->code_len && !reachable[f_ip]) {
                                    reachable[f_ip] = true;
                                    queue[q_tail++] = f_ip;
                                }
                            }
                        }
                        while (*ap && *ap != '\n') ap++;
                    }
                }
                if (ip + 1 < prog->code_len && !reachable[ip + 1]) {
                    reachable[ip + 1] = true;
                    queue[q_tail++] = ip + 1;
                }
            } else {
                if (ip + 1 < prog->code_len && !reachable[ip + 1]) {
                    reachable[ip + 1] = true;
                    queue[q_tail++] = ip + 1;
                }
            }
        }

        /* Eliminate unreachable instructions */
        for (int i = 0; i < prog->code_len; i++) {
            if (!reachable[i] && prog->code[i].opcode != OP_NOP) {
                prog->code[i].opcode = OP_NOP;
                eliminated++;
                if (stats) {
                    stats->instructions_removed++;
                    stats->bytes_saved += 3;
                    stats->cycles_saved += 3;
                }
            }
        }
    }

    return eliminated;
}

/* Pass 6: NOP Compaction and Jump Target Adjustment */
int cxc_opt_pass_compact_nops(CxCProgram *prog, CxCOptimizerStats *stats) {
    if (!prog) return 0;

    static int remap[CXC_MAX_CODE_SIZE];
    int new_len = 0;

    for (int i = 0; i < prog->code_len; i++) {
        if (prog->code[i].opcode != OP_NOP) {
            remap[i] = new_len++;
        } else {
            remap[i] = -1;
        }
    }

    if (new_len == prog->code_len) {
        return 0; /* No NOPs to compact */
    }

    /* For targets pointing to NOPs, point to next non-NOP instruction */
    for (int i = 0; i < prog->code_len; i++) {
        if (remap[i] == -1) {
            int target = i + 1;
            while (target < prog->code_len && remap[target] == -1) {
                target++;
            }
            remap[i] = (target < prog->code_len) ? remap[target] : new_len;
        }
    }

    /* Compact instructions and update jump/branch/indirect-addr targets */
    int write_idx = 0;
    for (int i = 0; i < prog->code_len; i++) {
        if (prog->code[i].opcode != OP_NOP) {
            CxCInstr in = prog->code[i];
            if (in.opcode == OP_JMP || is_cond_branch_op(in.opcode) ||
                in.opcode == OP_CALL_INTERNAL ||
                (in.opcode == OP_LOAD_IMM && in.r_src == 1)) {
                if (in.imm_or_offset < prog->code_len) {
                    in.imm_or_offset = (uint16_t)remap[in.imm_or_offset];
                }
            }
            prog->code[write_idx++] = in;
        }
    }

    /* Update entry IP */
    if (prog->entry_ip >= 0 && prog->entry_ip < prog->code_len) {
            prog->entry_ip = remap[prog->entry_ip];
    }

    /* Update function pointers inside packet jump tables */
    for (int f = 0; f < prog->packet.field_count; f++) {
        CxCPacketField *pf = &prog->packet.fields[f];
        if (pf->is_table && pf->table_len > 0) {
            for (int t = 0; t < pf->table_len; t++) {
                uint32_t rv = (uint32_t)pf->table_data[t];
                if (rv & CXC_TBL_FUNC_TAG) {
                    uint16_t old_ip = (uint16_t)(rv & 0xFFFFu);
                    if (old_ip < prog->code_len) {
                        pf->table_data[t] = (int32_t)((uint32_t)remap[old_ip] | CXC_TBL_FUNC_TAG);
                    }
                }
            }
        }
    }

    /* Update symbol table function entry points */
    for (int s = 0; s < prog->symbols.count; s++) {
        CxCSymbol *sym = &prog->symbols.symbols[s];
        if (sym->type == SYM_FUNC) {
            if (sym->func_entry_ip >= 0 && sym->func_entry_ip < prog->code_len &&
                prog->code[sym->func_entry_ip].opcode == OP_NOP) {
                sym->func_entry_ip = -1;
                sym->offset = 0xFFFFu;
                continue;
            }
            if (sym->offset < prog->code_len) {
                sym->offset = (uint16_t)remap[sym->offset];
            }
            if (sym->func_entry_ip >= 0 && sym->func_entry_ip < prog->code_len) {
                sym->func_entry_ip = remap[sym->func_entry_ip];
            }
        }
    }

    int removed = prog->code_len - write_idx;
    prog->code_len = write_idx;

    if (stats) {
        stats->instructions_removed += removed;
    }

    return removed;
}

/* Data-driven IR Optimization Template Table */
typedef enum {
    IR_C_NONE       = 0,
    IR_C_IMM0       = 1 << 0, /* imm_or_offset == 0 && r_src == 0 */
    IR_C_SRC_DST0   = 1 << 1, /* r_src == i0->r_dst */
    IR_C_DST_DST0   = 1 << 2, /* r_dst == i0->r_dst */
    IR_C_DST_DST1   = 1 << 3  /* r_dst == i1->r_dst */
} IRTemplateConstraint;

typedef struct {
    uint8_t   len;
    CxCOpcode ops[3];
    uint8_t   c[3];
    CxCOpcode rep_op;
    uint8_t   rep_dst_idx; /* index 0..2 */
    uint8_t   rep_src_idx; /* index 0..2, or 0xFF for 0 */
    uint8_t   rep_imm_idx; /* index 0..2, or 0xFF for 0 */
} IRTemplateRule;

static const IRTemplateRule g_ir_opt_rules[] = {
    /* Compare-to-zero + conditional branch -> fused conditional branch */
    { 3, { OP_LOAD_IMM, OP_CMP_EQ, OP_JZ  }, { IR_C_IMM0, IR_C_SRC_DST0, IR_C_DST_DST1 }, OP_JNZ, 1, 0xFF, 2 },
    { 3, { OP_LOAD_IMM, OP_CMP_NE, OP_JZ  }, { IR_C_IMM0, IR_C_SRC_DST0, IR_C_DST_DST1 }, OP_JZ,  1, 0xFF, 2 },
    { 3, { OP_LOAD_IMM, OP_CMP_EQ, OP_JNZ }, { IR_C_IMM0, IR_C_SRC_DST0, IR_C_DST_DST1 }, OP_JZ,  1, 0xFF, 2 },
    { 3, { OP_LOAD_IMM, OP_CMP_NE, OP_JNZ }, { IR_C_IMM0, IR_C_SRC_DST0, IR_C_DST_DST1 }, OP_JNZ, 1, 0xFF, 2 },
    /* Compare + conditional branch -> fused compare-branch (no 0/1 materialization) */
    { 2, { OP_CMP_EQ,  OP_JZ,  OP_NOP }, { IR_C_NONE, IR_C_DST_DST0, 0 }, OP_BR_NE,  0, 0, 1 },
    { 2, { OP_CMP_NE,  OP_JZ,  OP_NOP }, { IR_C_NONE, IR_C_DST_DST0, 0 }, OP_BR_EQ,  0, 0, 1 },
    { 2, { OP_CMP_LT,  OP_JZ,  OP_NOP }, { IR_C_NONE, IR_C_DST_DST0, 0 }, OP_BR_GE,  0, 0, 1 },
    { 2, { OP_CMP_LE,  OP_JZ,  OP_NOP }, { IR_C_NONE, IR_C_DST_DST0, 0 }, OP_BR_GT,  0, 0, 1 },
    { 2, { OP_CMP_GT,  OP_JZ,  OP_NOP }, { IR_C_NONE, IR_C_DST_DST0, 0 }, OP_BR_LE,  0, 0, 1 },
    { 2, { OP_CMP_GE,  OP_JZ,  OP_NOP }, { IR_C_NONE, IR_C_DST_DST0, 0 }, OP_BR_LT,  0, 0, 1 },
    { 2, { OP_CMP_SLT, OP_JZ,  OP_NOP }, { IR_C_NONE, IR_C_DST_DST0, 0 }, OP_BR_SGE, 0, 0, 1 },
    { 2, { OP_CMP_SLE, OP_JZ,  OP_NOP }, { IR_C_NONE, IR_C_DST_DST0, 0 }, OP_BR_SGT, 0, 0, 1 },
    { 2, { OP_CMP_SGT, OP_JZ,  OP_NOP }, { IR_C_NONE, IR_C_DST_DST0, 0 }, OP_BR_SLE, 0, 0, 1 },
    { 2, { OP_CMP_SGE, OP_JZ,  OP_NOP }, { IR_C_NONE, IR_C_DST_DST0, 0 }, OP_BR_SLT, 0, 0, 1 },
    { 2, { OP_CMP_EQ,  OP_JNZ, OP_NOP }, { IR_C_NONE, IR_C_DST_DST0, 0 }, OP_BR_EQ,  0, 0, 1 },
    { 2, { OP_CMP_NE,  OP_JNZ, OP_NOP }, { IR_C_NONE, IR_C_DST_DST0, 0 }, OP_BR_NE,  0, 0, 1 },
    { 2, { OP_CMP_LT,  OP_JNZ, OP_NOP }, { IR_C_NONE, IR_C_DST_DST0, 0 }, OP_BR_LT,  0, 0, 1 },
    { 2, { OP_CMP_LE,  OP_JNZ, OP_NOP }, { IR_C_NONE, IR_C_DST_DST0, 0 }, OP_BR_LE,  0, 0, 1 },
    { 2, { OP_CMP_GT,  OP_JNZ, OP_NOP }, { IR_C_NONE, IR_C_DST_DST0, 0 }, OP_BR_GT,  0, 0, 1 },
    { 2, { OP_CMP_GE,  OP_JNZ, OP_NOP }, { IR_C_NONE, IR_C_DST_DST0, 0 }, OP_BR_GE,  0, 0, 1 },
    { 2, { OP_CMP_SLT, OP_JNZ, OP_NOP }, { IR_C_NONE, IR_C_DST_DST0, 0 }, OP_BR_SLT, 0, 0, 1 },
    { 2, { OP_CMP_SLE, OP_JNZ, OP_NOP }, { IR_C_NONE, IR_C_DST_DST0, 0 }, OP_BR_SLE, 0, 0, 1 },
    { 2, { OP_CMP_SGT, OP_JNZ, OP_NOP }, { IR_C_NONE, IR_C_DST_DST0, 0 }, OP_BR_SGT, 0, 0, 1 },
    { 2, { OP_CMP_SGE, OP_JNZ, OP_NOP }, { IR_C_NONE, IR_C_DST_DST0, 0 }, OP_BR_SGE, 0, 0, 1 },
    /* Logical NOT + conditional branch -> inverted branch */
    { 2, { OP_NOT, OP_JZ,  OP_NOP }, { IR_C_NONE, IR_C_DST_DST0, 0 }, OP_JNZ, 0, 0xFF, 1 },
    { 2, { OP_NOT, OP_JNZ, OP_NOP }, { IR_C_NONE, IR_C_DST_DST0, 0 }, OP_JZ,  0, 0xFF, 1 },
    /* Zero-identity & zero-absorbing ALU folding */
    { 2, { OP_LOAD_IMM, OP_ADD, OP_NOP }, { IR_C_IMM0, IR_C_SRC_DST0, 0 }, OP_NOP,      0, 0xFF, 0xFF },
    { 2, { OP_LOAD_IMM, OP_SUB, OP_NOP }, { IR_C_IMM0, IR_C_SRC_DST0, 0 }, OP_NOP,      0, 0xFF, 0xFF },
    { 2, { OP_LOAD_IMM, OP_OR,  OP_NOP }, { IR_C_IMM0, IR_C_SRC_DST0, 0 }, OP_NOP,      0, 0xFF, 0xFF },
    { 2, { OP_LOAD_IMM, OP_XOR, OP_NOP }, { IR_C_IMM0, IR_C_SRC_DST0, 0 }, OP_NOP,      0, 0xFF, 0xFF },
    { 2, { OP_LOAD_IMM, OP_MUL, OP_NOP }, { IR_C_IMM0, IR_C_SRC_DST0, 0 }, OP_LOAD_IMM, 1, 0xFF, 0xFF },
    { 2, { OP_LOAD_IMM, OP_AND, OP_NOP }, { IR_C_IMM0, IR_C_SRC_DST0, 0 }, OP_LOAD_IMM, 1, 0xFF, 0xFF },
};

static bool check_ir_constraint(const CxCInstr *in, const CxCInstr *w0, const CxCInstr *w1, uint8_t c) {
    if ((c & IR_C_IMM0) && !(in->imm_or_offset == 0 && in->r_src == 0)) return false;
    if ((c & IR_C_SRC_DST0) && in->r_src != w0->r_dst) return false;
    if ((c & IR_C_DST_DST0) && in->r_dst != w0->r_dst) return false;
    if ((c & IR_C_DST_DST1) && in->r_dst != w1->r_dst) return false;
    return true;
}

static int cxc_opt_pass_ir_templates(CxCProgram *prog, CxCOptimizerStats *stats) {
    if (!prog) return 0;
    rebuild_ir_target_map(prog);
    int changes = 0;
    const int nrules = (int)(sizeof(g_ir_opt_rules) / sizeof(g_ir_opt_rules[0]));
    for (int i = 0; i < prog->code_len; i++) {
        if (prog->code[i].opcode == OP_NOP || prog->code[i].opcode == OP_STACK_CHECK) continue;
        int i1 = next_active_instr(prog, i);
        if (i1 < 0) continue;
        int i2 = next_active_instr(prog, i1);
        CxCInstr *w[3] = { &prog->code[i], &prog->code[i1], (i2 >= 0) ? &prog->code[i2] : NULL };
        for (int r = 0; r < nrules; r++) {
            const IRTemplateRule *rule = &g_ir_opt_rules[r];
            if (rule->len == 3 && !w[2]) continue;
            bool match = true;
            for (int k = 0; k < rule->len; k++) {
                if (w[k]->opcode != rule->ops[k] || !check_ir_constraint(w[k], w[0], w[1], rule->c[k])) {
                    match = false;
                    break;
                }
            }
            if (!match) continue;
            CxCInstr snap[3] = { *w[0], *w[1], w[2] ? *w[2] : (CxCInstr){0} };
            int target_slot = rule->len - 1;
            for (int k = 0; k < target_slot; k++) w[k]->opcode = OP_NOP;
            w[target_slot]->opcode = rule->rep_op;
            w[target_slot]->r_dst = (rule->rep_dst_idx < 3) ? snap[rule->rep_dst_idx].r_dst : 0;
            w[target_slot]->r_src = (rule->rep_src_idx < 3) ? snap[rule->rep_src_idx].r_src : 0;
            w[target_slot]->imm_or_offset = (rule->rep_imm_idx < 3) ? snap[rule->rep_imm_idx].imm_or_offset : 0;
            changes++;
            if (stats) {
                stats->idioms_matched++;
                stats->instructions_removed += (rule->len - (rule->rep_op != OP_NOP ? 1 : 0));
                stats->bytes_saved += 8 * (rule->len - 1);
            }
            break;
        }
    }
    return changes;
}

/* Master Pipeline Runner */
int cxc_optimize_program(CxCProgram *prog, int opt_level, CxCOptimizerStats *stats) {
    if (!prog) return 0;

    if (stats) {
        memset(stats, 0, sizeof(*stats));
        stats->opt_level = opt_level;
    }

    int total_changes = 0;

    /* Reachability-seeded DCE runs unconditionally (even at -O0) */
    if (opt_level <= 0) {
        total_changes += cxc_opt_pass_dead_code_elimination(prog, stats);
        cxc_opt_pass_compact_nops(prog, stats);
        return total_changes;
    }

    /* Pass 1: IR template optimization, constant folding & power-of-two strength reduction */
    total_changes += cxc_opt_pass_ir_templates(prog, stats);
    total_changes += cxc_opt_pass_constant_folding(prog, stats);
    total_changes += cxc_opt_pass_algebraic_simplification(prog, stats);

    /* Pass 2: (call-site lowering handled declaratively via #fnlower in c_parser.c) */

    /* Pass 3+: Redundant load/store, status flags, and reachability-seeded DCE */
    int max_rounds = (opt_level >= 2) ? 4 : 1;
    for (int round = 0; round < max_rounds; round++) {
        int rc = 0;
        rc += cxc_opt_pass_ir_templates(prog, stats);
        rc += cxc_opt_pass_constant_folding(prog, stats);
        rc += cxc_opt_pass_algebraic_simplification(prog, stats);
        rc += cxc_opt_pass_redundant_load_store(prog, stats);
        rc += cxc_opt_pass_status_flags(prog, stats);
        rc += cxc_opt_pass_dead_code_elimination(prog, stats);
        total_changes += rc;
        if (rc == 0) break;
    }

    cxc_opt_pass_compact_nops(prog, stats);

    return total_changes;
}
