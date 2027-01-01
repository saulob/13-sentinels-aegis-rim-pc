# inject(<source> <code> <code with the defect behind its switch>)
set(install launcher/game_install.cpp)
inject(${install} [=[    if (!lock.held()) {
        return {RemoveStatus::kBusy,]=] [=[    if (!lock.held() && install_defect != INSTALL_REMOVES_UNLOCKED) {
        return {RemoveStatus::kBusy,]=])
inject(${install} [=[    if (!lock.held()) {
        result.refused = RemoveStatus::kBusy;]=] [=[    if (!lock.held() && install_defect != INSTALL_REMOVES_UNLOCKED) {
        result.refused = RemoveStatus::kBusy;]=])
inject(${install} [=[    if (layout.Interrupted()) {
        return fail(]=] [=[    if (layout.Interrupted() && install_defect != INSTALL_FORGETS_BACKUP) {
        return fail(]=])
inject(${install} [=[    RecoverInstalls(roots, builds, kept);
    for (]=] [=[    if (install_defect != INSTALL_FORGETS_BACKUP) RecoverInstalls(roots, builds, kept);
    for (]=])
inject(${install} [=[    if (!lock.held()) {
        return false;
    }
    clean = true;]=] [=[    if (!lock.held() && install_defect != INSTALL_FINISHES_UNLOCKED) {
        return false;
    }
    clean = true;]=])
inject(${install} [=[        removed.MoveOrphanedImage();]=] [=[        if (install_defect != INSTALL_LEAVES_IMAGE) removed.MoveOrphanedImage();]=])
inject(${install} [=[        const Retired retired = RetireFolder(aside,]=] [=[        if (install_defect == INSTALL_DELETES_OTHERS) RemoveFolder(aside);
        const Retired retired = RetireFolder(aside,]=])
inject(launcher/install_lock.cpp [=[    return WaitForLock(GameUsePath(app0), LockKind::kExclusive, kAskingTries);]=]
    [=[    if (install_defect == INSTALL_IGNORES_GAME) return std::make_unique<FileLock>(GameUsePath(app0) += "-nobody");
    return WaitForLock(GameUsePath(app0), LockKind::kExclusive, kAskingTries);]=])
inject(launcher/controller_prompts.cpp [=[    if (!lock.held()) {]=] [=[    if (!lock.held() && install_defect != INSTALL_ICONS_UNLOCKED) {]=])
inject(launcher/install_fs.cpp [=[    if (copied >= kSyncBytes) {]=] [=[    if (copied >= kSyncBytes && install_defect != INSTALL_NOT_ON_DRIVE) {]=])
inject(launcher/cpk_patch.cpp [=[    if (hooks.recorded) hooks.recorded();]=] [=[    if (hooks.recorded && install_defect != INSTALL_LATE_RECORD) hooks.recorded();]=])
