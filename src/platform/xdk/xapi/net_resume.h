/* Private prototype: only a dropped member with its own credential can
 * reclaim a played seat. The lobby's shared room key is not a credential. */
#ifndef GDL_NET_RESUME_H
#define GDL_NET_RESUME_H
#include <stdint.h>
#define GDL_RESUME_BYTES 16

static inline int gdl_resume_present(const uint8_t value[GDL_RESUME_BYTES])
{
    unsigned bits = 0;
    for (unsigned i = 0; i < GDL_RESUME_BYTES; ++i)
        bits |= value[i];
    return bits != 0;
}

static inline int gdl_resume_permits(const uint8_t saved[GDL_RESUME_BYTES],
                                     const uint8_t presented[GDL_RESUME_BYTES],
                                     uint64_t now, uint64_t expires,
                                     int dropped, int removed)
{
    unsigned different = 0;
    if (!dropped || removed || !expires || now >= expires || !gdl_resume_present(saved))
        return 0;
    for (unsigned i = 0; i < GDL_RESUME_BYTES; ++i)
        different |= saved[i] ^ presented[i];
    return different == 0;
}
#endif
