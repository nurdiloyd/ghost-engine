#pragma once

#include "Contexts/Editor/Builder/ProjectBuilder.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <functional>
#include <string>

// The tools the Architect edits a project with (every-project-native.md D7):
// list_files, read_file, write_file, edit_file, delete_file and build, as the
// Messages API's tool use calls them.
//
// Every path is the project's: relative to its directory, refused when it
// leads outside it or through a hidden directory. What may be written is
// narrower — scene.json and files under src/, the project's data and its
// code — so the manifest, whose `build` argv the editor runs, is never the
// AI's to change.
//
// `build` compiles the project now (ProjectBuilder::BuildNow) and checks its
// scene.json, so the model meets its own errors in the turn that made them.
// It builds only code the project was trusted with when the turn began: the
// AI's own edits to trusted code are trusted (D8), and code that was waiting
// on the user still is.
//
// The tools that look at and drive the editor (architect-agent.md M4,
// input-layers.md M2) — look, play, stop, step, objects, object, read_log,
// editor_commands, run_command, editor_click, editor_keys, editor_type, and
// the load half of build —
// go through the editor function AIService gives (AIService::CallEditor),
// which hands them to the main thread and waits.
//
// One instance per AI turn, on the reply worker. Nothing here touches the
// main thread's state; ProjectBuilder::BuildNow is safe from any thread.
class ProjectTools
{
public:
    // `mayBuild`: whether the project's code was trusted when the turn began.
    ProjectTools(const ProjectBuilder::Project& project, bool mayBuild);

    // The tools as the request's "tools" array takes them.
    static nlohmann::json Definitions();

    // Runs one call, by the tool's name and its input. What comes back is the
    // tool_result's text; `outIsError` says whether the call failed.
    std::string Run(const std::string& name, const nlohmann::json& input, bool& outIsError);
    // The same, as the tool_result's content: the text, or for look a picture
    // and a line about it.
    nlohmann::json RunForContent(const std::string& name, const nlohmann::json& input, bool& outIsError);

    // The editor: (kind, name, args) → {ok, message, data, ...}, as
    // AIService::CallEditor answers for the turn's project. Without one, the
    // editor's tools say there is no editor.
    using EditorFunction =
        std::function<nlohmann::json(const std::string& kind, const std::string& name, const nlohmann::json& args)>;
    void SetEditor(EditorFunction function, uint64_t logLineAtStart);

    // Whether the turn pressed Play, so its end can stop a run it left going.
    bool HasPlayed() const
    {
        return hasPlayed;
    }

    // What list_files answers: every file of the project with its size.
    std::string ListFiles() const;

    // The build and the scene check together, as the editor runs them once the
    // model stops: empty when the project builds and its scene is sound,
    // otherwise what is wrong, ready to send back. `outLacksToolchain` says the
    // failure is the machine's, not something the model can fix.
    std::string Check(bool& outLacksToolchain);

    // Whether this turn wrote, edited or deleted anything.
    bool ChangedFiles() const
    {
        return hasChangedFiles;
    }

private:
    // The path as one inside the project, or false with why it is not.
    bool Resolve(const std::string& relativePath, bool forWriting, std::string& outPath, std::string& outProblem) const;

    std::string ReadFile(const nlohmann::json& input, bool& outIsError);
    std::string WriteFile(const nlohmann::json& input, bool& outIsError);
    std::string EditFile(const nlohmann::json& input, bool& outIsError);
    std::string DeleteFile(const nlohmann::json& input, bool& outIsError);
    std::string Build(bool& outIsError);
    // A command through the editor, answered as text: its sentence, then its
    // data as JSON when it has any.
    std::string EditorCommand(const std::string& name, const nlohmann::json& args, bool& outIsError);
    // press_keys and click, as events the editor plays into the game.
    std::string Play(const std::string& name, const nlohmann::json& input, bool& outIsError);
    // editor_commands and run_command: the editor's commands the Architect is
    // offered (input-layers.md M2).
    std::string EditorCommands(const std::string& name, const nlohmann::json& input, bool& outIsError);
    // editor_click, editor_keys and editor_type: the Architect's hands on the
    // editor itself, through the agent server's lock (AgentServer::InjectInput).
    std::string DriveEditor(const std::string& name, const nlohmann::json& input, bool& outIsError);

    // What is wrong with scene.json, one problem a line; empty when nothing
    // is, or when the project has none.
    std::string SceneProblems() const;

    ProjectBuilder::Project project;
    bool mayBuild = false;
    bool hasChangedFiles = false;
    bool hasPlayed = false;
    EditorFunction editor;
    uint64_t logStart = 0;
};
