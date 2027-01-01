/* The defects ../ptbr_defects/inject.cmake puts into the copy of runtime_savedata.c that savedata_param_tests.c includes. */
#ifndef TSR_PARAM_DEFECTS_H
#define TSR_PARAM_DEFECTS_H

enum ParamDefect {
    PARAM_SOUND,
    PARAM_IN_PLACE,        /* written over the old one, as 0.1.0 did */
    PARAM_FAILURE_IGNORED, /* the game is told that it was saved */
    PARAM_PART_READ,       /* what a cut file still has is taken for the save's */
    PARAM_LEFTOVERS_KEPT,
    PARAM_ONE_TRY, /* a file someone reads for a moment counts as a failure */
};
static int param_defect = PARAM_SOUND;

#endif
