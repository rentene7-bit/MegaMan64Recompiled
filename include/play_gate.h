#ifndef PLAY_GATE_H
#define PLAY_GATE_H

/* D_801BC654 keeps this address after the intro. It is the finished script's
 * end marker, not a running cutscene. Player +0xBD is 0 in that state. */
#define MM64R_CUTSCENE_SCRIPT_END 0x8023DD24u

/* MOJI_WORK.flags_0 bit set by the message task start (PS1 func_80054B88,
 * MOJI_TASK0_ON). A closed slot can still hold 0x00508000. */
#define MM64R_MOJI_TASK_ON 0x08000000u

static inline int cutscene_script_running(unsigned script) {
    return script != 0u && script != MM64R_CUTSCENE_SCRIPT_END;
}

static inline int moji_box_open(unsigned flags) {
    return (flags & MM64R_MOJI_TASK_ON) != 0;
}

#endif
