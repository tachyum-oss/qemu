#ifndef HW_TACHYUM_DEVUTILS_H
#define HW_TACHYUM_DEVUTILS_H

#include "qemu/atomic.h"

#define TACHYUM_UTILS_CELL_FNS(celltype, maptype, name)                                                   \
static inline uint64_t tachyum_##name##_to_cellid(uint64_t name##id)                                      \
{                                                                                                       \
    return name##id / (sizeof(celltype) * 8);                                                           \
}                                                                                                       \
static inline uint64_t tachyum_##name##_to_cellbit(uint64_t name##id)                                     \
{                                                                                                       \
    return name##id % (sizeof(celltype) * 8);                                                           \
}                                                                                                       \
static inline celltype tachyum_##name##_to_cellmask(uint64_t name##id)                                    \
{                                                                                                       \
    return (1UL << tachyum_##name##_to_cellbit(name##id));                                                \
}                                                                                                       \
static inline uint64_t tachyum_##name##_by_cellmask(celltype cell, uint32_t cell_id)                      \
{                                                                                                       \
    return ctzl(cell) + (sizeof(celltype) * 8 * cell_id);                                               \
}                                                                                                       \
static inline bool tachyum_##name##_is_cellbit_set(maptype *map, uint32_t cell_id, uint32_t cell_bit)     \
{                                                                                                       \
    return !!(map->cells[cell_id] & (1UL << cell_bit));                                                 \
}                                                                                                       \
static inline void tachyum_##name##_set_cellbit(maptype *map, uint32_t cell_id, uint32_t cell_bit)        \
{                                                                                                       \
    map->cells[cell_id] |= (1UL << cell_bit);                                                           \
}                                                                                                       \
static inline void tachyum_##name##_set_cellbit_atomic(maptype *map, uint32_t cell_id, uint32_t cell_bit) \
{                                                                                                       \
    qatomic_or(&map->cells[cell_id], (1UL << cell_bit));                                                \
}                                                                                                       \
static inline void tachyum_##name##_clr_cellbit(maptype *map, uint32_t cell_id, uint32_t cell_bit)        \
{                                                                                                       \
    map->cells[cell_id] &= ~(1UL << cell_bit);                                                          \
}                                                                                                       \
static inline void tachyum_##name##_clr_cellbit_atomic(maptype *map, uint32_t cell_id, uint32_t cell_bit) \
{                                                                                                       \
    qatomic_and(&map->cells[cell_id], ~(1UL << cell_bit));                                              \
}                                                                                                       \
static inline celltype tachyum_##name##_get_cell(maptype *map, uint32_t cell_id)                          \
{                                                                                                       \
    return map->cells[cell_id];                                                                         \
}                                                                                                       \
static inline bool tachyum_##name##_is_set(maptype *map, uint64_t name##id)                               \
{                                                                                                       \
    const uint32_t cell_id = tachyum_##name##_to_cellid(name##id);                                        \
    const uint32_t cell_bit = tachyum_##name##_to_cellbit(name##id);                                      \
    return tachyum_##name##_is_cellbit_set(map, cell_id, cell_bit);                                       \
}                                                                                                       \
static inline void tachyum_##name##_set(maptype *map, uint64_t name##id)                                  \
{                                                                                                       \
    const uint32_t cell_id = tachyum_##name##_to_cellid(name##id);                                        \
    const uint32_t cell_bit = tachyum_##name##_to_cellbit(name##id);                                      \
    tachyum_##name##_set_cellbit(map, cell_id, cell_bit);                                                 \
}                                                                                                       \
static inline void tachyum_##name##_set_atomic(maptype *map, uint64_t name##id)                           \
{                                                                                                       \
    const uint32_t cell_id = tachyum_##name##_to_cellid(name##id);                                        \
    const uint32_t cell_bit = tachyum_##name##_to_cellbit(name##id);                                      \
    tachyum_##name##_set_cellbit_atomic(map, cell_id, cell_bit);                                          \
}                                                                                                       \
static inline void tachyum_##name##_clr(maptype *map, uint64_t name##id)                                  \
{                                                                                                       \
    const uint32_t cell_id = tachyum_##name##_to_cellid(name##id);                                        \
    const uint32_t cell_bit = tachyum_##name##_to_cellbit(name##id);                                      \
    tachyum_##name##_clr_cellbit(map, cell_id, cell_bit);                                                 \
}                                                                                                       \
static inline void tachyum_##name##_clr_atomic(maptype *map, uint64_t name##id)                           \
{                                                                                                       \
    const uint32_t cell_id = tachyum_##name##_to_cellid(name##id);                                        \
    const uint32_t cell_bit = tachyum_##name##_to_cellbit(name##id);                                      \
    tachyum_##name##_clr_cellbit_atomic(map, cell_id, cell_bit);                                          \
}                                                                                                       \

#endif
