// The defects ../ptbr_defects/inject.cmake puts into the copies of the installer that install_concurrency_tests.cpp links.
#pragma once

enum InstallDefect {
    INSTALL_SOUND,
    INSTALL_REMOVES_UNLOCKED,  // a removal beside an installation
    INSTALL_FORGETS_BACKUP,    // the removed update comes back from an interrupted installation
    INSTALL_FINISHES_UNLOCKED, // the start of a second launcher deletes what the first one is moving
    INSTALL_LEAVES_IMAGE,      // a removal that ended between its two renames
    INSTALL_DELETES_OTHERS,    // the player's own files go with the update
    INSTALL_IGNORES_GAME,      // the files change under a running game
    INSTALL_ICONS_UNLOCKED,
    INSTALL_NOT_ON_DRIVE,      // an archive that only the system's memory has counts as copied
    INSTALL_LATE_RECORD,       // the shared archive changes before every folder can undo it
};
extern int install_defect;
