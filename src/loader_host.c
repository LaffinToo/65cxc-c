/* =============================================================================
 * loader_host.c -- Host CLI Companion for Apple // & cx65 $0300 Loader
 * =============================================================================
 * Author: Luis Espinoza (Laffin) <laffintoo@gmail.com>
 *
 * Emulates the Page 3 ($0300, CALL 768) interactive loader experience on
 * host PC/Windows/Linux environments. Interactively asks for:
 *   - Source file name
 *   - Load source address (default: $4000)
 *   - Compile target origin (default: $0800)
 * Then invokes cxc-c to compile, wraps the binary with the authentic Apple II
 * DOS 3.3 4-byte header [load_addr (word), len (word)], and displays the exact
 * BSAVE and RUN instructions.
 * ============================================================================= */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#ifdef _WIN32
#include <windows.h>
#endif

static void print_banner(void) {
    printf("=================================================================\n");
    printf("     CxC-C INTERACTIVE COMPILER & WORKBENCH (ORIGIN: $0300)      \n");
    printf("=================================================================\n");
    printf("Memory Architecture:\n");
    printf("  * Page 3 Loader Entry Point : $0300 (CALL 768)\n");
    printf("  * Source Buffer Default     : $4000 (16384)\n");
    printf("  * Target Code Origin Default: $0A00 (2560 / CALL 2560)\n");
    printf("  * Apple DOS 3.3 Ceiling     : $9600 (HIMEM Resident Protected)\n");
    printf("=================================================================\n\n");
}

static void trim_newline(char *str) {
    size_t len = strlen(str);
    while (len > 0 && (str[len - 1] == '\r' || str[len - 1] == '\n')) {
        str[--len] = '\0';
    }
}

static const char *compiler_exe_name(void) {
#ifdef _WIN32
    return "cxc-c.exe";
#else
    return "cxc-c";
#endif
}

int main(int argc, char **argv) {
    char filename[256] = "tests/test_basic.c";
    char compiler[512] = "";
    const char *compiler_env = getenv("CXC_C");
    if (compiler_env && compiler_env[0]) {
        snprintf(compiler, sizeof(compiler), "%s", compiler_env);
    }
    char input_buf[256];
    uint16_t src_addr = 0x4000;
    uint16_t tgt_addr = 0x0A00;
    int non_interactive = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--batch") == 0 || strcmp(argv[i], "-b") == 0) {
            non_interactive = 1;
        } else if (strcmp(argv[i], "--compiler") == 0 && i + 1 < argc) {
            snprintf(compiler, sizeof(compiler), "%s", argv[++i]);
        } else if (strncmp(argv[i], "--compiler=", 11) == 0) {
            snprintf(compiler, sizeof(compiler), "%s", argv[i] + 11);
        } else if (argv[i][0] != '-') {
            snprintf(filename, sizeof(filename), "%s", argv[i]);
            non_interactive = 1;
        }
    }

    /* Resolve compiler invocation: --compiler / $CXC_C above, else the
     * sibling of this loader executable (argv[0] dir), else PATH name. */
    if (!compiler[0] && argv[0] && argv[0][0]) {
        const char *slash0 = strrchr(argv[0], '/');
        const char *bslash0 = strrchr(argv[0], '\\');
        if (bslash0 && (!slash0 || bslash0 > slash0)) slash0 = bslash0;
        if (slash0 && slash0 != argv[0]) {
            snprintf(compiler, sizeof(compiler), "%.*s/%s",
                     (int)(slash0 - argv[0]), argv[0], compiler_exe_name());
        }
    }
    if (!compiler[0]) {
        snprintf(compiler, sizeof(compiler), "%s", compiler_exe_name());
    }

    print_banner();

    if (!non_interactive) {
        printf("1. Source File Name? [tests/test_basic.c] > ");
        if (fgets(input_buf, sizeof(input_buf), stdin)) {
            trim_newline(input_buf);
            if (strlen(input_buf) > 0) {
                snprintf(filename, sizeof(filename), "%s", input_buf);
            }
        }

        printf("2. Load Source at? (HEX) [4000] > ");
        if (fgets(input_buf, sizeof(input_buf), stdin)) {
            trim_newline(input_buf);
            if (strlen(input_buf) > 0) {
                src_addr = (uint16_t)strtoul(input_buf, NULL, 16);
            }
        }

        printf("3. Compile Target at? (HEX) [0A00] > ");
        if (fgets(input_buf, sizeof(input_buf), stdin)) {
            trim_newline(input_buf);
            if (strlen(input_buf) > 0) {
                tgt_addr = (uint16_t)strtoul(input_buf, NULL, 16);
            }
        }
    } else {
        printf("[*] Running in batch configuration mode:\n");
        printf("    Source File   : %s\n", filename);
        printf("    Source Address: $%04X\n", src_addr);
        printf("    Target Address: $%04X\n", tgt_addr);
    }

    printf("\n[*] Preparing Apple // DOS 3.3 command sequence:\n");
    printf("    ]BLOAD %s,A$%04X\n", filename, src_addr);

    /* Construct compiler invocation */
    char bin_out[256];
    char asm_out[256];
    char dos_b_out[256];

    /* Derive base name */
    char basename[128];
    const char *dot = strrchr(filename, '.');
    const char *slash = strrchr(filename, '/');
    if (!slash) slash = strrchr(filename, '\\');
    const char *start = slash ? slash + 1 : filename;
    size_t base_len = dot && dot > start ? (size_t)(dot - start) : strlen(start);
    if (base_len >= sizeof(basename)) base_len = sizeof(basename) - 1;
    strncpy(basename, start, base_len);
    basename[base_len] = '\0';

    snprintf(bin_out, sizeof(bin_out), "%s.bin", basename);
    snprintf(asm_out, sizeof(asm_out), "%s.s", basename);
    snprintf(dos_b_out, sizeof(dos_b_out), "%s.b", basename);

    char cmd[1024];
    snprintf(cmd, sizeof(cmd), "\"%s\" %s --format bin -o %s", compiler, filename, bin_out);

    printf("[*] Invoking CxC-C Compiler: %s\n", cmd);
    int ret = system(cmd);
    if (ret != 0) {
        fprintf(stderr, "[ERROR] Compiler failed with exit code %d\n", ret);
        return 1;
    }

    /* Read the raw binary to measure length and write authentic DOS 3.3 header */
    FILE *f_in = fopen(bin_out, "rb");
    if (!f_in) {
        fprintf(stderr, "[ERROR] Unable to open compiled output: %s\n", bin_out);
        return 1;
    }
    fseek(f_in, 0, SEEK_END);
    long fsize = ftell(f_in);
    fseek(f_in, 0, SEEK_SET);

    uint8_t *code_buf = (uint8_t *)malloc(fsize);
    if (!code_buf) {
        fclose(f_in);
        return 1;
    }
    fread(code_buf, 1, fsize, f_in);
    fclose(f_in);

    /* Write Apple II DOS 3.3 binary file (.b) with 4-byte header */
    FILE *f_b = fopen(dos_b_out, "wb");
    if (f_b) {
        uint8_t dos_header[4];
        dos_header[0] = (uint8_t)(tgt_addr & 0xFF);
        dos_header[1] = (uint8_t)((tgt_addr >> 8) & 0xFF);
        dos_header[2] = (uint8_t)(fsize & 0xFF);
        dos_header[3] = (uint8_t)((fsize >> 8) & 0xFF);
        fwrite(dos_header, 1, 4, f_b);
        fwrite(code_buf, 1, fsize, f_b);
        fclose(f_b);
    }
    free(code_buf);

    printf("\n=================================================================\n");
    printf("                 COMPILATION SUMMARY & GUIDE                     \n");
    printf("=================================================================\n");
    printf("Compiled Output Binary : %s\n", dos_b_out);
    printf("Payload Size           : %ld bytes ($%04X)\n", fsize, (unsigned int)fsize);
    printf("Target Memory Origin   : $%04X (%u)\n", tgt_addr, tgt_addr);
    printf("Memory Range Occupied  : $%04X - $%04X\n", tgt_addr, (unsigned int)(tgt_addr + fsize - 1));

    if ((tgt_addr + fsize) >= 0x9600) {
        printf("[WARNING] Code extends near or past Apple II DOS HIMEM ($9600)!\n");
    }

    printf("-----------------------------------------------------------------\n");
    printf("TO SAVE YOUR COMPILED PROGRAM IN APPLE // DOS 3.3:\n");
    printf("  ]BSAVE %s,A$%04X,L$%04X\n\n", dos_b_out, tgt_addr, (unsigned int)fsize);
    printf("TO EXECUTE YOUR PROGRAM ON HARDWARE OR cx65:\n");
    printf("  ]BRUN %s\n", dos_b_out);
    printf("  - OR -\n");
    printf("  ]CALL %u\n", tgt_addr);
    printf("=================================================================\n");

    return 0;
}
