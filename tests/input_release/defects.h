/* The defects ../ptbr_defects/inject.cmake puts into copies of the port's input sources; one at a time, chosen while the
 * program runs. */
#ifndef TSR_INPUT_DEFECTS_H
#define TSR_INPUT_DEFECTS_H

enum InputDefect {
    INPUT_SOUND,
    INPUT_HALF_CHORD,     /* the pair is only left out while both are down */
    INPUT_AT_ONCE,        /* the first of the pair reaches the game before the second */
    INPUT_ALL_OR_NOTHING, /* everything waits for the last release */
    INPUT_ONLY_WHILE_READ, /* a menu the game did not read during goes unseen */
    INPUT_NOT_HIDDEN,
    INPUT_ANALOG_LEAKS,
    INPUT_NO_TIMEOUT, /* a menu waits for a release that never comes */
};

#ifdef __cplusplus
extern "C" {
#endif
extern int input_defect;
#ifdef __cplusplus
}
#endif

#endif
