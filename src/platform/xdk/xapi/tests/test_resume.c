#include "../net_resume.h"
#include <stdio.h>

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "failed: %s\n", #expr); return 1; } } while (0)

int main(void)
{
    const uint8_t owner[GDL_RESUME_BYTES] = {0x4d, 0x8b, 0x2e, 0x2f};
    const uint8_t other[GDL_RESUME_BYTES] = {0x4d, 0x8b, 0x2e, 0x3f};
    const uint8_t none[GDL_RESUME_BYTES] = {0};

    CHECK(gdl_resume_permits(owner, owner, 10, 20, 1, 0));
    CHECK(!gdl_resume_permits(owner, other, 10, 20, 1, 0));
    CHECK(!gdl_resume_permits(owner, none, 10, 20, 1, 0));
    CHECK(!gdl_resume_permits(none, none, 10, 20, 1, 0));
    CHECK(!gdl_resume_permits(owner, owner, 20, 20, 1, 0));
    CHECK(!gdl_resume_permits(owner, owner, 10, 0, 1, 0));
    CHECK(!gdl_resume_permits(owner, owner, 10, 20, 0, 0));
    CHECK(!gdl_resume_permits(owner, owner, 10, 20, 1, 1));
    /* A lobby hello's token: a new console at a place still in use (a
     * stand-in address online) replaces the old occupant's, none included;
     * the same console's repeat keeps it. */
    CHECK(gdl_resume_hello_replaces(none, owner, 1));
    CHECK(gdl_resume_hello_replaces(owner, owner, 1));
    CHECK(gdl_resume_hello_replaces(owner, other, 0));
    CHECK(gdl_resume_hello_replaces(owner, none, 0));
    CHECK(!gdl_resume_hello_replaces(owner, owner, 0));
    CHECK(!gdl_resume_hello_replaces(none, none, 0));
    /* The joiner's token is for one room: another room loads its own. */
    CHECK(gdl_resume_reload(0x1111, 0x2222, owner));
    CHECK(gdl_resume_reload(0x1111, 0x1111, none));
    CHECK(!gdl_resume_reload(0x1111, 0x1111, owner));
    puts("PASS: eight original-seat admission cases, six hello and three room cases");
    return 0;
}
