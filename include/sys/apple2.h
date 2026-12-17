/* =============================================================================
 * sys/apple2.h -- Apple II Hardware & ROM Monitor Definitions
 * ============================================================================= */
#ifndef CXC_SYS_APPLE2_H
#define CXC_SYS_APPLE2_H

#include <stdint.h>
#include "dos33.h"

/* ROM Monitor Routines */
#define APPLE2_ROM_HOME    0xFC58u  /* Clear text screen and home cursor */
#define APPLE2_ROM_VTAB    0xFB5Bu  /* Set vertical line position */
#define APPLE2_ROM_COUT    0xFDEDu  /* Output character in A register */
#define APPLE2_ROM_RDKEY   0xFD0Cu  /* Read keyboard character into A */
#define APPLE2_ROM_CROUT   0xFD8Eu  /* Output carriage return / newline */
#define APPLE2_ROM_PRBYTE  0xFDDAu  /* Print byte in A as 2 hex digits */
#define APPLE2_ROM_BELL    0xFF3Au  /* Play standard Apple II bell tone */

/* Soft Switches & Hardware Registers */
#define APPLE2_KBD         0xC000u  /* Keyboard data / strobe */
#define APPLE2_KBDSTRB     0xC010u  /* Keyboard strobe clear */
#define APPLE2_SPEAKER     0xC030u  /* Toggle speaker */
#define APPLE2_TEXT        0xC051u  /* Select text mode */
#define APPLE2_GRAPHICS    0xC050u  /* Select graphics mode */

#endif /* CXC_SYS_APPLE2_H */
