/* =============================================================================
 * sys_dos33.h -- Apple // DOS 3.3 Architecture Definitions & System Vectors
 * =============================================================================
 * Defines the memory constraints, entry points, and binary file format for
 * MOS 6502 code executing under Apple II DOS 3.3.
 *
 * CRITICAL MEMORY CONSTRAINT:
 * Under Apple II DOS 3.3, the DOS operating system, RWTS (Read/Write Track/Sector),
 * File Manager, and disk file buffers reside in high RAM from $9600 to $BFFF.
 * Specifically:
 *   - $9600..$9CFF: DOS 3.3 file buffers (3 x 592 bytes default; HIMEM = $9600)
 *   - $9D00..$BFFF: DOS 3.3 Resident System Code, RWTS, & Vector Tables
 *   - $A000       : Internal File Manager Work Area
 *
 * ALL USER PROGRAMS, COMPILERS, AND DATA BUFFERS MUST RESIDE STRICTLY BELOW $A000
 * (TYPICALLY BELOW HIMEM AT $9600, WITH STANDARD LOAD ADDRESS AT $0800 OR $2000).
 * ============================================================================= */

#ifndef CXC_SYS_DOS33_H
#define CXC_SYS_DOS33_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* -----------------------------------------------------------------------------
 * Apple II DOS 3.3 Memory Limits
 * ----------------------------------------------------------------------------- */
#define APPLE2_DOS33_LOAD_ADDR      0x0A00u  /* Standard User Program Load Address ($0A00 preserves $0800 BASIC & $0900 ZP buffer) */
#define APPLE2_DOS33_HIMEM_DEFAULT  0x9600u  /* Default HIMEM with 3 buffers allocated */
#define APPLE2_DOS33_HIMEM_MAX      0x9CF0u  /* Maximum HIMEM with 1 buffer allocated */
#define APPLE2_DOS33_LIMIT_ADDR     0xA000u  /* Absolute upper ceiling: DOS 3.3 Code begins */

/* -----------------------------------------------------------------------------
 * Apple II DOS 3.3 System Vectors & Entry Points
 * ----------------------------------------------------------------------------- */
#define APPLE2_DOS_WARM_START       0x03D0u  /* DOS 3.3 Warm Start vector (JMP $9DBF) */
#define APPLE2_DOS_COLD_START       0x03D3u  /* DOS 3.3 Cold Start vector */
#define APPLE2_DOS_FILE_MGR         0x03D6u  /* DOS 3.3 File Manager entry vector */
#define APPLE2_DOS_RWTS             0x03E3u  /* DOS 3.3 RWTS entry vector */

/* DOS 3.3 Command Stream Interception:
 * Writing Ctrl-D (0x04) to standard character output begins a DOS command stream.
 */
#define APPLE2_DOS_CTRL_D           0x04u    /* Ctrl-D command prefix */

/* -----------------------------------------------------------------------------
 * Apple II Standard Monitor ROM Entry Points
 * ----------------------------------------------------------------------------- */
#define APPLE2_ROM_HOME             0xFC58u  /* Clear screen & home text cursor */
#define APPLE2_ROM_VTAB             0xFB5Bu  /* Tab cursor vertically to line in BASL */
#define APPLE2_ROM_COUT             0xFDEDu  /* Output character in register A */
#define APPLE2_ROM_RDKEY            0xFD0Cu  /* Read keyboard key into register A */
#define APPLE2_ROM_CROUT            0xFD8Eu  /* Output carriage return / newline */
#define APPLE2_ROM_PRBYTE           0xFDDAu  /* Print byte in register A as 2 hex digits */
#define APPLE2_ROM_BELL             0xFF3Au  /* Play system bell tone */

/* -----------------------------------------------------------------------------
 * Apple II DOS 3.3 Binary File Header ("B" File)
 * -----------------------------------------------------------------------------
 * When saved to a DOS 3.3 floppy disk, binary executable files have a 4-byte
 * header indicating load origin and binary payload byte length.
 * ----------------------------------------------------------------------------- */
#pragma pack(push, 1)
typedef struct {
    uint16_t load_addr;  /* Target RAM origin (e.g. $0800, $2000) */
    uint16_t length;     /* Payload size in bytes */
} Apple2_DOS33_BinaryHeader;

/* -----------------------------------------------------------------------------
 * Direct Hardware Register & Zero-Page Binding Specifications
 * -----------------------------------------------------------------------------
 * Allows staging arguments and capturing return flags across ROM/BIOS vectors
 * without inline assembly or compiler clobber tracking.
 * ----------------------------------------------------------------------------- */
#define FLAG_CARRY      0x01
#define FLAG_ZERO       0x02
#define FLAG_IRQ_DIS    0x04
#define FLAG_DECIMAL    0x08
#define FLAG_BREAK      0x10
#define FLAG_UNUSED     0x20
#define FLAG_OVERFLOW   0x40
#define FLAG_NEGATIVE   0x80

typedef struct {
    uint8_t  a;         /* Accumulator (CPU Register A) */
    uint8_t  x;         /* Index Register X */
    uint8_t  y;         /* Index Register Y */
    uint8_t  flags;     /* Processor Status Register P (N, V, Z, C) */
    uint16_t pc;        /* Program Counter (Return / Call Vector) */
    uint8_t  sp;        /* Stack Pointer (Hardware Stack Page 1) */
} SystemCpuRegs;

typedef struct {
    uint16_t ptr0;      /* $00..$01: Primary pointer scratchpad */
    uint16_t ptr1;      /* $02..$03: Secondary pointer / relocator scratch */
    uint16_t r0;        /* $20..$21: Primary VM register / return word */
    uint16_t r1;        /* $22..$23: Secondary VM register */
    uint16_t r2;        /* $24..$25: Parameter / local scratch */
    uint16_t r3;        /* $26..$27: Parameter / local scratch */
    SystemCpuRegs cpu;  /* Direct hardware register shadow */
} SystemInternals;

/* Inline Expansion Policy Flags for TargetConfig */
#define INLINE_POLICY_AUTO       0   /* Auto: Cost-benefit size model (inline if delta <= 0, N=1, or micro-func) */
#define INLINE_POLICY_ALWAYS     1   /* Always: Force inline all inline-marked functions (speed priority) */
#define INLINE_POLICY_FUNCTIONS  2   /* Functions: Force out-of-line subroutines (JSR/RTS) to strictly minimize size */

typedef struct {
    uint16_t target_org;    /* Execution base (e.g. $0800) */
    uint16_t himem_limit;   /* Maximum upper memory boundary (e.g. $9600) */
    uint16_t screen_base;   /* Primary text page base ($0400) */
    uint16_t io_base;       /* Memory-mapped I/O base ($C000) */
    uint8_t  inline_policy; /* Inline expansion policy: 0=Auto, 1=Always, 2=Functions */
} TargetConfig;

#pragma pack(pop)

#ifdef __cplusplus
}
#endif

#endif /* CXC_SYS_DOS33_H */
