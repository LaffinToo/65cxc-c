#ifndef CODEX_CXC_H
#define CODEX_CXC_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>


#define CXC_VERSION "2.11.9"
#define CXC_MAX_PACKET_FIELDS 256
#define CXC_MAX_SYMBOLS       1024
#define CXC_MAX_CODE_SIZE     16384
#define CXC_MAX_MODULE_NAME   64
#define CXC_TBL_FUNC_TAG      0x40000000u
#define CXC_TBL_STR_TAG       0x20000000u


typedef enum {
    CXC_DATA_FRONT  = 0, /* JMP over data at start (default) */
    CXC_DATA_END    = 1, /* Code first, data packed at end */
    CXC_DATA_EXT    = 2, /* External data section / BSS (no binary payload) */
    CXC_DATA_LEGACY = 3  /* 1KB Aligned static gap ($0804..$0BFF) */
} CxCDataMode;

typedef enum {
    CXC_MODE_RUN,        /* Execute directly in Codex VM (default) */
    CXC_MODE_TARGET,     /* Delegate compilation/output to target extension */
    CXC_MODE_MODULE,     /* Compile to Codex native C module (mod_<name>.c / .h) */
    CXC_MODE_6502_PKG,   /* Compatibility alias: Compile to 65C02 package */
    CXC_MODE_6502_ASM,   /* Compatibility alias: Compile to 6502 assembly */
    CXC_MODE_DISASM,     /* Disassemble & display IR */
    CXC_MODE_SYMBOLS     /* Display symbol & packet table */
} CxCMode;

typedef struct {
    CxCMode     mode;
    const char *target_name;
    const char *format;
    const char *input_path;
    const char *output_c_path;
    const char *output_h_path;
    const char *module_name;
    uint16_t    module_id;
        uint16_t    base_coord;
    uint16_t    org;          /* Code origin (default: 0x0800) */
    CxCDataMode data_mode;    /* Data placement policy */
    uint16_t    data_addr;    /* External data address for CXC_DATA_EXT */
    bool        verbose;
} CxCOptions;

/* High-level execution & compilation API */
int  cxc_compile_and_run_file(const char *filepath, bool verbose);
int  cxc_compile_and_run_string(const char *source, bool verbose);
int  cxc_compile_to_module_file(const char *filepath, const char *out_c, const char *out_h, const char *mod_name, uint16_t mod_id, uint16_t base_coord);

int  cxc_compile_target_file(const char *input_path, const char *target_name, const char *format, const char *output_path);

#endif /* CODEX_CXC_H */