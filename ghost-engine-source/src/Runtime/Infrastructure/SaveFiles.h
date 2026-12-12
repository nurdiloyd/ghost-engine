#pragma once

#include <functional>
#include <string>

// Files a game saves, written so that a crash, a kill or a full disk can
// never leave one half written (sands-engine.md E7, the game's lesson L6).
// Plain functions of the filesystem: any thread may call them, they keep no
// state and they never log, so a game may save on a thread of its own. Two
// writers of one path at once never corrupt it (each writes a temporary of
// its own, and the last rename wins whole), but which one wins is theirs to
// settle: the editors sharing a data folder take a FileLock around a
// read-modify-write (editor-tabs.md M1).
namespace SaveFiles
{
    // Writes `bytes` to `path` so that the file is, at every moment, either
    // the old one whole or the new one whole: the bytes go to a temporary
    // file beside it (`path` + ".writing-<pid>-<n>"), are flushed to the disk, read back
    // and compared, and only then is the temporary renamed over `path`. With
    // `backups` above 0, the file it replaces is kept as `path`.1, the one
    // before as `path`.2, and so on to `path`.`backups`, the oldest dropped.
    // Missing folders are made. False, with why in `outError`, when any step
    // fails; `path` is then what it was.
    bool WriteAtomically(const std::string& path, const std::string& bytes, int backups, std::string& outError);

    // A file read whole; false when it cannot be. On Windows it is opened
    // sharing deletion too, so reading never stops another process's
    // WriteAtomically from replacing it.
    bool Read(const std::string& path, std::string& outBytes);

    // The name of `path`'s backup `index` (1 is the newest): `path`.`index`.
    std::string BackupPath(const std::string& path, int index);

    // What a game loads a damaged save from: the first of `path`, `path`.1 …
    // `path`.`backups` that reads whole and that `isValid` accepts (the
    // game's own check: a header, a length, a hash). Answers which it was, 0
    // for `path` itself, -1 for none, with its bytes in `outBytes`.
    int ReadNewestValid(const std::string& path, int backups, const std::function<bool(const std::string&)>& isValid,
                        std::string& outBytes);
}
