#ifndef LIFE_GAUGE_H
#define LIFE_GAUGE_H

/* The scene update and the walking state each submit the life gauge into the
 * same UI list. A later submit in one rendered frame is another copy. The
 * draw counter stays put until the frame is presented, so every submit in
 * that frame shares it. */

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
