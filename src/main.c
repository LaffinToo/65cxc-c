#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _MSC_VER
#include <strings.h>
#endif
#include <stdint.h>
#include <stdbool.h>
#ifdef _WIN32
#include <io.h>
#include <fcntl.h>
#else
#include <unistd.h>
#endif

#include "cxc.h"
#include "cxc_target_6502.h"
#include "c_parser.h"
#include "c_preprocessor.h"
#include "cxc_optimizer.h"
#include "clcl/tini.h"

static char *read_stream_text(FILE *f) {
    size_t cap = 8192;
    size_t len = 0;
    char *buf = (char *)malloc(cap);
    if (!buf) return NULL;
    size_t rd;
    while ((rd = fread(buf + len, 1, cap - len - 1, f)) > 0) {
        len += rd;
        if (len + 1 >= cap) {
            cap *= 2;
            char *nb = (char *)realloc(buf, cap);
            if (!nb) { free(buf); return NULL; }
            buf = nb;
        }
    }
    buf[len] = '\0';
    return buf;
}

static char *read_file_text(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0) { fclose(f); return NULL; }
    char *buf = (char *)malloc(sz + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t rd = fread(buf, 1, sz, f);
    buf[rd] = '\0';
    fclose(f);
    return buf;
}

static bool load_profile_tini(const char *name, const char **include_paths, int inc_count, TiniDoc *doc) {
    char path[512];
    for (int i = 0; i < inc_count; i++) {
        if (include_paths[i] && snprintf(path, sizeof(path), "%s/profiles/%s.tini", include_paths[i], name) >= 0 &&
            tini_parse_file(doc, path)) return true;
    }
    if (snprintf(path, sizeof(path), "inc_cxcc/profiles/%s.tini", name) >= 0 && tini_parse_file(doc, path)) return true;
    if (snprintf(path, sizeof(path), "profiles/%s.tini", name) >= 0 && tini_parse_file(doc, path)) return true;
    if (snprintf(path, sizeof(path), "%s.tini", name) >= 0 && tini_parse_file(doc, path)) return true;
    return false;
}

/* CPU variant definitions (inc_cxcc/cpus.tini): [cpu/<name>] base=/disable=. */
static bool load_cpus_tini(const char **include_paths, int inc_count, TiniDoc *doc) {
    char path[512];
    for (int i = 0; i < inc_count; i++) {
        if (include_paths[i] && snprintf(path, sizeof(path), "%s/cpus.tini", include_paths[i]) >= 0 &&
            tini_parse_file(doc, path)) return true;
    }
    if (snprintf(path, sizeof(path), "inc_cxcc/cpus.tini") >= 0 && tini_parse_file(doc, path)) return true;
    if (snprintf(path, sizeof(path), "cpus.tini") >= 0 && tini_parse_file(doc, path)) return true;
    return false;
}

static void print_help(const char *exe_name) {
    printf("=================================================================\n");
    printf("     cxc-c -- Small-C to CxC / MOS 65C02 Compiler Engine\n");
    printf("     Integrated AOT Architecture | Single-Pass Zero-AST\n");
    printf("=================================================================\n");
    printf("Usage:\n");
    printf("  %s <file.c> [options]\n\n", exe_name);
    printf("Optimization Levels:\n");
    printf("  -O0                     Disable optimizations (raw single-pass default)\n");
    printf("  -O, -O1                 Basic constant folding & dead code elimination\n");
    printf("  -O2                     Full multi-pass optimization & peephole passes\n\n");
    printf("Output Formats:\n");
    printf("  --format <asm|bin|dos33|prodos> Target output format:\n");
    printf("                            asm   - Emit MOS 6502/65C02 assembly (.s)\n");
    printf("                            bin   - Emit raw 6502 binary (.bin)\n");
    printf("                            dos33 - Emit Apple // DOS 3.3 binary (< $A000, .b)\n");
    printf("                            prodos - Emit raw ProDOS SYS binary (org $2000, quit exit)\n");
    printf("  --profile <name>[/<format>] Machine profile (apple2[/raw|dos33|prodos], c64, bbc, raw; default: apple2)\n");
    printf("  --cpu <name>          Target CPU: 6502, 65c02, or any [cpu/<name>] in cpus.tini (default: from profile cpu=)\n");
    printf("  --string-hb             Emit high-bit terminated strings (.asciihb, _CXC_C_STRING=1)\n");
    printf("  -o, --out <path>        Output file path\n\n");
    printf("Configuration Options:\n");
    printf("  --org <addr>            Code load address (default: 0x0800, e.g. 0x2000)\n");
    printf("  --rom                   Build EPROM image with $FFFA..$FFFF hardware vectors\n");
    printf("  --rom-size <size>       ROM image capacity: 8k, 12k, 16k, 32k (default: 12k)\n");
    printf("  --routine               Emit standalone callable subroutine (no STP preamble, RTS)\n");
    printf("  --reloc                 Emit self-relocating binary with runtime delta slide\n");
    printf("  --assemble              Assemble standalone 6502/65C02 .s/.asm source directly\n");
    printf("  --data <front|end|ext>  Data placement policy (default: front)\n");
    printf("  --data-addr <addr>      External data address for --data ext\n");
    printf("  --zp-lomem <addr>       LOMEM zero-page pointer (default: $69)\n");
    printf("  --zp-sp <addr>          SP zero-page pointer (default: $6F)\n");
    printf("  --zp-himem <addr>       HIMEM zero-page pointer (default: $73)\n");
    printf("  --himem <addr>          Fallback HIMEM address (default: $9600)\n");
    printf("  --name <name>           Module name override\n");
    printf("  -I <dir>                Add include search directory\n");
    printf("  -L <dir>                Add library search directory\n");
    printf("  -q, --quiet             Quiet mode (suppress banners for pipe filters)\n");
    printf("  -v, --verbose           Print verbose compilation details\n");
    printf("  -h, --help              Show this help screen\n");
    printf("=================================================================\n");
}

int main(int argc, char **argv) {
    const char *in_path     = NULL;
    const char *in_paths[32];
    int         in_count    = 0;
    const char *out_path    = NULL;
    const char *format      = NULL;
    const char *module_name = NULL;
    const char *include_paths[C_MAX_INCLUDE_PATHS];
    int inc_count           = 0;
    const char *lib_paths[C_MAX_LIB_PATHS];
    int lib_count           = 0;
    const char *profile     = NULL;
    uint16_t org            = 0x0800;
    uint8_t data_mode       = 0; /* front */
    uint16_t data_addr      = 0x0000;
    bool is_rom             = false;
    uint16_t rom_size       = 12288; /* 12 KB cx65 default */
    bool is_routine         = false;
    bool is_reloc           = false;
    bool is_apple2          = false;
    bool string_hb          = false;
    bool is_assemble        = false;
    int cpu_override        = -1; /* -1=from profile, 0=65c02, 1=6502 */
    char cpu_name_override[32] = ""; /* --cpu <name>: cpus.tini entry, wins over profile cpu= */
    uint8_t zp_lomem        = 0x69;
    uint8_t zp_sp           = 0x6F;
    uint8_t zp_himem        = 0x73;
    uint16_t default_himem  = 0x9600;
    uint16_t cout_addr      = 0xFDED;
    bool org_explicit       = false;
    bool zp_lomem_explicit  = false;
    bool zp_sp_explicit     = false;
    bool zp_himem_explicit  = false;
    bool himem_explicit     = false;
    uint8_t profile_exit_mode = 0;
    uint16_t profile_quit_addr = 0xE000;
    uint16_t profile_ceiling = 0;
    int opt_level           = 0;
    bool verbose            = false;
    (void)verbose;
    bool quiet              = false;

    if (argc < 2) {
#ifdef _WIN32
        if (!_isatty(_fileno(stdin))) {
#else
        if (!isatty(fileno(stdin))) {
#endif
            in_path = "-";
        } else {
            print_help(argv[0]);
            return 1;
        }
    }

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            print_help(argv[0]);
            return 0;
        } else if (strcmp(argv[i], "-O0") == 0) {
            opt_level = 0;
        } else if (strcmp(argv[i], "-O1") == 0 || strcmp(argv[i], "-O") == 0) {
            opt_level = 1;
        } else if (strcmp(argv[i], "-O2") == 0) {
            opt_level = 2;
        } else if (strcmp(argv[i], "-q") == 0 || strcmp(argv[i], "--quiet") == 0) {
            quiet = true;
        } else if (strcmp(argv[i], "-o") == 0 || strcmp(argv[i], "--out") == 0) {
            if (++i < argc) out_path = argv[i];
        } else if (strcmp(argv[i], "-I") == 0) {
            if (++i < argc && inc_count < C_MAX_INCLUDE_PATHS) {
                include_paths[inc_count++] = argv[i];
            }
        } else if (strncmp(argv[i], "-I", 2) == 0 && strlen(argv[i]) > 2) {
            if (inc_count < C_MAX_INCLUDE_PATHS) {
                include_paths[inc_count++] = argv[i] + 2;
            }
        } else if (strcmp(argv[i], "-L") == 0) {
            if (++i < argc && lib_count < C_MAX_LIB_PATHS) {
                lib_paths[lib_count++] = argv[i];
            }
        } else if (strncmp(argv[i], "-L", 2) == 0 && strlen(argv[i]) > 2) {
            if (lib_count < C_MAX_LIB_PATHS) {
                lib_paths[lib_count++] = argv[i] + 2;
            }
        } else if (strcmp(argv[i], "--format") == 0) {
            if (++i < argc) format = argv[i];
        } else if (strcmp(argv[i], "--profile") == 0) {
            if (++i < argc) profile = argv[i];
        } else if (strcmp(argv[i], "--cpu") == 0) {
            if (++i < argc) {
                /* Any cpus.tini entry name is accepted (6502/65c02 set the
                 * numeric family immediately; variants resolve after the
                 * cpus.tini load, unknown names are errors there). */
                strncpy(cpu_name_override, argv[i], sizeof(cpu_name_override) - 1);
                cpu_name_override[sizeof(cpu_name_override) - 1] = '\0';
                if (strcasecmp(argv[i], "6502") == 0) cpu_override = 1;
                else if (strcasecmp(argv[i], "65c02") == 0) cpu_override = 0;
            }
        } else if (strcmp(argv[i], "--string-hb") == 0) {
            string_hb = true;
        } else if (strcmp(argv[i], "--assemble") == 0) {
            is_assemble = true;
        } else if (strcmp(argv[i], "--org") == 0) {
            if (++i < argc) {
                org_explicit = true;
                if (argv[i][0] == '$') org = (uint16_t)strtoul(argv[i] + 1, NULL, 16);
                else org = (uint16_t)strtoul(argv[i], NULL, 0);
            }
        } else if (strcmp(argv[i], "--rom") == 0) {
            is_rom = true;
            org_explicit = true;
            if (org == 0x0800) org = 0xD000;
        } else if (strcmp(argv[i], "--rom-size") == 0) {
            if (++i < argc) {
                if (strcasecmp(argv[i], "8k") == 0) rom_size = 8192;
                else if (strcasecmp(argv[i], "12k") == 0) rom_size = 12288;
                else if (strcasecmp(argv[i], "16k") == 0) rom_size = 16384;
                else if (strcasecmp(argv[i], "32k") == 0) rom_size = 32768;
                else rom_size = (uint16_t)strtoul(argv[i], NULL, 0);
            }
        } else if (strcmp(argv[i], "--routine") == 0) {
            is_routine = true;
        } else if (strcmp(argv[i], "--reloc") == 0) {
            is_reloc = true;
        } else if (strcmp(argv[i], "--data") == 0) {
            if (++i < argc) {
                if (strcmp(argv[i], "front") == 0) data_mode = 0;
                else if (strcmp(argv[i], "end") == 0) data_mode = 1;
                else if (strcmp(argv[i], "ext") == 0) data_mode = 2;
            }
        } else if (strcmp(argv[i], "--data-addr") == 0) {
            if (++i < argc) data_addr = (uint16_t)strtoul(argv[i], NULL, 0);
        } else if (strcmp(argv[i], "--zp-lomem") == 0) {
            if (++i < argc) {
                zp_lomem_explicit = true;
                zp_lomem = (uint8_t)((argv[i][0] == '$') ? strtoul(argv[i] + 1, NULL, 16) : strtoul(argv[i], NULL, 0));
            }
        } else if (strcmp(argv[i], "--zp-sp") == 0) {
            if (++i < argc) {
                zp_sp_explicit = true;
                zp_sp = (uint8_t)((argv[i][0] == '$') ? strtoul(argv[i] + 1, NULL, 16) : strtoul(argv[i], NULL, 0));
            }
        } else if (strcmp(argv[i], "--zp-himem") == 0) {
            if (++i < argc) {
                zp_himem_explicit = true;
                zp_himem = (uint8_t)((argv[i][0] == '$') ? strtoul(argv[i] + 1, NULL, 16) : strtoul(argv[i], NULL, 0));
            }
        } else if (strcmp(argv[i], "--himem") == 0) {
            if (++i < argc) {
                himem_explicit = true;
                default_himem = (uint16_t)((argv[i][0] == '$') ? strtoul(argv[i] + 1, NULL, 16) : strtoul(argv[i], NULL, 0));
            }
        } else if (strcmp(argv[i], "--name") == 0) {
            if (++i < argc) module_name = argv[i];
        } else if (strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "--verbose") == 0) {
            verbose = true;
        } else if (strcmp(argv[i], "-") == 0) {
            in_path = "-";
            if (in_count < 32) in_paths[in_count++] = "-";
        } else if (argv[i][0] != '-') {
            if (!in_path) in_path = argv[i];
            if (in_count < 32) in_paths[in_count++] = argv[i];
        }
    }

    if (!in_path) {
#ifdef _WIN32
        if (!_isatty(_fileno(stdin))) {
#else
        if (!isatty(fileno(stdin))) {
#endif
            in_path = "-";
        } else {
            fprintf(stderr, "[cxc-c error] No input C source file specified.\n");
            return 1;
        }
    }

    /* Auto-derive module name if not specified */
    char derived_name[64];
    if (!module_name) {
        if (strcmp(in_path, "-") == 0) {
            module_name = "stream";
        } else {
            const char *base = strrchr(in_path, '/');
            if (!base) base = strrchr(in_path, '\\');
            base = base ? base + 1 : in_path;
            strncpy(derived_name, base, sizeof(derived_name) - 1);
            derived_name[sizeof(derived_name) - 1] = '\0';
            char *dot = strrchr(derived_name, '.');
            if (dot) *dot = '\0';
            module_name = derived_name;
        }
    }

    if (!is_assemble && strcmp(in_path, "-") != 0) {
        const char *in_dot = strrchr(in_path, '.');
        if (in_dot && (strcasecmp(in_dot, ".s") == 0 || strcasecmp(in_dot, ".asm") == 0)) {
            is_assemble = true;
        }
    }

    /* Infer format from output filename if not explicitly provided */
    if (!format) {
        if (out_path && strcmp(out_path, "-") != 0) {
            const char *dot = strrchr(out_path, '.');
            if (dot) {
                if (strcasecmp(dot, ".s") == 0 || strcasecmp(dot, ".asm") == 0) format = "asm";
                else if (strcasecmp(dot, ".b") == 0) format = "dos33";
                else if (strcasecmp(dot, ".bin") == 0) format = "bin";
            }
        }
        if (!format) format = is_assemble ? "bin" : "asm"; /* Default to binary for .s/.asm, assembly for .c */
    }

    /* Validate Apple II DOS 3.3 Memory Limits (< $A000, HIMEM $9600) */

    /* Generate default output path if not specified */
    char default_out[256];
    if (!out_path) {
        if (strcmp(in_path, "-") == 0) {
            out_path = "-";
        } else {
            strncpy(default_out, in_path, sizeof(default_out) - 8);
            char *dot = strrchr(default_out, '.');
            if (dot) *dot = '\0';
            if (strcasecmp(format, "bin") == 0) strcat(default_out, ".bin");
            else if (strcasecmp(format, "dos33") == 0) strcat(default_out, ".b");
            else if (strcasecmp(format, "prodos") == 0) strcat(default_out, ".bin");
            else strcat(default_out, ".s");
            out_path = default_out;
        }
    }

    /* Read primary C source text */
    char *raw_source = (strcmp(in_path, "-") == 0) ? read_stream_text(stdin) : read_file_text(in_path);
    if (!raw_source) {
        fprintf(stderr, "[cxc-c error] Failed to read input source '%s'\n", in_path);
        return 1;
    }

    if (is_assemble) {
        /* CPU variant (cpus.tini): CLI --cpu <name> wins over the profile's
         * cpu=. An explicit --cpu locks the ISA so .setcpu in the source
         * cannot override it (profile cpu= is a default .setcpu may change). */
        {
            TiniDoc *cpus_doc = tini_doc_create();  /* kept alive: SA .setcpu re-applies from it */
            load_cpus_tini(include_paths, inc_count, cpus_doc);
            const char *want_cpu = cpu_name_override[0] ? cpu_name_override : NULL;
            char prof_cpu_buf[32] = "";
            if (!want_cpu && profile) {
                char pname[32];
                const char *slash = strchr(profile, '/');
                size_t pl = slash ? (size_t)(slash - profile) : strlen(profile);
                if (pl >= sizeof(pname)) pl = sizeof(pname) - 1;
                memcpy(pname, profile, pl);
                pname[pl] = '\0';
                TiniDoc *pd = tini_doc_create();
                if (pd && load_profile_tini(pname, include_paths, inc_count, pd)) {
                    const char *cs = tini_get_value(pd, "machine", "cpu");
                    if (cs) { strncpy(prof_cpu_buf, cs, sizeof(prof_cpu_buf) - 1); want_cpu = prof_cpu_buf; }
                }
                if (pd) tini_doc_free(pd);
            }
            if (want_cpu) {
                if (!cxc_cpu_apply(want_cpu, cpus_doc)) {
                    fprintf(stderr, "[cxc-c error] cannot apply cpu '%s'\n", want_cpu);
                    free(raw_source);
                    return 1;
                }
                int cm = cxc_cpu_model_of(want_cpu, cpus_doc);
                if (cm >= 0 && cpu_override < 0) cpu_override = cm;
            } else if (cpu_override >= 0) {
                (void)cxc_cpu_apply(cpu_override == 1 ? "6502" : "65c02", cpus_doc);
            }
        }
        uint8_t asm_cpu = (cpu_override >= 0) ? (uint8_t)cpu_override : 0;
        bool cpu_explicit = (cpu_name_override[0] != '\0');
        int ok = cxc_assemble_6502_source(raw_source, org, format, out_path, asm_cpu, cpu_explicit, string_hb, is_reloc);
        free(raw_source);
        if (!ok) {
            fprintf(stderr, "[cxc-c error] Failed to assemble '%s'\n", in_path);
            return 1;
        }
        if (!quiet) {
            printf("[cxc-c] Assembled %s -> %s (format: %s, org: $%04X)\n", in_path, out_path, format, org);
        }
        return 0;
    }

    /* Append additional .c translation units as #include directives */
    if (in_count > 1) {
        size_t extra_cap = 0;
        for (int k = 1; k < in_count; k++) extra_cap += strlen(in_paths[k]) + 20;
        size_t cur_len = strlen(raw_source);
        char *combined = (char *)realloc(raw_source, cur_len + extra_cap + 2);
        if (combined) {
            raw_source = combined;
            for (int k = 1; k < in_count; k++) {
                strcat(raw_source, "\n#include \"");
                strcat(raw_source, in_paths[k]);
                strcat(raw_source, "\"\n");
            }
        }
    }

    if (!profile) {
        if (strstr(raw_source, "machine/c64.h")) profile = "c64";
        else if (strstr(raw_source, "machine/bbc.h")) profile = "bbc";
        else if (strstr(raw_source, "machine/raw.h")) profile = "raw";
        else profile = "apple2";
    }

    /* Profile may carry an explicit format subsection: apple2/dos33 */
    char prof_name[32];
    char prof_sub_buf[32];
    const char *prof_name_p = profile;
    const char *prof_sub = NULL;
    {
        const char *slash = strchr(profile, '/');
        if (slash && slash != profile && (size_t)(slash - profile) < sizeof(prof_name)) {
            memcpy(prof_name, profile, (size_t)(slash - profile));
            prof_name[slash - profile] = '\0';
            strncpy(prof_sub_buf, slash + 1, sizeof(prof_sub_buf) - 1);
            prof_sub_buf[sizeof(prof_sub_buf) - 1] = '\0';
            prof_name_p = prof_name;
            prof_sub = prof_sub_buf;
        }
    }
    if (!prof_sub) {
        if (format && (strcasecmp(format, "dos33") == 0 || strcasecmp(format, "b") == 0 || strcasecmp(format, "apple2") == 0)) prof_sub = "dos33";
        else if (format && strcasecmp(format, "prodos") == 0) prof_sub = "prodos";
        else prof_sub = "raw";
    }

    /* tINI machine profile (inc_cxcc/profiles/<name>.tini), if present.
       CLI flags (org/zp/himem/cpu) always win over profile. */
    TiniDoc *prof_doc = tini_doc_create();
    bool prof_loaded = prof_doc && load_profile_tini(prof_name_p, include_paths, inc_count, prof_doc);
    char fmt_sec[64];
    snprintf(fmt_sec, sizeof(fmt_sec), "format/%s", prof_sub);
    int prof_highbit = -1, prof_newline = 13;
    const char *prof_cpu_s = NULL;
    if (prof_loaded) {
        prof_cpu_s = tini_get_value(prof_doc, "machine", "cpu");
        if (!prof_cpu_s) prof_cpu_s = tini_get_value(prof_doc, fmt_sec, "cpu");
        prof_highbit = tini_get_int(prof_doc, "machine", "highbit", -1);
        prof_newline = tini_get_int(prof_doc, "machine", "newline", 13);
        cout_addr = (uint16_t)tini_get_int(prof_doc, "io", "cout", cout_addr);
        if (!zp_sp_explicit) zp_sp = (uint8_t)tini_get_int(prof_doc, "zp", "sp", zp_sp);
        if (!zp_lomem_explicit) zp_lomem = (uint8_t)tini_get_int(prof_doc, "zp", "lomem", zp_lomem);
        if (!zp_himem_explicit) zp_himem = (uint8_t)tini_get_int(prof_doc, "zp", "himem_ptr", zp_himem);
        if (!org_explicit && !is_rom) org = (uint16_t)tini_get_int(prof_doc, fmt_sec, "org", org);
        if (!himem_explicit) {
            int hv = tini_get_int(prof_doc, fmt_sec, "himem_default", -1);
            if (hv < 0) hv = tini_get_int(prof_doc, fmt_sec, "default_himem", -1);
            if (hv >= 0) default_himem = (uint16_t)hv;
        }
        profile_ceiling = (uint16_t)tini_get_int(prof_doc, fmt_sec, "ceiling", 0);
        const char *exit_s = tini_get_value(prof_doc, fmt_sec, "exit_mode");
        if (exit_s && strcmp(exit_s, "zp_restore_rts") == 0) profile_exit_mode = 1;
        else if (exit_s && strcmp(exit_s, "quit_vector") == 0) profile_exit_mode = 2;
        else profile_exit_mode = 0;
        profile_quit_addr = (uint16_t)tini_get_int(prof_doc, fmt_sec, "quit_vector", 0xE000);
        if (strcasecmp(prof_name_p, "apple2") == 0 && profile_exit_mode != 0) is_apple2 = true;
    }

    /* CPU variant selection (cpus.tini): CLI --cpu <name> wins over the
     * profile's cpu=. Applies the disable= mnemonic mask and derives the
     * 6502/65C02 template family from the base= chain. */
    {
        TiniDoc *cpus_doc = tini_doc_create();  /* kept alive: inline #asm gating reuses it */
        load_cpus_tini(include_paths, inc_count, cpus_doc);
        const char *want_cpu = cpu_name_override[0] ? cpu_name_override : prof_cpu_s;
        if (want_cpu) {
            if (!cxc_cpu_apply(want_cpu, cpus_doc)) {
                fprintf(stderr, "[cxc-c error] cannot apply cpu '%s'\n", want_cpu);
                free(raw_source);
                return 1;
            }
            int cm = cxc_cpu_model_of(want_cpu, cpus_doc);
            if (cm >= 0 && cpu_override < 0) cpu_override = cm;
        } else if (cpu_override >= 0) {
            (void)cxc_cpu_apply(cpu_override == 1 ? "6502" : "65c02", cpus_doc);
        }

        /* Profile output header/footer blocks ([output/<fmt>/header|footer]
         * $text): emitted around the compiled code in --format asm output. */
        if (prof_loaded) {
            char osec[80];
            const char *fmtname = format ? format : "bin";
            const char *hb = NULL, *fb = NULL;
            snprintf(osec, sizeof(osec), "output/%s/header", fmtname);
            hb = tini_get_value(prof_doc, osec, "$text");
            snprintf(osec, sizeof(osec), "output/%s/footer", fmtname);
            fb = tini_get_value(prof_doc, osec, "$text");
            if (hb || fb) {
                cxc_set_asm_output_blocks(hb, fb);
                if (strcasecmp(fmtname, "asm") != 0)
                    fprintf(stderr, "[cxc-c warning] tINI output header/footer blocks are emitted for --format asm only (ignored for '%s')\n", fmtname);
            }
        }
    }
    if (format && (strcasecmp(format, "dos33") == 0 || strcasecmp(format, "b") == 0)) {
        is_apple2 = true;
        if (!prof_loaded && (org == 0x0800 || org == 0x0900)) org = 0x0A00;
        if (org >= 0x9600) {
            fprintf(stderr, "[cxc-c error] Load address 0x%04X is above Apple II DOS 3.3 HIMEM ($9600)!\n"
                            "               Code & buffers MUST reside below $A000 (standard: 0x0A00 or 0x2000).\n", org);
            free(raw_source);
            return 1;
        }
    }

    /* Inject machine profile if not already included: tINI profiles
       synthesize defines + asm equates; otherwise legacy header. */
    if (!strstr(raw_source, "<machine/") && !strstr(raw_source, "\"machine/")) {
        if (prof_loaded) {
            char hdr[256];
            int hb = prof_highbit >= 0 ? prof_highbit : ((strcasecmp(prof_name_p, "apple2") == 0) ? 1 : 0);
            uint16_t co = (uint16_t)tini_get_int(prof_doc, "io", "cout", cout_addr);
            uint16_t rk = (uint16_t)tini_get_int(prof_doc, "io", "rdkey", 0xFD0C);
            /* Equates only for keys the profile actually defines
               (raw has no [io]: legacy raw.h defined neither). */
            bool has_cout = tini_get_value(prof_doc, "io", "cout") != NULL;
            bool has_rdkey = tini_get_value(prof_doc, "io", "rdkey") != NULL;
            int off = snprintf(hdr, sizeof(hdr),
                               "#define MACHINE_HIGHBIT %d\n#define MACHINE_NEWLINE %d\n#asm\n",
                               hb, prof_newline);
            if (has_cout && off >= 0 && (size_t)off < sizeof(hdr))
                off += snprintf(hdr + off, sizeof(hdr) - (size_t)off, "COUT = $%04X\n", co);
            if (has_rdkey && off >= 0 && (size_t)off < sizeof(hdr))
                off += snprintf(hdr + off, sizeof(hdr) - (size_t)off, "RDKEY = $%04X\n", rk);
            if (off >= 0 && (size_t)off < sizeof(hdr))
                snprintf(hdr + off, sizeof(hdr) - (size_t)off, "#endasm\n");
            size_t hlen = strlen(hdr), slen = strlen(raw_source);
            char *with_prof = (char *)malloc(hlen + slen + 1);
            if (with_prof) {
                memcpy(with_prof, hdr, hlen);
                memcpy(with_prof + hlen, raw_source, slen + 1);
                free(raw_source);
                raw_source = with_prof;
            }
        } else {
            size_t plen = strlen(prof_name_p) + 32 + strlen(raw_source) + 1;
            char *with_prof = (char *)malloc(plen);
            if (with_prof) {
                snprintf(with_prof, plen, "#include <machine/%s.h>\n%s", prof_name_p, raw_source);
                free(raw_source);
                raw_source = with_prof;
            }
        }
    }
    if (prof_doc) tini_doc_free(prof_doc);

    /* Preprocess source (#include, #define, #if, #asm) */
    char prep_err[512] = {0};
    char *source = c_preprocess_source_ex(raw_source, in_path, include_paths, inc_count, lib_paths, lib_count, &string_hb, prep_err, sizeof(prep_err));
    free(raw_source);
    if (!source) {
        fprintf(stderr, "[cxc-c error] %s\n", prep_err[0] ? prep_err : "Preprocessing failed");
        return 1;
    }

    /* Register target extension for 6502 */
    /* Initialize CxC Program structure */
    static CxCProgram prog;
    cxc_program_init(&prog);
    prog.org = org;
    prog.data_mode = data_mode;
    prog.data_addr = data_addr;
    prog.is_rom = is_rom;
    prog.rom_size = rom_size;
    prog.is_routine = is_routine;
    prog.is_reloc = is_reloc;
    prog.zp_lomem = zp_lomem;
    prog.zp_sp = zp_sp;
    prog.zp_himem = zp_himem;
    prog.default_himem = default_himem;
    prog.cout_addr = cout_addr;
    prog.exit_mode = profile_exit_mode;
    prog.quit_addr = profile_quit_addr;
    prog.ceiling = profile_ceiling;
    prog.string_hb = string_hb;
    if (cpu_override >= 0) {
        prog.cpu_model = (uint8_t)cpu_override;
    } else if (profile && (strcasecmp(profile, "c64") == 0 || strcasecmp(profile, "bbc") == 0)) {
        prog.cpu_model = 1;
    } else {
        prog.cpu_model = 0;
    }
    strncpy(prog.source_path, in_path, sizeof(prog.source_path) - 1);

    if (module_name) {
        strncpy(prog.module_name, module_name, sizeof(prog.module_name) - 1);
    } else {
        /* Derive module name from input file basename */
        const char *base = strrchr(in_path, '/');
        if (!base) base = strrchr(in_path, '\\');
        base = base ? (base + 1) : in_path;
        strncpy(prog.module_name, base, sizeof(prog.module_name) - 1);
        char *dot = strrchr(prog.module_name, '.');
        if (dot) *dot = '\0';
    }

    /* Parse C source directly into CxC IR */
    static CParser parser;
    c_parser_init(&parser, source, &prog);
    bool ok = c_parse_all(&parser);
    free(source);

    if (!ok || parser.had_error) {
        fprintf(stderr, "[cxc-c] Compilation failed with errors.\n");
        return 1;
    }

    int raw_instr_count = prog.code_len;

    /* Multi-Pass Optimization Pipeline (DCE runs unconditionally even at -O0) */
    CxCOptimizerStats stats;
    memset(&stats, 0, sizeof(stats));
    cxc_optimize_program(&prog, opt_level, &stats);

    bool is_stdout = (strcmp(out_path, "-") == 0);

    /* Emit MOS 6502 / Apple II target output */
    int res = cxc_target_6502_emit(&prog, format, out_path, is_apple2);
    if (!res) {
        fprintf(stderr, "[cxc-c error] Failed to emit output file '%s' (format: %s)\n", out_path, format);
        return 1;
    }

    if (!is_stdout && !quiet) {
        printf("[cxc-c] Successfully compiled: %s -> %s (format: %s, org: 0x%04X, instructions: %d)\n",
               in_path, out_path, format, prog.org, prog.code_len);
        if (opt_level > 0) {
            printf("  [cxc-c Optimizer Report (-O%d)]\n", opt_level);
            printf("    * Original IR Instructions : %d\n", raw_instr_count);
            printf("    * Optimized IR Instructions: %d (reduction: -%d)\n",
                   prog.code_len, raw_instr_count - prog.code_len);
            printf("    * Constants Folded         : %d\n", stats.constants_folded);
            printf("    * Idioms Matched           : %d\n", stats.idioms_matched);
            printf("    * Flags/Bits Optimized     : %d (BBS/BBR: %d)\n", stats.flags_optimized, stats.bit_branches_matched);
            printf("    * Branches Collapsed       : %d\n", stats.branches_collapsed);
            printf("    * Estimated Footprint Saved: ~%d Bytes\n", stats.bytes_saved);
            printf("    * Estimated Execution Saved: ~%d CPU Cycles\n", stats.cycles_saved);
        }
    }

    return 0;
}
