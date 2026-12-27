#ifndef TWK_FALLEN_TREE_H
#define TWK_FALLEN_TREE_H

/* D50850 loads ChunksBreak.Brands as a vector of MSVC strings. Match the
 * single exact brand, never a mass range, a name fragment or a cached body. */
static inline int fallen_tree_brand(uintptr_t desc)
{
    static const struct {
        const char *name;
        size_t len;
    } brands[] = {
#define TREE_BRAND(s) { s, sizeof(s) - 1 }
        TREE_BRAND("burnt_pine_lying_4_chunk_us_09"),
        TREE_BRAND("burnt_pine_lying_5_chunk_us_09"),
        TREE_BRAND("burnt_spruce_lying_chunks_us_09"),
        TREE_BRAND("pine_lying_a_chunks"),
        TREE_BRAND("pine_lying_b_chunks"),
        TREE_BRAND("saman_middle_01_lying_dry_us18_chunks"),
        TREE_BRAND("spruce_lying_02_chunks"),
        TREE_BRAND("spruce_lying_02_broken_chunks"),
        TREE_BRAND("us_tsuga_lying_01_chunks"),
#undef TREE_BRAND
    };
    if (!ptr_ok(desc) || sr_rd_f32(desc, 112) != 300.0f || !sr_rd_u8(desc, 64) || !sr_rd_u8(desc, 70) ||
        !sr_rd_u8(desc, 72) || !sr_rd_u8(desc, 73))
        return 0;
    uintptr_t str = sr_rd_ptr(desc, 152);
    if (!ptr_ok(str) || sr_rd_ptr(desc, 160) != str + 32) return 0;
    size_t len = sr_rd_ptr(str, 16), cap = sr_rd_ptr(str, 24);
    /* All allowed names exceed the inline string capacity. */
    if (len < 16 || len > cap || cap > 4096) return 0;
    uintptr_t name = sr_rd_ptr(str, 0);
    if (!ptr_ok(name)) return 0;
    for (size_t i = 0; i < sizeof(brands) / sizeof(brands[0]); ++i)
        if (len == brands[i].len && !memcmp((const void *)name, brands[i].name, len)) return 1;
    return 0;
}

/* D4F6D0 registers property 112 on the plant bodies, including branches.
 * Disable only this vehicle contact, leaving the plant and its listeners intact. */
static inline int fallen_tree_disable(uintptr_t other, unsigned char *props)
{
    if (!g_on[G_FALLEN_TREE] || !ptr_ok(other) || !ptr_ok((uintptr_t)props)) return 0;
    unsigned layer = sr_rd_u32(other, OFF_BODY_COLL_LAYER) & 31u;
    if (layer != 5 && layer != 6) return 0;
    int count = sr_rd_i32(other, OFF_BODY_PROPS_CNT);
    uintptr_t list = sr_rd_ptr(other, OFF_BODY_PROPS_PTR);
    if (count < 1 || count > 64 || !ptr_ok(list)) return 0;
    for (int i = 0; i < count; ++i) {
        if (sr_rd_u32(list, 16 * i) != 112) continue;
        uintptr_t plant = sr_rd_ptr(list, 16 * i + 8);
        if (!ptr_ok(plant) || !fallen_tree_brand(sr_rd_ptr(plant, 16))) return 0;
        props[0x13] |= 0x08u;
        return 1;
    }
    return 0;
}

/* Only called for type 0 added events. */
static inline int fallen_tree_toi(uintptr_t self, uintptr_t event)
{
    uintptr_t mgr = sr_rd_ptr(event, 0x40);
    if (!ptr_ok(self) || !ptr_ok(mgr)) return 0;
    uintptr_t a = sr_rd_ptr(mgr, 0xA0), b = sr_rd_ptr(mgr, 0xA8);
    return fallen_tree_disable(a == self ? b : (b == self ? a : 0), (unsigned char *)sr_rd_ptr(event, 0x30));
}
#endif
