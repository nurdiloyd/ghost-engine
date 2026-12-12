#include "Contexts/Editor/AI/ProjectTools.h"

#include "Contexts/Contexts.h"
#include "Contexts/Game/SceneParser.h"
#include "Contexts/Editor/Services/ProjectService.h"
#include "Contexts/Game/SceneSpec.h"
#include "Infrastructure/Constants.h"
#include "Infrastructure/GeneratedMesh.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <map>
#include <fstream>
#include <regex>
#include <set>
#include <sstream>
#include <vector>

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace
{
    // Large enough for any source file or scene the model should be reading
    // whole; a bigger file is an asset, not something to put in a request.
    const std::uintmax_t kLargestReadFile = 200 * 1024;

    // Enough of a compiler's or a build's output for the model to fix what it
    // wrote; a cascade of errors helps nobody and costs the request.
    const size_t kLargestBuildOutput = 8000;

    const std::string kSceneFile = "scene.json";
    const std::string kSourceDirectory = "src";

    // Directories list_files leaves out: what a build leaves, and an export.
    const std::set<std::string> kSkippedDirectories = {"build", "export", "cache"};

    std::string ReadWhole(const fs::path& path)
    {
        std::ifstream in(path, std::ios::binary);
        std::stringstream buffer;
        buffer << in.rdbuf();
        return buffer.str();
    }

    bool WriteWhole(const fs::path& path, const std::string& text)
    {
        std::error_code error;
        fs::create_directories(path.parent_path(), error);
        std::ofstream out(path, std::ios::binary);
        if (!out.is_open())
        {
            return false;
        }
        out << text;
        return static_cast<bool>(out);
    }

    std::string StringInput(const json& input, const char* key)
    {
        if (input.is_object() && input.contains(key) && input[key].is_string())
        {
            return input[key].get<std::string>();
        }
        return "";
    }

    bool HasStringInput(const json& input, const char* key)
    {
        return input.is_object() && input.contains(key) && input[key].is_string();
    }

    std::string Truncated(const std::string& text)
    {
        if (text.size() <= kLargestBuildOutput)
        {
            return text;
        }
        return text.substr(0, kLargestBuildOutput) + "\n(more follows; fix these first)";
    }

    // Strict unless it takes a free object (run_command's args), which strict
    // tool use cannot describe.
    json Tool(const std::string& name, const std::string& description, const json& properties,
              const std::vector<std::string>& required, bool isStrict = true)
    {
        json schema;
        schema["type"] = "object";
        schema["properties"] = properties;
        schema["required"] = required;
        schema["additionalProperties"] = false;

        json tool;
        tool["name"] = name;
        tool["description"] = description;
        tool["input_schema"] = schema;
        if (isStrict)
        {
            tool["strict"] = true;
        }
        return tool;
    }

    // GLFW's codes by the names a behaviour's ghost::Key uses, and the keys a
    // game may also want; what press_keys takes.
    int KeyCode(const std::string& name)
    {
        static const std::map<std::string, int> codes = {
            {"Space", 32}, {"Enter", 257}, {"Escape", 256}, {"Tab", 258}, {"Backspace", 259}, {"Delete", 261},
            {"Right", 262}, {"Left", 263}, {"Down", 264}, {"Up", 265}, {"LeftShift", 340}, {"Shift", 340},
            {"LeftControl", 341}, {"Control", 341}, {"LeftAlt", 342}, {"Alt", 342}, {"Super", 343},
            {"Home", 268}, {"End", 269}, {"PageUp", 266}, {"PageDown", 267},
#ifdef _WIN32
            // The editor's chord key: Command on macOS, Control on Windows.
            {"Command", 341},
#else
            {"Command", 343},
#endif
        };
        auto found = codes.find(name);
        if (found != codes.end())
        {
            return found->second;
        }
        if (name.size() == 1 && name[0] >= 'A' && name[0] <= 'Z')
        {
            return name[0];
        }
        if (name.size() == 1 && name[0] >= 'a' && name[0] <= 'z')
        {
            return name[0] - 'a' + 'A';
        }
        if (name.size() == 6 && name.rfind("Digit", 0) == 0 && name[5] >= '0' && name[5] <= '9')
        {
            return name[5];
        }
        return 0;
    }

    // The editor's commands the Architect is never offered (input-layers.md
    // M2): what leaves or changes the project as a whole, what trusts code,
    // the chat and the Architect's own turn, the editor's look, which is the
    // developer's taste, and what opens another application or window
    // (open_credit, check_for_updates).
    // build is the Architect's own tool, which knows what the turn may trust.
    bool IsOfferedCommand(const std::string& name)
    {
        static const std::set<std::string> withheld = {
            "trust_code", "decline_code", "open_project", "new_project", "go_home", "delete_project",
            "list_projects", "export_project", "show_export_popup", "cancel_export", "ask_architect", "stop_architect",
            "undo_architect_turn", "toggle_chat", "show_home_settings", "open_credit", "check_for_updates", "show_command_palette",
            "show_color_picker", "set_appearance", "build"};
        if (withheld.count(name) > 0)
        {
            return false;
        }
        return name.rfind("set_theme_", 0) != 0 && name.rfind("reset_theme", 0) != 0 &&
               name.rfind("list_theme_", 0) != 0;
    }

    // "Command+Shift+Z" as its key codes, the last the key and the rest held
    // around it; empty when a name is not a key.
    std::vector<int> ChordCodes(const std::string& chord)
    {
        std::vector<int> codes;
        size_t start = 0;
        while (start <= chord.size())
        {
            size_t plus = chord.find('+', start);
            std::string part = chord.substr(start, plus == std::string::npos ? std::string::npos : plus - start);
            int code = KeyCode(part);
            if (code == 0)
            {
                return {};
            }
            codes.push_back(code);
            if (plus == std::string::npos)
            {
                break;
            }
            start = plus + 1;
        }
        return codes;
    }

    json PathProperty(const std::string& description)
    {
        return json{{"type", "string"}, {"description", description}};
    }

    // The behaviour names the project's files register: GHOST_BEHAVIOUR(Name)
    // and GHOST_BEHAVIOUR_AS(Name, Type), read off the text.
    std::set<std::string> RegisteredBehaviourNames(const fs::path& sourceDirectory)
    {
        std::set<std::string> names;
        static const std::regex registration(R"(GHOST_BEHAVIOUR(?:_AS)?\s*\(\s*([A-Za-z_][A-Za-z0-9_]*))");
        std::error_code error;
        if (!fs::is_directory(sourceDirectory, error))
        {
            return names;
        }
        for (fs::recursive_directory_iterator iterator(sourceDirectory, error);
             !error && iterator != fs::recursive_directory_iterator(); iterator.increment(error))
        {
            if (!iterator->is_regular_file(error))
            {
                continue;
            }
            std::string extension = iterator->path().extension().string();
            if (extension != ".cpp" && extension != ".h" && extension != ".hpp")
            {
                continue;
            }
            std::string text = ReadWhole(iterator->path());
            for (std::sregex_iterator match(text.begin(), text.end(), registration), end; match != end; ++match)
            {
                names.insert((*match)[1].str());
            }
        }
        return names;
    }
}

ProjectTools::ProjectTools(const ProjectBuilder::Project& project, bool mayBuild)
    : project(project), mayBuild(mayBuild)
{
}

json ProjectTools::Definitions()
{
    json tools = json::array();
    tools.push_back(Tool("list_files",
                         "List every file of the project, each with its path relative to the project and its size.",
                         json::object(), {}));
    tools.push_back(Tool("read_file", "Show the whole text of one of the project's files.",
                         {{"path", PathProperty("The file's path relative to the project, e.g. src/Game.cpp.")}},
                         {"path"}));
    tools.push_back(Tool("write_file",
                         "Write a whole file, replacing it if it exists and creating it (and its directories) if "
                         "not. Only scene.json and files under src/ can be written.",
                         {{"path", PathProperty("The file's path relative to the project, e.g. "
                                                "src/behaviours/Spinner.cpp.")},
                          {"content", json{{"type", "string"}, {"description", "The file's whole new text."}}}},
                         {"path", "content"}));
    tools.push_back(Tool("edit_file",
                         "Replace one exact piece of a file's text with another. old_text must appear in the file "
                         "exactly once, spaces and line breaks included. Only scene.json and files under src/ can "
                         "be edited.",
                         {{"path", PathProperty("The file's path relative to the project.")},
                          {"old_text", json{{"type", "string"}, {"description", "The text to replace, copied exactly."}}},
                          {"new_text", json{{"type", "string"}, {"description", "What replaces it."}}}},
                         {"path", "old_text", "new_text"}));
    tools.push_back(Tool("delete_file", "Delete a file under src/.",
                         {{"path", PathProperty("The file's path relative to the project.")}}, {"path"}));
    tools.push_back(Tool("build",
                         "Compile the project's code, check scene.json, and load the result into the editor, so "
                         "look, play and objects then see what you just wrote. Says what is wrong if anything is: "
                         "the compiler's errors with file, line and column, and scene.json's problems. A run in "
                         "progress is stopped by the load.",
                         json::object(), {}));
    tools.push_back(Tool("look",
                         "See the game: a picture of its last frame as the game draws it, in the Game view (what "
                         "a player sees, through the scene's camera) or the Scene view (the editor's free camera). "
                         "Call build first to see what you just wrote. While the game runs, the Game view shows "
                         "the run as it is now. \"window\" is the whole editor window as the developer sees it — "
                         "Hierarchy, Inspector, top bar, viewport — in window points, to find where to "
                         "editor_click.",
                         {{"view", json{{"type", "string"},
                                        {"enum", json::array({"game", "scene", "window"})},
                                        {"description", "\"game\" for the player's view, \"scene\" for the "
                                                        "editor's, \"window\" for the whole editor."}}}},
                         {"view"}));
    tools.push_back(Tool("play",
                         "Start the game as the Play button does, held at its first step (nothing moves until "
                         "step), so what follows is exact and repeatable. The world is kept and stop puts it back.",
                         json::object(), {}));
    tools.push_back(Tool("step",
                         "Advance the running game by count physics steps of 1/60 s each (1 to 600), then hold it. "
                         "Answers the game time since play. play first.",
                         {{"count", json{{"type", "integer"}, {"description", "How many steps; 60 is one second."}}}},
                         {"count"}));
    tools.push_back(Tool("stop",
                         "Stop the game as the Stop button does: the world goes back to where play found it.",
                         json::object(), {}));
    tools.push_back(Tool("objects",
                         "List every object the game has now, with its position, rotation (a quaternion) and scale "
                         "(half-extents). During a run, where things are in the run.",
                         json::object(), {}));
    tools.push_back(Tool("object",
                         "Read one object as the Inspector shows it: its transform, its bounds, and every component "
                         "with its fields.",
                         {{"name", json{{"type", "string"}, {"description", "The object's name, exactly."}}}},
                         {"name"}));
    tools.push_back(Tool("press_keys",
                         "Play the running game with the keyboard: hold the keys together for steps physics steps "
                         "(60 is one second), then let go. While the run is held (play holds it) the game is stepped "
                         "exactly that far with them down, so the same press gives the same result. Keys: Left, "
                         "Right, Up, Down, Space, Enter, Escape, Tab, Shift, Control, Alt, A to Z, Digit0 to Digit9. "
                         "Answers whether the game heard them and the game time that passed.",
                         {{"keys", json{{"type", "array"},
                                        {"items", json{{"type", "string"}}},
                                        {"description", "The keys held together, e.g. [\"Right\"] or [\"Up\", \"Space\"]."}}},
                          {"steps", json{{"type", "integer"}, {"description", "How many physics steps they are held."}}}},
                         {"keys", "steps"}));
    tools.push_back(Tool("click",
                         "Click on the game view with the mouse: x and y are 0 to 1 across and down the Game view, as "
                         "a behaviour's ghost::Input::PointerX/Y read it. The game is then stepped once, so a "
                         "behaviour that reads PointerPressed sees it. look first to find where to click.",
                         {{"x", json{{"type", "number"}, {"description", "0 (left edge) to 1 (right edge)."}}},
                          {"y", json{{"type", "number"}, {"description", "0 (top edge) to 1 (bottom edge)."}}},
                          {"button", json{{"type", "string"},
                                          {"enum", json::array({"left", "right", "middle"})},
                                          {"description", "Which button; usually left."}}}},
                         {"x", "y", "button"}));
    tools.push_back(Tool("editor_commands",
                         "List the editor's commands you may run with run_command — selecting, framing, moving and "
                         "editing objects and their components, undo and redo, the view and the Scene camera — each "
                         "with its description, its arguments as a JSON Schema, and whether it can run now and why "
                         "not.",
                         json::object(), {}));
    tools.push_back(Tool("run_command",
                         "Run one of the editor's commands, as the developer's keys and buttons do: each edit is one "
                         "undo step and is saved to scene.json at once. Answers whether it ran, a sentence, and its "
                         "data. editor_commands lists them.",
                         {{"name", json{{"type", "string"}, {"description", "The command's name, e.g. select_object."}}},
                          {"args", json{{"type", "object"},
                                        {"description", "Its arguments, as its inputSchema says; {} for none."}}}},
                         {"name", "args"}, false));
    tools.push_back(Tool("editor_click",
                         "Click the editor itself with the mouse at x, y in window points (0, 0 the window's top "
                         "left), as look with view \"window\" shows it: a Hierarchy row, an Inspector field, a "
                         "button. The chat card is the developer's and does not take your clicks.",
                         {{"x", json{{"type", "number"}, {"description", "Window points from the left edge."}}},
                          {"y", json{{"type", "number"}, {"description", "Window points from the top edge."}}},
                          {"button", json{{"type", "string"},
                                          {"enum", json::array({"left", "right", "middle"})},
                                          {"description", "Which button; usually left."}}}},
                         {"x", "y", "button"}));
    tools.push_back(Tool("editor_keys",
                         "Press keys in the editor, one after another: a key's name, or a chord joined by + with the "
                         "key last, e.g. \"Escape\", \"Command+D\", \"Command+Shift+Z\", \"F\". Command is the "
                         "editor's chord key (Cmd on macOS, Ctrl on Windows). Keys: Left, Right, Up, Down, Space, "
                         "Enter, Escape, Tab, Backspace, Delete, Home, End, PageUp, PageDown, Shift, Control, Alt, "
                         "Command, A to Z, Digit0 to Digit9.",
                         {{"keys", json{{"type", "array"},
                                        {"items", json{{"type", "string"}}},
                                        {"description", "Pressed in this order, each let go before the next."}}}},
                         {"keys"}));
    tools.push_back(Tool("editor_type",
                         "Type text into the editor's field that has focus — editor_click one first (an Inspector "
                         "field, the Hierarchy's rename) — then editor_keys Enter to commit it. Not into the chat.",
                         {{"text", json{{"type", "string"}, {"description", "The characters to type."}}}},
                         {"text"}));
    tools.push_back(Tool("read_log",
                         "Read the editor's log lines since this turn began: builds, loads, warnings about the "
                         "scene, what a run did. contains keeps only the lines with that text (\"\" for all).",
                         {{"contains", json{{"type", "string"}, {"description", "Text a line must contain, or \"\"."}}}},
                         {"contains"}));
    return tools;
}

void ProjectTools::SetEditor(EditorFunction function, uint64_t logLineAtStart)
{
    editor = std::move(function);
    logStart = logLineAtStart;
}

json ProjectTools::RunForContent(const std::string& name, const json& input, bool& outIsError)
{
    outIsError = false;
    if (name != "look")
    {
        return Run(name, input, outIsError);
    }
    if (!editor)
    {
        outIsError = true;
        return "There is no editor to look through.";
    }
    std::string view = StringInput(input, "view");
    if (view != "scene" && view != "window")
    {
        view = "game";
    }
    json seen = editor("look", "", json{{"view", view}});
    if (!seen.value("ok", false))
    {
        outIsError = true;
        return seen.value("message", std::string("The editor could not show the game."));
    }
    if (view == "window")
    {
        char scale[32];
        std::snprintf(scale, sizeof(scale), "%g", seen.value("pointsPerPixel", 1.0));
        return json::array(
            {json{{"type", "image"},
                  {"source", json{{"type", "base64"}, {"media_type", "image/png"}, {"data", seen["png"]}}}},
             json{{"type", "text"},
                  {"text", "The editor window, " + std::to_string(seen.value("width", 0)) + " by " +
                               std::to_string(seen.value("height", 0)) + " pixels; one pixel is " + scale +
                               " window points, so editor_click takes a pixel's x and y times " + scale + "."}}});
    }
    return json::array(
        {json{{"type", "image"},
              {"source", json{{"type", "base64"}, {"media_type", "image/png"}, {"data", seen["png"]}}}},
         json{{"type", "text"},
              {"text", "The " + view + " view, " + std::to_string(seen.value("width", 0)) + " by " +
                           std::to_string(seen.value("height", 0)) + " pixels."}}});
}

std::string ProjectTools::EditorCommand(const std::string& name, const json& args, bool& outIsError)
{
    if (!editor)
    {
        outIsError = true;
        return "There is no editor to ask.";
    }
    json answer = editor("command", name, args);
    outIsError = !answer.value("ok", false);
    std::string text = answer.value("message", std::string());
    if (answer.contains("data") && answer["data"].is_object() && !answer["data"].empty())
    {
        text += "\n" + answer["data"].dump();
    }
    return text;
}

std::string ProjectTools::Run(const std::string& name, const json& input, bool& outIsError)
{
    outIsError = false;
    if (name == "play")
    {
        // Held from its first step: what the Architect then measures is the
        // same every time it measures it (agent-tools.md M2).
        EditorCommand("pause", json::object(), outIsError);
        std::string said = EditorCommand("play", json::object(), outIsError);
        hasPlayed = hasPlayed || !outIsError;
        return said;
    }
    if (name == "step")
    {
        int count = (input.is_object() && input.contains("count") && input["count"].is_number_integer())
                        ? input["count"].get<int>()
                        : 1;
        if (count < 1 || count > 600)
        {
            outIsError = true;
            return "count is 1 to 600.";
        }
        return EditorCommand("step_frames", json{{"count", count}}, outIsError);
    }
    if (name == "stop")
    {
        return EditorCommand("stop", json::object(), outIsError);
    }
    if (name == "objects")
    {
        return EditorCommand("list_objects", json::object(), outIsError);
    }
    if (name == "object")
    {
        return EditorCommand("get_object", json{{"object", StringInput(input, "name")}}, outIsError);
    }
    if (name == "press_keys" || name == "click")
    {
        return Play(name, input, outIsError);
    }
    if (name == "editor_commands" || name == "run_command")
    {
        return EditorCommands(name, input, outIsError);
    }
    if (name == "editor_click" || name == "editor_keys" || name == "editor_type")
    {
        return DriveEditor(name, input, outIsError);
    }
    if (name == "read_log")
    {
        json args = {{"sinceLine", logStart}, {"lines", 400}};
        std::string contains = StringInput(input, "contains");
        if (!contains.empty())
        {
            args["contains"] = contains;
        }
        return EditorCommand("read_log", args, outIsError);
    }
    if (name == "list_files")
    {
        return ListFiles();
    }
    if (name == "read_file")
    {
        return ReadFile(input, outIsError);
    }
    if (name == "write_file")
    {
        return WriteFile(input, outIsError);
    }
    if (name == "edit_file")
    {
        return EditFile(input, outIsError);
    }
    if (name == "delete_file")
    {
        return DeleteFile(input, outIsError);
    }
    if (name == "build")
    {
        return Build(outIsError);
    }

    outIsError = true;
    return "There is no tool named " + name + ".";
}

std::string ProjectTools::ListFiles() const
{
    fs::path directory(project.directory);
    std::vector<std::string> lines;
    std::error_code error;
    for (fs::recursive_directory_iterator iterator(directory, error);
         !error && iterator != fs::recursive_directory_iterator(); iterator.increment(error))
    {
        std::string name = iterator->path().filename().string();
        bool isHidden = !name.empty() && name[0] == '.';
        if (iterator->is_directory(error))
        {
            if (isHidden || (iterator.depth() == 0 && kSkippedDirectories.count(name) > 0))
            {
                iterator.disable_recursion_pending();
            }
            continue;
        }
        if (isHidden || !iterator->is_regular_file(error) || Constants::IsModuleArtefact(iterator->path()))
        {
            continue;
        }
        std::uintmax_t size = iterator->file_size(error);
        lines.push_back(iterator->path().lexically_relative(directory).generic_string() + " (" +
                        std::to_string(size) + " bytes)");
    }

    std::sort(lines.begin(), lines.end());
    std::string text;
    for (const std::string& line : lines)
    {
        text += line + "\n";
    }
    return text.empty() ? "(the project has no files)" : text;
}

namespace
{
    // CON, PRN, AUX, NUL, COM1-9 and LPT1-9, with or without an extension:
    // names Windows gives its devices in every directory, so a file cannot
    // have them there.
    bool IsReservedDeviceName(const std::string& part)
    {
        std::string stem = part.substr(0, part.find('.'));
        for (char& character : stem)
        {
            character = static_cast<char>(std::toupper(static_cast<unsigned char>(character)));
        }
        if (stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL")
        {
            return true;
        }
        return stem.size() == 4 && (stem.compare(0, 3, "COM") == 0 || stem.compare(0, 3, "LPT") == 0) &&
               stem[3] >= '1' && stem[3] <= '9';
    }
}

bool ProjectTools::Resolve(const std::string& relativePath, bool forWriting, std::string& outPath,
                           std::string& outProblem) const
{
    fs::path relative = fs::path(relativePath).lexically_normal();
    // Not only absolute paths: on Windows "C:foo" and "\foo" are not
    // absolute and still leave the project, by a drive or from a root.
    if (relativePath.empty() || relative.empty() || relative.is_absolute() || relative.has_root_name() ||
        relative.has_root_directory())
    {
        outProblem = "Give a path relative to the project, e.g. src/Game.cpp.";
        return false;
    }

    std::vector<std::string> parts;
    for (const fs::path& part : relative)
    {
        parts.push_back(part.string());
    }
    for (const std::string& part : parts)
    {
        if (part == ".." || (!part.empty() && part[0] == '.' && part != "."))
        {
            outProblem = relativePath + " is outside the project, or in a hidden directory.";
            return false;
        }
    }

    if (forWriting)
    {
        for (const std::string& part : parts)
        {
            if (IsReservedDeviceName(part))
            {
                outProblem = relativePath + " uses a name Windows keeps for a device (" + part + "); choose another.";
                return false;
            }
        }
        bool isScene = (relative.generic_string() == kSceneFile);
        bool isSource = (parts.size() >= 2 && parts.front() == kSourceDirectory);
        if (!isScene && !isSource)
        {
            outProblem = "Only scene.json and files under src/ can be written; " + relativePath + " cannot.";
            return false;
        }
    }

    // A link inside the project must not lead out of it either.
    std::error_code error;
    fs::path root = fs::weakly_canonical(project.directory, error);
    fs::path resolved = fs::weakly_canonical(fs::path(project.directory) / relative, error);
    std::string rootText = root.generic_string() + "/";
    if (error || resolved.generic_string().compare(0, rootText.size(), rootText) != 0)
    {
        outProblem = relativePath + " is outside the project.";
        return false;
    }

    outPath = (fs::path(project.directory) / relative).string();
    return true;
}

std::string ProjectTools::ReadFile(const json& input, bool& outIsError)
{
    std::string path;
    std::string problem;
    if (!Resolve(StringInput(input, "path"), false, path, problem))
    {
        outIsError = true;
        return problem;
    }

    std::error_code error;
    if (!fs::is_regular_file(path, error))
    {
        outIsError = true;
        return StringInput(input, "path") + " does not exist.";
    }
    if (fs::file_size(path, error) > kLargestReadFile)
    {
        outIsError = true;
        return StringInput(input, "path") + " is too large to read.";
    }

    std::string text = ReadWhole(path);
    if (text.find('\0') != std::string::npos)
    {
        outIsError = true;
        return StringInput(input, "path") + " is not a text file.";
    }
    return text.empty() ? "(the file is empty)" : text;
}

std::string ProjectTools::WriteFile(const json& input, bool& outIsError)
{
    std::string path;
    std::string problem;
    if (!HasStringInput(input, "content") || !Resolve(StringInput(input, "path"), true, path, problem))
    {
        outIsError = true;
        return problem.empty() ? "write_file needs a path and a content." : problem;
    }

    std::string content = StringInput(input, "content");
    if (!WriteWhole(path, content))
    {
        outIsError = true;
        return "Could not write " + StringInput(input, "path") + ".";
    }
    hasChangedFiles = true;
    return "Wrote " + StringInput(input, "path") + " (" + std::to_string(content.size()) + " bytes).";
}

std::string ProjectTools::EditFile(const json& input, bool& outIsError)
{
    std::string path;
    std::string problem;
    if (!HasStringInput(input, "old_text") || !HasStringInput(input, "new_text") ||
        !Resolve(StringInput(input, "path"), true, path, problem))
    {
        outIsError = true;
        return problem.empty() ? "edit_file needs a path, an old_text and a new_text." : problem;
    }

    std::error_code error;
    if (!fs::is_regular_file(path, error))
    {
        outIsError = true;
        return StringInput(input, "path") + " does not exist; write it with write_file.";
    }

    std::string text = ReadWhole(path);
    std::string oldText = StringInput(input, "old_text");
    std::string newText = StringInput(input, "new_text");
    if (oldText.empty())
    {
        outIsError = true;
        return "old_text is empty; give the exact text to replace.";
    }

    size_t first = text.find(oldText);
    if (first == std::string::npos)
    {
        outIsError = true;
        return "old_text does not appear in " + StringInput(input, "path") +
               ". Read the file and copy the text exactly, spaces and line breaks included.";
    }
    if (text.find(oldText, first + 1) != std::string::npos)
    {
        outIsError = true;
        return "old_text appears more than once in " + StringInput(input, "path") +
               "; include enough around it to make it unique.";
    }

    text.replace(first, oldText.size(), newText);
    if (!WriteWhole(path, text))
    {
        outIsError = true;
        return "Could not write " + StringInput(input, "path") + ".";
    }
    hasChangedFiles = true;
    return "Edited " + StringInput(input, "path") + ".";
}

std::string ProjectTools::DeleteFile(const json& input, bool& outIsError)
{
    std::string path;
    std::string problem;
    std::string relativePath = StringInput(input, "path");
    if (!Resolve(relativePath, true, path, problem) || fs::path(relativePath).lexically_normal() == kSceneFile)
    {
        outIsError = true;
        return problem.empty() ? "scene.json cannot be deleted." : problem;
    }

    std::error_code error;
    if (!fs::is_regular_file(path, error) || !fs::remove(path, error))
    {
        outIsError = true;
        return relativePath + " is not a file that could be deleted.";
    }
    hasChangedFiles = true;
    return "Deleted " + relativePath + ".";
}

std::string ProjectTools::Build(bool& outIsError)
{
    bool lacksToolchain = false;
    std::string problems = Check(lacksToolchain);
    if (!problems.empty())
    {
        outIsError = true;
        return problems;
    }
    if (!editor)
    {
        return "Build succeeded.";
    }

    // Loaded into the editor, as Cmd+B does. Code the turn may build is the
    // developer's own session, trusted as it now stands, or the editor would
    // stop to ask about every edit (every-project-native.md D8).
    if (mayBuild)
    {
        ProjectService::TrustCode(project.directory, {ProjectBuilder::SourceTreeHash(project)});
    }
    bool isLoadError = false;
    std::string loaded = EditorCommand("build", json::object(), isLoadError);
    if (isLoadError)
    {
        outIsError = true;
        return "It compiled, but the editor did not load it: " + loaded;
    }
    return "Build succeeded, and the editor loaded it.";
}

std::string ProjectTools::Check(bool& outLacksToolchain)
{
    outLacksToolchain = false;
    std::string problems;

    if (!mayBuild)
    {
        problems += "The project's code is waiting for the developer to trust it, so it cannot be built yet; it "
                    "is built once they do.\n";
    }
    else
    {
        ProjectBuilder::Result built = Contexts::Get<ProjectBuilder>()->BuildNow(project);
        if (built.outcome == ProjectBuilder::Outcome::NoToolchain)
        {
            outLacksToolchain = true;
            // What is missing and what to install, in the platform's words
            // (DeveloperTools::Find).
            problems += "The game needs a compiler to build, and " + built.diagnostics + "\n";
        }
        else if (!built.Succeeded())
        {
            problems += "The build failed:\n" + Truncated(built.diagnostics) + "\n";
        }
    }

    std::string sceneProblems = SceneProblems();
    if (!sceneProblems.empty())
    {
        problems += "scene.json has problems:\n" + sceneProblems;
    }
    return problems;
}

std::string ProjectTools::SceneProblems() const
{
    fs::path scenePath = fs::path(project.directory) / kSceneFile;
    std::error_code error;
    if (!fs::is_regular_file(scenePath, error))
    {
        return "";
    }

    SceneSpec scene;
    std::vector<std::string> problems;
    if (!SceneParser::TryParseJson(ReadWhole(scenePath), scene, &problems))
    {
        return "- It is not a scene the engine can read: it must be valid JSON with an \"entities\" array.\n";
    }

    std::string text;
    for (const std::string& problem : problems)
    {
        text += "- " + problem + "\n";
    }

    std::set<std::string> registered = RegisteredBehaviourNames(fs::path(project.directory) / kSourceDirectory);
    std::set<std::string> seenNames;
    for (const EntitySpec& entity : scene.entities)
    {
        if (!seenNames.insert(entity.name).second)
        {
            text += "- Two entities are named \"" + entity.name + "\"; every name must be unique.\n";
        }
        if (!entity.behaviourName.empty() && registered.count(entity.behaviourName) == 0)
        {
            text += "- \"" + entity.name + "\" runs the behaviour \"" + entity.behaviourName +
                    "\", and no file under src/ registers one by that name with GHOST_BEHAVIOUR(" +
                    entity.behaviourName + ").\n";
        }
        // A sprite is one of the shapes the engine draws or a picture of the
        // project's, by its name under assets/; one it does not have draws as
        // a plain square, which is not what was asked for.
        if (entity.spriteRenderer.has_value())
        {
            const std::string& sprite = entity.spriteRenderer->sprite;
            bool isShape = sprite.empty() || sprite == "square" || sprite == "circle" || sprite == "rounded" ||
                           sprite == "arc";
            if (!isShape && !fs::is_regular_file(fs::path(project.directory) / "assets" / sprite, error))
            {
                text += "- The SpriteRenderer of \"" + entity.name + "\" shows \"" + sprite +
                        "\", which is neither \"square\", \"circle\", \"rounded\" nor \"arc\" nor a file in the "
                        "project's assets; it would draw as a plain square.\n";
            }
        }
        // A sprite or a text is on one of two layers (game-ui.md D3); any
        // other name draws it among the world's, which is not what was asked.
        auto checkLayer = [&](const std::string& component, const std::string& layer)
        {
            if (layer != "world" && layer != "ui")
            {
                text += "- The " + component + " of \"" + entity.name + "\" names the layer \"" + layer +
                        "\", which is neither \"world\" nor \"ui\"; it would be drawn with the world's.\n";
            }
        };
        if (entity.spriteRenderer.has_value())
        {
            checkLayer("SpriteRenderer", entity.spriteRenderer->layer);
        }
        // A text's font is a file of the project's, by its name under
        // assets/; one it does not have draws in the engine's own face.
        if (entity.textRenderer.has_value())
        {
            checkLayer("TextRenderer", entity.textRenderer->layer);
            const std::string& font = entity.textRenderer->font;
            if (!font.empty() && !fs::is_regular_file(fs::path(project.directory) / "assets" / font, error))
            {
                text += "- The TextRenderer of \"" + entity.name + "\" names the font \"" + font +
                        "\", which is not a file in the project's assets; it would draw in the engine's own "
                        "face.\n";
            }
        }
        // A particle is no object, so a mesh of the object's own is none of
        // its: particles draw a file or a mesh the game shares.
        if (entity.particleSystem.has_value() && entity.particleSystem->mode == "mesh" &&
            entity.particleSystem->meshRenderer.mesh == GeneratedMeshName)
        {
            text += "- The ParticleSystem of \"" + entity.name + "\" draws the mesh \"" +
                    std::string(GeneratedMeshName) +
                    "\", which particles cannot: name a mesh file, or \"generated:\" and the name of a mesh the "
                    "game shares; as it is it draws nothing.\n";
        }
        // An Animator plays its MeshRenderer's clips: with none it has nothing
        // to play (skeletal-animation.md M3).
        if (entity.animator.has_value() && !entity.meshRenderer.has_value())
        {
            text += "- \"" + entity.name + "\" has an Animator and no MeshRenderer, so it has no clips to play; give "
                    "it a MeshRenderer whose mesh is a rigged .glb or .gltf.\n";
        }
        // A GroundLayer lies on its MeshRenderer's faces that look up
        // (ground-layer-component.md D3): with none it lies on nothing.
        if (entity.groundLayer.has_value() && !entity.meshRenderer.has_value())
        {
            text += "- \"" + entity.name + "\" has a GroundLayer and no MeshRenderer, so the layer lies on nothing; "
                    "give it a MeshRenderer, the ground the layer covers.\n";
        }
    }
    return text;
}

std::string ProjectTools::Play(const std::string& name, const json& input, bool& outIsError)
{
    if (!editor)
    {
        outIsError = true;
        return "There is no editor to play the game in.";
    }

    json events = json::array();
    std::string said;
    if (name == "press_keys")
    {
        std::vector<int> codes;
        if (input.is_object() && input.contains("keys") && input["keys"].is_array())
        {
            for (const json& key : input["keys"])
            {
                int code = key.is_string() ? KeyCode(key.get<std::string>()) : 0;
                if (code == 0)
                {
                    outIsError = true;
                    return "No key is named " + key.dump() + ". Keys: Left, Right, Up, Down, Space, Enter, Escape, "
                           "Tab, Shift, Control, Alt, A to Z, Digit0 to Digit9.";
                }
                codes.push_back(code);
            }
        }
        int steps = (input.is_object() && input.contains("steps") && input["steps"].is_number_integer())
                        ? input["steps"].get<int>()
                        : 1;
        if (codes.empty() || steps < 1 || steps > 600)
        {
            outIsError = true;
            return "press_keys needs one key or more, held 1 to 600 steps.";
        }
        for (int code : codes)
        {
            events.push_back(json{{"type", "key"}, {"key", code}, {"action", 1}});
        }
        events.push_back(json{{"type", "steps"}, {"count", steps}});
        for (int code : codes)
        {
            events.push_back(json{{"type", "key"}, {"key", code}, {"action", 0}});
        }
        events.push_back(json{{"type", "steps"}, {"count", 1}});
        said = "Held " + input["keys"].dump() + " for " + std::to_string(steps) + " step(s)";
    }
    else
    {
        double x = (input.is_object() && input.contains("x") && input["x"].is_number()) ? input["x"].get<double>() : -1.0;
        double y = (input.is_object() && input.contains("y") && input["y"].is_number()) ? input["y"].get<double>() : -1.0;
        if (x < 0.0 || x > 1.0 || y < 0.0 || y > 1.0)
        {
            outIsError = true;
            return "x and y are 0 to 1 across and down the Game view.";
        }
        std::string button = StringInput(input, "button");
        int buttonIndex = button == "right" ? 2 : (button == "middle" ? 1 : 0);
        // Over the point a frame before the press, as a hand is; the press and
        // the release a frame apart; then a step, for the behaviours.
        events.push_back(json{{"type", "mouse"}, {"x", x}, {"y", y}, {"action", 0}});
        events.push_back(json{{"type", "steps"}, {"count", 1}});
        events.push_back(json{{"type", "mouse"}, {"x", x}, {"y", y}, {"action", 1}, {"button", buttonIndex}});
        events.push_back(json{{"type", "mouse"}, {"x", x}, {"y", y}, {"action", 2}, {"button", buttonIndex}});
        events.push_back(json{{"type", "steps"}, {"count", 1}});
        said = "Clicked " + (button.empty() ? std::string("left") : button) + " at (" + std::to_string(x).substr(0, 5) +
               ", " + std::to_string(y).substr(0, 5) + ")";
    }

    json answer = editor("input", name, json{{"events", events}});
    if (!answer.value("ok", false))
    {
        outIsError = true;
        return answer.value("message", std::string("The editor could not play it."));
    }
    char seconds[32];
    std::snprintf(seconds, sizeof(seconds), "%.3f", answer.value("gameSeconds", 0.0));
    return said + "; " + (answer.value("heard", false) ? "the game heard it" : "the game is not running, so it heard nothing") +
           "; " + seconds + " s of game time passed.";
}

std::string ProjectTools::EditorCommands(const std::string& name, const json& input, bool& outIsError)
{
    if (!editor)
    {
        outIsError = true;
        return "There is no editor to ask.";
    }

    if (name == "editor_commands")
    {
        json listed = editor("commands", "", json::object());
        json offered = json::array();
        if (listed.contains("commands") && listed["commands"].is_array())
        {
            for (const json& command : listed["commands"])
            {
                std::string commandName = command.value("name", std::string());
                if (!IsOfferedCommand(commandName))
                {
                    continue;
                }
                json entry = {{"name", commandName},
                              {"description", command.value("description", std::string())},
                              {"inputSchema", command.contains("inputSchema") ? command["inputSchema"] : json::object()},
                              {"available", command.value("available", true)}};
                if (!command.value("available", true))
                {
                    entry["unavailableReason"] = command.value("unavailableReason", std::string());
                }
                offered.push_back(entry);
            }
        }
        return offered.dump();
    }

    std::string commandName = StringInput(input, "name");
    if (!IsOfferedCommand(commandName))
    {
        outIsError = true;
        return commandName == "build" ? "Use the build tool to build."
                                      : "The command " + commandName + " is the developer's, not yours to run.";
    }
    json args = (input.is_object() && input.contains("args") && input["args"].is_object()) ? input["args"]
                                                                                            : json::object();
    json answer = editor("editor-command", commandName, args);
    outIsError = !answer.value("ok", false);
    std::string text = answer.value("message", std::string());
    if (answer.contains("data") && answer["data"].is_object() && !answer["data"].empty())
    {
        text += "\n" + answer["data"].dump();
    }
    return text;
}

std::string ProjectTools::DriveEditor(const std::string& name, const json& input, bool& outIsError)
{
    if (!editor)
    {
        outIsError = true;
        return "There is no editor to drive.";
    }

    // The events the agent server takes, with frames between them where a
    // hand would leave them: BendGUI wants the pointer over a button a frame
    // before the press, and a key's press and release seen in frames of
    // their own.
    json events = json::array();
    auto frames = [&events](int count)
    {
        events.push_back(json{{"type", "frames"}, {"count", count}});
    };
    std::string said;
    if (name == "editor_click")
    {
        double x = (input.is_object() && input.contains("x") && input["x"].is_number()) ? input["x"].get<double>() : -1.0;
        double y = (input.is_object() && input.contains("y") && input["y"].is_number()) ? input["y"].get<double>() : -1.0;
        if (x < 0.0 || y < 0.0)
        {
            outIsError = true;
            return "x and y are window points, from the window's top left.";
        }
        std::string button = StringInput(input, "button");
        int buttonIndex = button == "right" ? 2 : (button == "middle" ? 1 : 0);
        events.push_back(json{{"type", "mouse"}, {"x", x}, {"y", y}, {"action", 0}});
        frames(1);
        events.push_back(json{{"type", "mouse"}, {"x", x}, {"y", y}, {"action", 1}, {"button", buttonIndex}});
        events.push_back(json{{"type", "mouse"}, {"x", x}, {"y", y}, {"action", 2}, {"button", buttonIndex}});
        frames(3);
        char point[64];
        std::snprintf(point, sizeof(point), "(%g, %g)", x, y);
        said = "Clicked " + (button.empty() ? std::string("left") : button) + " at " + point + ".";
    }
    else if (name == "editor_keys")
    {
        if (!input.is_object() || !input.contains("keys") || !input["keys"].is_array() || input["keys"].empty())
        {
            outIsError = true;
            return "editor_keys needs one key or chord or more.";
        }
        for (const json& chord : input["keys"])
        {
            std::vector<int> codes = chord.is_string() ? ChordCodes(chord.get<std::string>()) : std::vector<int>();
            if (codes.empty())
            {
                outIsError = true;
                return "No key or chord is named " + chord.dump() + ".";
            }
            for (int code : codes)
            {
                events.push_back(json{{"type", "key"}, {"key", code}, {"action", 1}});
            }
            frames(1);
            for (auto code = codes.rbegin(); code != codes.rend(); ++code)
            {
                events.push_back(json{{"type", "key"}, {"key", *code}, {"action", 0}});
            }
            frames(1);
        }
        frames(2);
        said = "Pressed " + input["keys"].dump() + ".";
    }
    else
    {
        std::string text = StringInput(input, "text");
        if (text.empty() || text.size() > 4000)
        {
            outIsError = true;
            return "editor_type takes 1 to 4000 characters.";
        }
        size_t index = 0;
        while (index < text.size())
        {
            // One character, all its bytes: /input's char takes the first.
            unsigned char lead = static_cast<unsigned char>(text[index]);
            size_t length = lead < 0x80 ? 1 : (lead < 0xE0 ? 2 : (lead < 0xF0 ? 3 : 4));
            events.push_back(json{{"type", "char"}, {"char", text.substr(index, length)}});
            index += length;
        }
        frames(2);
        said = "Typed " + std::to_string(text.size()) + " byte(s).";
    }

    json answer = editor("editor-input", name, json{{"events", events}});
    if (!answer.value("ok", false))
    {
        outIsError = true;
        return answer.value("message", std::string("The editor could not take it."));
    }
    return said;
}
