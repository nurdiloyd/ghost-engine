#pragma once

#include <string>

// Sends what a game leaves of a failure to its makers: a crash's or a hang's
// report (CrashReports) and a start the game itself refused (no OpenGL of the
// version it needs), which leaves none. To Sentry, or to whatever answers as it
// does, over the system's own HTTP: a report's dump goes up as a minidump, the
// report's words and its log beside it, a refusal as an event with the log.
//
// Nothing is sent until the player's main has said where to (UseDestination),
// which it does for a game whose manifest names it ("crashReportsTo"). Then a
// development build's reports go unasked, and a game asks its player first: at
// a start that is refused, in the system's box; after a crash, on its own
// title (Send), or in a box before anything else where the last run died
// before it had a title to show. The home folder's name, which is the user's,
// is taken out of the words and the log, and written over with stars in the
// dump that goes; the files on the disk stay as they were written.
//
// Main thread, but for the one thread of its own that reads the files and
// talks: it logs nothing, and what it has to say is logged by LogWhatCame. On
// Windows only; elsewhere there is nowhere to send to.
namespace ReportSender
{
    struct Destination
    {
        // Sentry's address of a project, its DSN: "https://<key>@<host>/<id>".
        std::string address;
        // What the releases are called there, "desert-sweepers": a report's own
        // version comes after it, "desert-sweepers@74".
        std::string application;
        // This run's version, for a start that is refused.
        std::string version;
        // "dev" or "prod".
        std::string environment;
        // A development build's, whose testers know: sent without asking.
        bool isUnasked = false;
    };

    // One whose address cannot be read is none, with the reason logged.
    void UseDestination(const Destination& destination);
    bool IsThere();
    bool IsUnasked();

    // Sends a report, its .txt's path, with the .dmp and the .log.txt beside
    // it. Answers at once; Now says how it went. A report that arrived is
    // marked by an empty "<report>.sent" and never sent again.
    void Send(const std::string& reportPath);
    bool WasSent(const std::string& reportPath);

    enum class Progress
    {
        Nothing,
        Sending,
        Sent,
        NotSent
    };
    // Of what was handed over last.
    Progress Now();

    // A start that cannot go on: said in the system's box, and sent, or asked
    // about and sent. `kind` is what such reports are gathered by,
    // "opengl-missing". Holds the thread until the box is answered and the
    // report is gone, or half a minute has shown that it does not go.
    void TellOfRefusal(const std::string& kind, const std::string& text);

    // Waits for what was handed over, so long at the most: false when it is
    // not through.
    bool WaitUntilSent(int milliseconds);
    // The lines the sending has to say, into the log.
    void LogWhatCame();
    // What is not through after so long is let go, and the thread joined.
    void Shutdown(int milliseconds);
}
