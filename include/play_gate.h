#ifndef PLAY_GATE_H
#define PLAY_GATE_H

/* A natural end leaves D_801BC654 at 0x8023DD24. Start-skip leaves 0x8023DC9C.
 * Neither address is the running state. Player +0xBD bits 0x20 and 0x40 are
 * the scene lock (func_80048A9C sets bit 5, then swaps it for bit 6). */
#define MM64R_SCENE_LOCK 0x60u

/* MOJI_WORK.flags_0. func_80054B88 sets the task bit and can leave it after the
 * box is gone (seen as 0x28100000). MojiTaskExec sets the live bit, and the
 * frame loop only draws an entry that has it. 0x04000000 is the window drawer. */
#define MM64R_MOJI_TASK_ON 0x08000000u
#define MM64R_MOJI_LIVE 0x80000000u
#define MM64R_MOJI_DRAW 0x04000000u

static inline int cutscene_blocks_control(unsigned script, unsigned scene_byte) {
    (void)script;
    return (scene_byte & MM64R_SCENE_LOCK) != 0;
}

static inline int moji_box_open(unsigned flags) {
    if ((flags & MM64R_MOJI_TASK_ON) == 0) {
        return 0;
    }
    return (flags & (MM64R_MOJI_LIVE | MM64R_MOJI_DRAW)) != 0;
}

#endif
