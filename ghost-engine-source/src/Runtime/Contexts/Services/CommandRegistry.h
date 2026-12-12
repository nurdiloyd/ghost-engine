#pragma once

#include "Contexts/IAppContextUnit.h"

#include <nlohmann/json.hpp>

#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

// What a command is, as every front end shows it (editor-commands.md).
struct CommandSpec
{
    // ^[a-z][a-z0-9_]{0,63}$, so it is a Messages API tool name and an MCP
    // tool name as it stands. `game_` is kept for a game's own commands.
    std::string name;
    // What it does, and when it does nothing, in a sentence or two.
    std::string description;
    // selection, camera, run, history, authoring, build, project, architect,
    // editor, state; and game, for a game's own (IGame::ListCommands).
    std::string category;
    // A JSON Schema object: {"type":"object","properties":{..},"required":[..]}.
    // Empty means it takes no arguments.
    nlohmann::json inputSchema;
    // It only reads: an agent may run it while another holds the lock.
    bool readsOnly = false;
};

// A command's answer, given once: by its handler before it returns, or kept
// and given on a later frame by one that has to wait for something (a build,
// an AI turn). Copies share the one answer, so a handler can keep one.
//
// Given on the main thread; waited on from any thread (the agent server's).
class CommandReply
{
public:
    CommandReply();

    void Succeed(const std::string& message, const nlohmann::json& data = nlohmann::json::object());
    void Fail(const std::string& message, const nlohmann::json& data = nlohmann::json::object());

    bool IsDone() const;
    // Waits until it is done or `seconds` pass; true when it is done.
    bool WaitFor(double seconds) const;

    // Valid once IsDone.
    bool Succeeded() const;
    std::string Message() const;
    nlohmann::json Data() const;

    // Called once, on the thread that gives the answer, as it is given. The
    // registry logs with it.
    void SetOnDone(std::function<void(bool succeeded, const std::string& message)> onDone);

private:
    void Give(bool succeeded, const std::string& message, const nlohmann::json& data);

    struct State
    {
        mutable std::mutex mutex;
        mutable std::condition_variable doneChanged;
        bool isDone = false;
        bool succeeded = false;
        std::string message;
        nlohmann::json data;
        std::function<void(bool, const std::string&)> onDone;
    };
    std::shared_ptr<State> state;
};

// Every action the application offers, by name: what a key, a palette, the
// agent server and an MCP client all run, so none of them carries code of
// its own for any action and none can drift from the others.
//
// The runtime owns it because the agent server is here and a player needs
// one too; whoever is running fills it (the editor its actions, the game host
// what it can read). MAIN THREAD ONLY, as everything a command reaches is: the
// agent server asks the frame for whatever it needs from here.
class CommandRegistry : public IAppContextUnit
{
public:
    // Empty when the command can run now; otherwise why not, as a sentence.
    using Availability = std::function<std::string()>;
    using Handler = std::function<void(const nlohmann::json& args, CommandReply reply)>;

    void Bind() override;
    void Shutdown() override;

    // A name registered twice replaces the first.
    void Register(const CommandSpec& spec, Handler handler, Availability availability = nullptr);
    void Unregister(const std::string& name);

    // The key, or keys, that run it ("F", "Cmd+Shift+Z, Ctrl+Y"), for every
    // listing to show. The key bindings own the keys and say so here.
    void SetShortcut(const std::string& name, const std::string& label);

    const CommandSpec* Find(const std::string& name) const;
    // Why it cannot run now, or empty.
    std::string Unavailability(const std::string& name) const;

    // Every command with its shortcut and whether it can run now, as
    // GET /commands answers: the fields of an MCP tool and the editor's own.
    nlohmann::json Describe() const;
    // Up to three registered names nearest to one that is not.
    std::vector<std::string> NearestNames(const std::string& name) const;

    // A part of what get_state answers, read by its owner when asked.
    void AddStateSection(const std::string& name, std::function<nlohmann::json()> read);
    void RemoveStateSection(const std::string& name);
    nlohmann::json ReadState() const;

    struct Run
    {
        enum class Outcome
        {
            // The command ran, or said why it cannot now: `reply` has it, or
            // will once the command is done.
            Ran,
            NoSuchCommand,
            BadArguments
        };
        Outcome outcome = Outcome::NoSuchCommand;
        // What is wrong with the arguments.
        std::string problem;
        CommandReply reply;
    };

    // Checks the arguments against the command's schema, asks whether it can
    // run now, runs it, and logs what came of it with `source` ("key F",
    // "agent claude-x") unless it only reads. `args` may be null for none.
    Run Execute(const std::string& name, const nlohmann::json& args, const std::string& source);

    // Asked with every command whose arguments fit, before whether it can run
    // now and before it runs: what a command needs in front for it, the
    // editor puts there (the editor's project-flow.md D9: one that acts on
    // the game opens the Game). One at a time; null for none. Kept beside the
    // class rather than in it, so a module built against these headers sees
    // the class laid out as before.
    using BeforeRun = std::function<void(const CommandSpec& spec, const nlohmann::json& args)>;
    void SetBeforeRun(BeforeRun hook);

    // How many commands that ran are still waiting on a later frame for
    // their answer (a build, a measurement, a capture): while any is, the
    // editor draws every frame (editor-performance.md M4 (2)). Kept beside
    // the class too. Main thread.
    size_t WaitingCount() const;

private:
    // Empty when `args` fits the schema; otherwise the first thing wrong.
    static std::string CheckArguments(const nlohmann::json& schema, const nlohmann::json& args);

    struct Entry
    {
        CommandSpec spec;
        Handler handler;
        Availability availability;
        std::string shortcut;
    };
    // Ordered by name, so every listing is.
    std::map<std::string, Entry> commands;
    std::map<std::string, std::function<nlohmann::json()>> stateSections;
};
