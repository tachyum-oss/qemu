tachyum_ss = ss.source_set()
tachyum_ss.add(files(
  'atomic_helper.c',
  'bit_helper.c',
  'cpu.c',
  'cpu_helper.c',
  'fpu_helper.c',
  'crypto_helper.c',
  'gdbstub.c',
  'matrix_helper.c',
  'op_helper.c',
  'tachyum-time.c',
  'translate.c',
  'vrf_cmp_fp_helper.c',
  'vrf_cmp_int_helper.c',
  'vrf_fp_helper.c',
  'vrf_horiz_helper.c',
  'vrf_int_helper.c',
  'vrf_memops_helper.c',
  'vrf_pred_helper.c',
))

tachyum_ss.add(zlib)

tachyum_softmmu_ss = ss.source_set()
tachyum_softmmu_ss.add(files(
  'arch_dump.c',
  'machine.c'
))

tachyum_softmmu_ss.add(when: 'CONFIG_KVM', if_true: files('kvm.c'))

subdir('pmu')

# Completeness check for translate.c's hand-typed INSN() registration table:
# every opcode in the binutils-generated INSN_* enum must either get a
# translator or be listed in insn-untranslated.txt.  This is the mirror of the
# guard mk_qemu applies to tcg/tachyum/tcg-target.c.inc, which fails the build
# on a reference to an INSN_* the opcode table does not define.
if 'tachyum-softmmu' in target_dirs or 'tachyum-linux-user' in target_dirs
  tachyum_insn_untranslated = files('insn-untranslated.txt')
  custom_target('tachyum-insn-table-check',
    output: 'tachyum-insn-table.stamp',
    input: files('translate.c', 'tachyum-opc-generated.h'),
    depend_files: tachyum_insn_untranslated,
    # The table is expanded rather than grepped, so wrapper macros such as
    # INSN_AF_ALL() are seen; the check needs a working preprocessor.
    env: {'CPP': ' '.join(cc.cmd_array()) + ' -E'},
    command: [sh, files('check-translate-table.sh'),
              '@INPUT0@', '@INPUT1@', tachyum_insn_untranslated, '@OUTPUT@'],
    build_by_default: true)
endif

target_arch += {'tachyum': tachyum_ss}
target_system_arch += {'tachyum': tachyum_softmmu_ss}
