/* This file defines the interface between the TACHYUM simulator and gdb.  */

#if !defined (SIM_TACHYUM_H)
#define SIM_TACHYUM_H

#include "tachyum-opc.h"

#ifdef __cplusplus
extern "C" { // }
#endif

/* The simulator makes use of the following register information. */

enum
{
  SIM_TACHYUM_R0_REGNUM = 0,
  SIM_TACHYUM_V0_REGNUM = SIM_TACHYUM_R0_REGNUM + TACHYUM_NUM_REGISTERS,
  SIM_TACHYUM_P0_REGNUM = SIM_TACHYUM_V0_REGNUM + TACHYUM_NUM_REGISTERS,
  SIM_TACHYUM_PC_REGNUM = SIM_TACHYUM_P0_REGNUM + PREG_SZ,
  SIM_TACHYUM_SPR0_REGNUM = SIM_TACHYUM_PC_REGNUM + 1,
  SIM_TACHYUM_NUM_REGS = SIM_TACHYUM_SPR0_REGNUM + TACHYUM_NUM_SREGS,
  SIM_TACHYUM_NR_R_REGS = TACHYUM_NUM_REGISTERS /* number of general registers */
};

#ifdef __cplusplus
}
#endif

#endif
