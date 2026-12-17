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

/* The host, at a lobby hello for a place: whether the token it presents
 * replaces the place's (closing any reclaim window). Every hello sets it,
 * not only the first, so a new console at a stand-in address of a place
 * still in use never inherits the old occupant's; a repeat from the same
 * console presents the same token and changes nothing. */
static inline int gdl_resume_hello_replaces(const uint8_t stored[GDL_RESUME_BYTES],
                                            const uint8_t presented[GDL_RESUME_BYTES], int fresh)
{
    unsigned different = 0;
    for (unsigned i = 0; i < GDL_RESUME_BYTES; ++i)
        different |= stored[i] ^ presented[i];
    return fresh || different != 0;
}

/* The joiner, before a hello: whether to load its token for this room.
 * A token belongs to the room it was loaded for and never goes to another. */
static inline int gdl_resume_reload(uint64_t loaded_for, uint64_t room, const uint8_t local[GDL_RESUME_BYTES])
{
    return loaded_for != room || !gdl_resume_present(local);
}
#endif
