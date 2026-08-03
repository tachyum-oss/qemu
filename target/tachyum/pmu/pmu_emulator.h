struct tachyum_pmu_emulator_t {
    void (*init)(int cpu_nr);
    void (*deinit)(void);

    bool (*active)(int cpu);
    void (*update)(int cpu);
    bool (*int_request)(int cpu);
    void (*csr_write)(int cpu, target_ulong reg, target_ulong value);
    target_ulong (*csr_read)(int cpu, target_ulong reg);
};

extern struct tachyum_pmu_emulator_t tachyum_pmu_emulator;
