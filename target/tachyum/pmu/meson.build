# The PMU emulator is only reachable from system-mode code (hw/tachyum/pmu.c
# and the !CONFIG_USER_ONLY halves of op_helper.c / cpu_helper.c).
tachyum_softmmu_ss.add(files(
  'pmu.c',
  'counter.c',
  'generator.c',
  'pmu_emulator.c'
))
