/* The defects ../ptbr_defects/inject.cmake puts into copies of the port's menu sources; one at a time, chosen while the
 * program runs. */
#ifndef TSR_CHEATS_MENU_DEFECTS_H
#define TSR_CHEATS_MENU_DEFECTS_H

enum CheatsDefect {
    CHEATS_SOUND,
    CHEATS_OPENS_OPTIONS, /* F10 as it was: the Options menu on its Cheats page */
    CHEATS_OPTIONS_FIRST,
    CHEATS_TWO_MENUS,
    CHEATS_OVER_THE_PANEL,
    CHEATS_CENTRED,
    CHEATS_SCALE,
    CHEATS_MISALIGNED,
    CHEATS_PORT_ACCENT,
    CHEATS_ACTIVATES,
    CHEATS_WRITES_SETTINGS,
    CHEATS_NO_QUESTION,
    CHEATS_CONFIRM_FIRST,
    CHEATS_NO_WAIT,
    CHEATS_ESCAPE_LEAKS, /* the game reads its input again while Escape is still down */
    CHEATS_PRESS_LEAKS,
    CHEATS_OLD_OUTCOME, /* the panel tells what an earlier request came to */
};

inline int cheats_defect = CHEATS_SOUND;

#endif
