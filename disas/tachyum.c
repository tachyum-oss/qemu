/* Disassembler for TACHYUM processor */

#include "qemu/osdep.h"
#include "disas/dis-asm.h"

// From binutils/bfd/libbfd.c
//
static
/*bfd_*/uint64_t
bfd_get_bits (const void *p, int bits, bfd_boolean big_p)
{
  const bfd_byte *addr = (const bfd_byte *) p;
  /*bfd_*/uint64_t data;
  int i;
  int bytes;

  if (bits % 8 != 0)
    abort ();

  data = 0;
  bytes = bits / 8;
  for (i = 0; i < bytes; i++)
    {
      int addr_index = big_p ? i : bytes - i - 1;

      data = (data << 8) | addr[addr_index];
    }

  return data;
}

#define fprintf_ftype fprintf_function

#define DEFINE_SPR_TAB
#define DEFINE_SPR_NAMES
#include "target/tachyum/tachyum-opc.h"
#include "disas/tachyum.h"

static inline int
get_opcode(bfd_vma pc, disassemble_info *info, TACHYUM_OPC *opc)
{
    TACHYUM_OPC ibytes;
    unsigned status = info->read_memory_func(pc, (bfd_byte *)&ibytes, sizeof(TACHYUM_OPC), info);

    if (status)
        return status;
	
    *opc = bfd_get_bits(&ibytes, sizeof(TACHYUM_OPC)*8, info->endian == BFD_ENDIAN_BIG);
    return 0;
}

/*-------------------------------------------------
* Main entry point.
*  Prints one instruction addressed by PC into info->stream.
*  Returns the size of the instruction (in bytes).
*-------------------------------------------------*/
int
print_insn_tachyum(bfd_vma pc, disassemble_info *info)
{
    OPC_64_t xopc;

    void *stream = info->stream;
    fprintf_ftype print = info->fprintf_func;
    char insn_buf[256];
    bfd_vma vma = -1;
    int status;

    if ((status = get_opcode(pc, info, &xopc.word)) != 0) {
        info->memory_error_func(status, pc, info);
        return -1;
    }

    bool ximm_pref = is_XIMM(xopc.opc);
    if (!ximm_pref) {
        vma = disas_insn(pc, xopc, insn_buf);
    } else {
        xopc.ximm_word = xopc.word;
        if (get_opcode(pc+4, info, &xopc.word) == 0) {
            vma = disas_insn(pc+4, xopc, insn_buf);
        } else {
            sprintf(insn_buf, ".long\t0x%.8x", xopc.ximm_word);
            ximm_pref = false;
        }
    }
    print(stream, "%s", insn_buf);
    if (vma != (bfd_vma)-1) {
        if (info->print_address_func) {
            print(stream, " # ");
            info->print_address_func(vma, info);
        } else {
            print(stream, "0x%lx", vma);
        }
    }

    info->bytes_per_chunk = sizeof(TACHYUM_OPC);
    // Maximum case is 2 chunks, affects disassembly alignment
    info->bytes_per_line = 2 * info->bytes_per_chunk;

    // Return actual number of bytes processed
    return info->bytes_per_chunk * (ximm_pref ? 2 : 1);
}
