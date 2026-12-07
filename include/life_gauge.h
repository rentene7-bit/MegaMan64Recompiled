#ifndef LIFE_GAUGE_H
#define LIFE_GAUGE_H

/* One UiElementGeneric is 0x28 bytes. The insert that advanced the cursor by
 * sizeof(a pointer) covered four of those slots. The game's walker still
 * steps 0x28 bytes, so the three slots that were not written this submit
 * keep the gauges from older frames, including their old health. */
#define UI_ELEMENT_BYTES 0x28

static inline int ui_cursor_bytes(int submits) {
    if (submits < 0) {
        return 0;
    }
    return submits * UI_ELEMENT_BYTES;
}

/* True for the first submit of a rendered frame. Later submits in that frame
 * are another copy. The frame id has to live in host memory: a static local
 * in the recompiled gauge function does not keep its value. */
static inline int life_gauge_accept_draw(int frame, int* last_frame) {
    if (last_frame == 0) {
        return 1;
    }
    if (*last_frame == frame) {
        return 0;
    }
    *last_frame = frame;
    return 1;
}

#endif
