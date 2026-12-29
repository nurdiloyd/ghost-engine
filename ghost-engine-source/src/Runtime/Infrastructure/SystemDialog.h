#pragma once

#include <string>

// The system's own message box, for what a window cannot say itself: a start
// that failed before there was a picture, a save that could not be written as
// the game closes. Main thread only, and it holds the thread until it is
// answered. On Windows a message box over whatever window is in front;
// elsewhere the words go to the log and nothing is asked.
namespace SystemDialog
{
    // What its boxes are headed: the game's title in a player, set before
    // the window is made; "Ghost Engine" until then.
    void UseTitle(const std::string& title);
    const std::string& Title();

    // No box from here on, what would be asked answered with no: the session
    // is ending and nobody is there to answer.
    void SayNothing();

    // Said, with OK: something is wrong.
    void Tell(const std::string& text);
    // Said, with OK: something is as it should be.
    void Inform(const std::string& text);

    // Asked, with Retry and Cancel: true for Retry. False where no box can be
    // shown.
    bool AskToRetry(const std::string& text);
    // Asked, with Yes and No, under what is wrong: true for Yes. False where no
    // box can be shown.
    bool Ask(const std::string& text);

    // The system's file manager opened on a folder, over the game. False where
    // it cannot be.
    bool OpenFolder(const std::string& folder);
}
