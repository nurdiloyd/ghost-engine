// The modelling pipeline's commands (modelling-pipeline.md M2): the pipeline in
// ghost-engine-source/tools/modelling/, run on the open project as its own
// command line runs it, so a command and `pipeline.py` cannot disagree. The
// pipeline is Python; the editor finds it and a Python 3 to run it with, runs
// it on a thread of its own (a status reads every file of an object, a second
// or more), and answers from there: CommandReply is the agent server's to wait
// on from any thread.

#include "Contexts/Editor/UI/Scenes/ProjectScene/EditorUIProjectScene.h"

#include "BendGUI.h"
#include "Contexts/Editor/UI/Theme.h"
#include "Contexts/Editor/UI/UIService.h"
#include "Infrastructure/Input.h"

#include "Contexts/Contexts.h"
#include "Contexts/Editor/Services/ProjectService.h"
#include "Contexts/Game/AssetService.h"
#include "Contexts/Game/GameHost.h"
#include "Contexts/Game/IGame.h"
#include "Contexts/Game/WorldConstants.h"
#include "Contexts/Services/CommandRegistry.h"
#include "Contexts/Services/LogService.h"
#include "Contexts/Services/WindowService.h"
#include "Infrastructure/Bridges/IGLBridge.h"
#include "Infrastructure/Constants.h"
#include "Infrastructure/Process.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace
{
    nlohmann::json Property(const std::string& type, const std::string& description)
    {
        return {{"type", type}, {"description", description}};
    }

    nlohmann::json Schema(const nlohmann::json& properties, const std::vector<std::string>& required = {})
    {
        nlohmann::json schema = {{"type", "object"}, {"properties", properties}};
        if (!required.empty())
        {
            schema["required"] = required;
        }
        return schema;
    }

    // A key's string of a reading, "" when it has none (defined with the
    // panel's helpers below).
    std::string StringOf(const nlohmann::json& object, const char* key);

    std::string EnvironmentValue(const char* name)
    {
        const char* value = std::getenv(name);
        return value == nullptr ? std::string() : std::string(value);
    }

    // The pipeline's folder: $GHOST_ENGINE's, for engine work in a worktree;
    // else the copy the build put in the bundle's Resources, in a development
    // editor as in the shipping one (the user's word, 2026-12-13: a fix to the
    // pipeline reaches an editor with its next build). Empty when none has
    // pipeline.py.
    std::filesystem::path ModellingFolder()
    {
        std::vector<std::filesystem::path> candidates;
        std::string engine = EnvironmentValue("GHOST_ENGINE");
        if (!engine.empty())
        {
            candidates.push_back(std::filesystem::path(engine) / "ghost-engine-source" / "tools" / "modelling");
        }
        std::filesystem::path resources = Constants::BundleResourcesPath();
        if (!resources.empty())
        {
            candidates.push_back(resources / "tools" / "modelling");
        }
        for (const std::filesystem::path& candidate : candidates)
        {
            std::error_code error;
            if (std::filesystem::is_regular_file(candidate / "pipeline.py", error))
            {
                return candidate;
            }
        }
        return {};
    }

    // A Python 3 with Pillow and numpy, the pipeline's: $GHOST_PYTHON, else
    // `python` and `py -3` on Windows (`python3` there may be the Store's
    // stand-in), `python3` and `python` elsewhere. Found once; a failure is
    // looked for again next time, so installing Pillow needs no restart.
    struct PythonFound
    {
        std::vector<std::string> program;
        std::string problem;
    };

    PythonFound FindPython()
    {
        static std::mutex lock;
        static PythonFound found;
        std::lock_guard<std::mutex> guard(lock);
        if (!found.program.empty())
        {
            return found;
        }
        std::vector<std::vector<std::string>> candidates;
        std::string chosen = EnvironmentValue("GHOST_PYTHON");
        if (!chosen.empty())
        {
            candidates.push_back({chosen});
        }
#if defined(_WIN32)
        candidates.push_back({"python"});
        candidates.push_back({"py", "-3"});
#else
        candidates.push_back({"python3"});
        candidates.push_back({"python"});
#endif
        std::string problems;
        for (const std::vector<std::string>& candidate : candidates)
        {
            Process::Command command;
            command.arguments = candidate;
            command.arguments.insert(command.arguments.end(),
                                     {"-I", "-c", "import sys, PIL, numpy; sys.exit(0 if sys.version_info[0] == 3 else 3)"});
            std::string output;
            int exitCode = -1;
            bool started = Process::RunCapture(command, output, exitCode);
            if (started && exitCode == 0)
            {
                found.program = candidate;
                found.problem.clear();
                return found;
            }
            problems += (problems.empty() ? "" : "; ") + candidate[0] +
                        (started ? (exitCode == 3 ? " is not Python 3" : " lacks Pillow or numpy (pip install pillow numpy)")
                                 : " was not found");
        }
        PythonFound missing;
        missing.problem = "No Python 3 with Pillow and numpy for the modelling pipeline: " + problems +
                          ". Set GHOST_PYTHON to one.";
        return missing;
    }

    struct PipelineAnswer
    {
        bool ran = false;
        int exitCode = -1;
        std::string output;
        // Why it could not run, or what it said when it refused (its exit 2).
        std::string problem;
        nlohmann::json json;
    };

    // `pipeline.py --project <project> [--node <node>] <arguments>`, to its
    // end, its answer read as JSON when it printed some. On the calling
    // thread. node "" is the project's first Modelling node (D18).
    PipelineAnswer RunPipeline(const std::string& projectDirectory, const std::string& node,
                               const std::vector<std::string>& arguments)
    {
        PipelineAnswer answer;
        std::filesystem::path folder = ModellingFolder();
        if (folder.empty())
        {
            answer.problem = "The modelling pipeline is not in this editor: no tools/modelling/pipeline.py in its "
                             "Resources or its engine checkout, nor at $GHOST_ENGINE.";
            return answer;
        }
        PythonFound python = FindPython();
        if (python.program.empty())
        {
            answer.problem = python.problem;
            return answer;
        }
        Process::Command command;
        command.arguments = python.program;
        command.arguments.insert(command.arguments.end(),
                                 {"-I", (folder / "pipeline.py").string(), "--project", projectDirectory});
        if (!node.empty())
        {
            command.arguments.insert(command.arguments.end(), {"--node", node});
        }
        command.arguments.insert(command.arguments.end(), arguments.begin(), arguments.end());
        command.workingDirectory = projectDirectory;
        // Its words are the user's, often Turkish: UTF-8 whatever the console's code page.
        command.environmentOverrides.push_back({"PYTHONIOENCODING", "utf-8"});
        command.readsStandardError = true;
        if (!Process::RunCapture(command, answer.output, answer.exitCode))
        {
            answer.problem = "The pipeline could not be started: " + Process::LastStartFailure();
            return answer;
        }
        answer.ran = true;
        if (answer.exitCode != 0)
        {
            std::string said = answer.output;
            while (!said.empty() && (said.back() == '\n' || said.back() == '\r'))
            {
                said.pop_back();
            }
            const std::string prefix = "pipeline: ";
            size_t at = said.rfind(prefix);
            answer.problem = at == std::string::npos ? said : said.substr(at + prefix.size());
            if (answer.problem.empty())
            {
                answer.problem = "The pipeline stopped with exit " + std::to_string(answer.exitCode) + ".";
            }
            return answer;
        }
        // Its JSON begins on the last line that opens with "{" (a status's spreads over many lines, an answer
        // after a run is one): what a tool printed before it is not.
        size_t start = std::string::npos;
        if (!answer.output.empty() && answer.output[0] == '{')
        {
            start = 0;
        }
        for (size_t at = answer.output.find("\n{"); at != std::string::npos; at = answer.output.find("\n{", at + 1))
        {
            start = at + 1;
        }
        if (start == std::string::npos)
        {
            answer.problem = "The pipeline printed no JSON.";
            return answer;
        }
        answer.json = nlohmann::json::parse(answer.output.substr(start), nullptr, false);
        if (answer.json.is_discarded())
        {
            answer.problem = "The pipeline's answer is not JSON.";
        }
        return answer;
    }

    // The open project's folder, read on the main thread, where the command
    // runs, before the pipeline goes to a thread of its own.
    std::string OpenProjectDirectory()
    {
        return Contexts::Get<ProjectService>()->ActiveProjectDirectory();
    }

    // The Modelling node a command runs the pipeline in (D18), main thread
    // only: the node the workspace shows, or the one a command was given,
    // for as long as that command's handler runs (PipelineNodeScope). Read
    // where the command starts its thread, which keeps a copy.
    std::string pipelineNode;

    struct PipelineNodeScope
    {
        std::string previous;

        explicit PipelineNodeScope(const std::string& node)
            : previous(pipelineNode)
        {
            pipelineNode = node;
        }

        ~PipelineNodeScope()
        {
            pipelineNode = previous;
        }
    };

    // An object being changed, by project, node and name.
    std::string ObjectKey(const std::string& projectDirectory, const std::string& node, const std::string& object)
    {
        return projectDirectory + "|" + node + "|" + object;
    }

    // The objects a command is changing now, project and name: a second
    // change of one while the first runs (a bake takes a minute) is refused,
    // as the app refuses it, rather than two writing its object.json at once.
    std::mutex busyLock;
    std::vector<std::string> busyObjects;

    bool TakeObject(const std::string& key)
    {
        std::lock_guard<std::mutex> guard(busyLock);
        if (std::find(busyObjects.begin(), busyObjects.end(), key) != busyObjects.end())
        {
            return false;
        }
        busyObjects.push_back(key);
        return true;
    }

    void ReleaseObject(const std::string& key)
    {
        std::lock_guard<std::mutex> guard(busyLock);
        busyObjects.erase(std::remove(busyObjects.begin(), busyObjects.end(), key), busyObjects.end());
    }

    // Runs the pipeline on a thread and answers `reply` from there with what
    // `answer` makes of its JSON. Nothing of the editor is touched on that
    // thread: the reply and the copies it was given. With `object`, the
    // command changes that object, and waits for no other change of it.
    void AnswerFromPipeline(CommandReply reply, std::string projectDirectory, std::vector<std::string> arguments,
                            std::function<void(const nlohmann::json&, CommandReply&)> answer,
                            const std::string& object = "")
    {
        std::string node = pipelineNode;
        std::string key = object.empty() ? std::string() : ObjectKey(projectDirectory, node, object);
        if (!key.empty() && !TakeObject(key))
        {
            reply.Fail(object + " is being changed by another modelling command: wait for its answer.");
            return;
        }
        std::thread([reply, projectDirectory, node, arguments, answer, key]() mutable
        {
            PipelineAnswer found = RunPipeline(projectDirectory, node, arguments);
            if (!key.empty())
            {
                ReleaseObject(key);
            }
            if (!found.problem.empty())
            {
                reply.Fail(found.problem, {{"exitCode", found.exitCode}});
                return;
            }
            answer(found.json, reply);
        }).detach();
    }

    // The node property every pipeline command takes (D18).
    nlohmann::json NodeProperty()
    {
        return Property("string", "The Modelling node the object is in (project-flow.md D18): one of the project's "
                                  "modelling.json \"nodes\", as get_state's flow names it after \"modelling:\", "
                                  "\"\" the project's first. Default: the node the Modelling workspace shows.");
    }

    // A node's id from the name the user gave it: lower-case letters and
    // digits, Turkish letters by their plain ones, anything else a hyphen
    // (project.NODE_ID); "models" when nothing is left.
    std::string NodeIdFrom(const std::string& name)
    {
        static const std::vector<std::pair<std::string, char>> letters = {
            {"\xC3\xA7", 'c'}, {"\xC3\x87", 'c'}, {"\xC4\x9F", 'g'}, {"\xC4\x9E", 'g'}, {"\xC4\xB1", 'i'},
            {"\xC4\xB0", 'i'}, {"\xC3\xB6", 'o'}, {"\xC3\x96", 'o'}, {"\xC5\x9F", 's'}, {"\xC5\x9E", 's'},
            {"\xC3\xBC", 'u'}, {"\xC3\x9C", 'u'}};
        std::string id;
        size_t at = 0;
        while (at < name.size())
        {
            char found = 0;
            size_t length = 1;
            for (const std::pair<std::string, char>& letter : letters)
            {
                if (name.compare(at, letter.first.size(), letter.first) == 0)
                {
                    found = letter.second;
                    length = letter.first.size();
                    break;
                }
            }
            unsigned char character = (unsigned char)name[at];
            if (found == 0 && character < 0x80 && std::isalnum(character))
            {
                found = (char)std::tolower(character);
            }
            if (found == 0 && character >= 0x80)
            {
                // A letter of another script: the rest of its bytes go with it.
                while (at + length < name.size() && ((unsigned char)name[at + length] & 0xC0) == 0x80)
                {
                    length++;
                }
            }
            if (found != 0)
            {
                id += found;
            }
            else if (!id.empty() && id.back() != '-')
            {
                id += '-';
            }
            at += length;
        }
        while (!id.empty() && id.back() == '-')
        {
            id.pop_back();
        }
        if (id.size() > 32)
        {
            id.resize(32);
        }
        return id.empty() ? std::string("models") : id;
    }

    // The pipeline's steps, in order (core.STEPS), for the commands' schemas.
    const std::vector<std::string> ModelSteps = {"brief", "ideas",   "look", "split",  "sheet", "closeups",
                                                 "breakdown", "build", "measure", "bake", "review", "place"};

    nlohmann::json StepProperty(const std::string& description)
    {
        return {{"type", "string"}, {"enum", ModelSteps}, {"description", description}};
    }

    // show_modelling_panel's step (project-flow.md M6 b): a step opens its
    // card, "" shuts it (M6 c).
    nlohmann::json ShownStepProperty()
    {
        nlohmann::json property = StepProperty("A step of the chosen object to open in its card beside its node "
                                               "(breakdown's beside the build's node, or its box while the graph is "
                                               "shown); \"\" shuts the card.");
        property["enum"].push_back("");
        return property;
    }

    // How the review's sheet and model are shown (the browser app's wipe).
    nlohmann::json ReviewModeProperty()
    {
        nlohmann::json property = Property("string", "How the review shows the sheet and the model: wiped at a line, "
                                                     "the model blended over the sheet, or either alone.");
        property["enum"] = {"wipe", "blend", "sheet", "model"};
        return property;
    }

    nlohmann::json WipeProperty()
    {
        nlohmann::json property = Property("number", "Where the review's wipe line stands across it, 0 to 1, or how "
                                                     "much of the model a blend shows.");
        property["minimum"] = 0.0;
        property["maximum"] = 1.0;
        return property;
    }

    std::string Trimmed(const std::string& text)
    {
        size_t first = text.find_first_not_of(" \t\r\n");
        if (first == std::string::npos)
        {
            return "";
        }
        size_t last = text.find_last_not_of(" \t\r\n");
        return text.substr(first, last - first + 1);
    }

    std::string NextSaid(const nlohmann::json& json)
    {
        return json.contains("next") && json["next"].is_string() ? "next: " + json["next"].get<std::string>()
                                                                  : "every step has passed";
    }

    std::string NumberArgument(double value)
    {
        char written[32];
        std::snprintf(written, sizeof(written), "%.4f", value);
        return written;
    }

    // THE PRESSES (modelling-pipeline M4 c): what approve_model_step,
    // note_model_step, run_model_step, new_model and new_model_part do, and
    // the panel's buttons with them, each answering `reply` from a thread.

    // via "editor" keeps the user's words told in chat; "panel" is their press,
    // words theirs to add or not.
    void ApproveModelStep(CommandReply reply, const std::string& object, const std::string& step,
                          const std::string& words, const std::string& choice, const std::string& via)
    {
        std::vector<std::string> arguments = {"approve", object, step, "--via", via, "--json"};
        if (!words.empty())
        {
            arguments.push_back("--words=" + words);
        }
        if (!choice.empty())
        {
            arguments.push_back("--choice=" + choice);
        }
        AnswerFromPipeline(reply, OpenProjectDirectory(), arguments,
                           [object, step, words, choice](const nlohmann::json& json, CommandReply& answering)
        {
            std::string on = words.empty() ? std::string(" on the user's press") : " on \"" + words + "\"";
            std::string chosen = choice.empty()   ? ""
                                 : step == "split" ? (choice == "parts" ? ", a set of its parts," : ", one model,")
                                                   : ", " + choice + " picked,";
            answering.Succeed("Passed " + object + "'s " + step + chosen + on + "; " + NextSaid(json) + ".", json);
        }, object);
    }

    void NoteModelStep(CommandReply reply, const std::string& object, const std::string& step, const std::string& note)
    {
        std::vector<std::string> arguments = {"reject", object, step, "--note=" + note, "--json"};
        AnswerFromPipeline(reply, OpenProjectDirectory(), arguments,
                           [object, step](const nlohmann::json& json, CommandReply& answering)
        {
            answering.Succeed("Noted on " + object + "'s " + step + "; it is to mend until it passes again.", json);
        }, object);
    }

    void RunModelStep(CommandReply reply, const std::string& object, const std::string& step, bool spend)
    {
        std::vector<std::string> arguments = {"run", object, step, "--json"};
        if (spend)
        {
            arguments.push_back("--spend");
        }
        AnswerFromPipeline(reply, OpenProjectDirectory(), arguments,
                           [object, step](const nlohmann::json& json, CommandReply& answering)
        {
            std::string condition = json.value("condition", std::string());
            if (condition == "passed")
            {
                answering.Succeed(object + "'s " + step + " ran and passed on its numbers; " + NextSaid(json) + ".",
                                  json);
            }
            else if (condition == "pending")
            {
                answering.Succeed(object + "'s " + step + " ran; it waits for the user's word.", json);
            }
            else
            {
                answering.Fail(object + "'s " + step + " is " + condition + ": " + json.value("why", std::string()),
                               json);
            }
        }, object);
    }

    void SizeArguments(std::vector<std::string>& arguments, const std::vector<double>& size)
    {
        arguments.push_back("--size");
        for (double value : size)
        {
            arguments.push_back(NumberArgument(value));
        }
    }

    // A new object in the open project, as the app's + New object made one
    // (spaces.MakeObject): refused when the project has one of the name.
    // Its kind (Sands' G88 b) a prop unless said: a vehicle's model is
    // named and placed as the game's rig takes it.
    void MakeModel(CommandReply reply, const std::string& object, const std::string& title,
                   const std::vector<double>& size, int budget, const std::string& kind = "prop")
    {
        std::vector<std::string> arguments = {"new", object, "--title=" + title, "--kind=" + kind};
        SizeArguments(arguments, size);
        arguments.insert(arguments.end(), {"--budget", std::to_string(budget), "--panel", "--json"});
        AnswerFromPipeline(reply, OpenProjectDirectory(), arguments,
                           [object](const nlohmann::json& json, CommandReply& answering)
        {
            answering.Succeed("Made " + object + "; its brief comes next, written with the user.", json);
        }, object);
    }

    // A part of a set, its box in the set's look's pixels, made beside it
    // (spaces.MakePart).
    void MakeModelPart(CommandReply reply, const std::string& set, const std::string& object, const std::string& title,
                       const std::vector<double>& cut, const std::vector<double>& size, int budget)
    {
        std::vector<std::string> arguments = {"part", set, object, "--title=" + title, "--cut"};
        for (double value : cut)
        {
            arguments.push_back(NumberArgument(value));
        }
        SizeArguments(arguments, size);
        arguments.insert(arguments.end(), {"--budget", std::to_string(budget), "--panel", "--json"});
        AnswerFromPipeline(reply, OpenProjectDirectory(), arguments,
                           [object, set](const nlohmann::json& json, CommandReply& answering)
        {
            answering.Succeed("Made " + object + ", a part of " + set + ", its look cut from the set's; its sheet "
                              "comes next.",
                              json);
        }, object);
    }

    // [n] numbers from an argument the schema said is an array: empty when
    // they are not that many numbers.
    std::vector<double> Numbers(const nlohmann::json& value, size_t count)
    {
        std::vector<double> numbers;
        if (!value.is_array() || value.size() != count)
        {
            return numbers;
        }
        for (const nlohmann::json& item : value)
        {
            if (!item.is_number())
            {
                return {};
            }
            numbers.push_back(item.get<double>());
        }
        return numbers;
    }

    // A model's file in the project, "assets/models/prop-toolbox.glb", as a
    // MeshRenderer names it, "models/prop-toolbox.glb"; empty when the
    // project's models are not under assets/, where the game loads from.
    std::string MeshName(const std::string& assetFile)
    {
        const std::string assets = "assets/";
        if (assetFile.compare(0, assets.size(), assets) != 0)
        {
            return "";
        }
        return assetFile.substr(assets.size());
    }

    // A turn about up, in degrees, as the Transform's quaternion.
    nlohmann::json TurnAboutUp(double degrees)
    {
        double half = degrees * 3.14159265358979323846 / 360.0;
        return {{"x", 0.0}, {"y", std::sin(half)}, {"z", 0.0}, {"w", std::cos(half)}};
    }

    // A model's object: where it stands, what it draws and, with `body`, a
    // Collider of that shape of the model it draws (a Collider that names no
    // mesh takes its MeshRenderer's), on `bodyLayer`: met as it is drawn.
    nlohmann::json ModelComponents(double x, double y, double z, double turnDegrees, const std::string& mesh,
                                   const std::string& body = std::string(),
                                   const std::string& bodyLayer = std::string())
    {
        nlohmann::json components = nlohmann::json::array(
            {{{"type", "Transform"}, {"x", x}, {"y", y}, {"z", z}, {"rotation", TurnAboutUp(turnDegrees)}},
             {{"type", "MeshRenderer"}, {"mesh", mesh}, {"color", "#FFFFFF"}}});
        if (!body.empty())
        {
            nlohmann::json collider = {{"type", "Collider"}, {"shape", body}};
            if (!bodyLayer.empty())
            {
                collider["layer"] = bodyLayer;
            }
            components.push_back(collider);
        }
        return components;
    }

    // One part of a set, where its set's assembly puts it.
    struct PlacedPart
    {
        std::string name;
        std::string mesh;
        // In the set's sheet's axes (along, across, up, Blender's), metres.
        double along = 0.0;
        double across = 0.0;
        double up = 0.0;
        double turn = 0.0;
        // Whether it stands as a wall (pipeline.py wall), and its size
        // (long, deep, high), for the box made beside it.
        bool wall = false;
        std::vector<double> size;
    };

    // A set's part named for the scene after the set's own name: the part's
    // words past those it shares with the set's from the start
    // ("field_office_campus_archive" of "field_office_campus"), capitalised
    // ("Archive"); none past them (the set's namesake, "field_office"), none.
    std::string PartLabel(const std::string& part, const std::string& set)
    {
        std::size_t shared = 0;
        for (std::size_t index = 0; index <= part.size(); ++index)
        {
            bool partWordEnds = index == part.size() || part[index] == '_';
            bool setWordEnds = index == set.size() || (index < set.size() && set[index] == '_');
            if (partWordEnds && setWordEnds)
            {
                shared = index == part.size() ? index : index + 1;
            }
            if (index == part.size() || index == set.size() || part[index] != set[index])
            {
                break;
            }
        }
        std::string rest = part.substr(shared);
        std::string label;
        bool wordStart = true;
        for (char letter : rest)
        {
            if (letter == '_')
            {
                label += ' ';
                wordStart = true;
                continue;
            }
            label += wordStart ? static_cast<char>(std::toupper(static_cast<unsigned char>(letter))) : letter;
            wordStart = false;
        }
        return label;
    }

    // The box a model stands as when it is a wall (pipeline.py wall): its
    // size (long, deep, high, the sheet's axes) about its middle, its foot
    // at y, turned with it; a box Collider's half extents are its scale.
    nlohmann::json WallComponents(double x, double y, double z, double turnDegrees, const std::vector<double>& size,
                                  const std::string& layer)
    {
        nlohmann::json collider = {{"type", "Collider"}, {"shape", "box"}};
        if (!layer.empty())
        {
            collider["layer"] = layer;
        }
        return nlohmann::json::array(
            {{{"type", "Transform"},
              {"x", x},
              {"y", y + size[2] / 2.0},
              {"z", z},
              {"rotation", TurnAboutUp(turnDegrees)},
              {"scaleX", size[0] / 2.0},
              {"scaleY", size[2] / 2.0},
              {"scaleZ", size[1] / 2.0}},
             collider});
    }

    std::vector<double> SizeOf(const nlohmann::json& summary)
    {
        std::vector<double> size;
        for (const nlohmann::json& value : summary.value("size", nlohmann::json::array()))
        {
            size.push_back(value.is_number() ? value.get<double>() : 0.0);
        }
        return size.size() == 3 ? size : std::vector<double>{};
    }

    // A part's places in its set's assembly: one ({"at", "turn"}) or, for a
    // part that stands more than once (core.Object.Places), a list of them.
    std::vector<nlohmann::json> PlacesOf(const nlohmann::json& entry)
    {
        if (entry.is_array())
        {
            return entry.get<std::vector<nlohmann::json>>();
        }
        return entry.is_object() ? std::vector<nlohmann::json>{entry} : std::vector<nlohmann::json>{};
    }

    void ReadPlace(const nlohmann::json& place, PlacedPart& outPart)
    {
        outPart.along = place["at"][0].get<double>();
        outPart.across = place["at"][1].get<double>();
        outPart.up = place["at"][2].get<double>();
        outPart.turn = place.value("turn", 0.0);
    }

    // Runs the command on the main thread, now, as a front end would, and
    // hands back its reply: create_object and get_object, whose work is the
    // editor's own (one undo step, saved at once).
    CommandReply RunHere(const std::string& name, const nlohmann::json& arguments)
    {
        CommandRegistry::Run run = Contexts::Get<CommandRegistry>()->Execute(name, arguments, "place_model");
        if (run.outcome != CommandRegistry::Run::Outcome::Ran)
        {
            CommandReply refused;
            refused.Fail(name + " refused its arguments: " + run.problem);
            return refused;
        }
        return run.reply;
    }

    // The objects view_model shows now, the set's holder before its parts:
    // what its next call, or one with shown false, takes away. Main thread.
    std::vector<std::string> shownModels;

    void HideShownModels(IGame& game)
    {
        // Children first, though a holder takes its parts with it: a part
        // already gone is not an error.
        for (std::vector<std::string>::reverse_iterator name = shownModels.rbegin(); name != shownModels.rend(); ++name)
        {
            game.HideObject(*name);
        }
        shownModels.clear();
    }

    // The baked model the object's bake step wrote, from its status: the
    // file in the project, or empty with why.
    std::filesystem::path BakedModel(const std::string& projectDirectory, const std::string& object,
                                     const nlohmann::json& status, std::string& outProblem)
    {
        for (const nlohmann::json& step : status.value("steps", nlohmann::json::array()))
        {
            if (step.value("step", std::string()) != "bake")
            {
                continue;
            }
            std::string condition = step.value("condition", std::string());
            if (condition == "absent")
            {
                outProblem = object + " is not baked yet: run its bake step first.";
                return {};
            }
            for (const nlohmann::json& output : step.value("outputs", nlohmann::json::array()))
            {
                std::string file = output.get<std::string>();
                if (file.size() > 4 && file.compare(file.size() - 4, 4, ".glb") == 0)
                {
                    std::filesystem::path model = std::filesystem::path(projectDirectory) / file;
                    std::error_code error;
                    if (std::filesystem::is_regular_file(model, error))
                    {
                        return model;
                    }
                    outProblem = object + "'s baked model is not where its bake wrote it: " + file + ".";
                    return {};
                }
            }
        }
        outProblem = object + "'s bake wrote no model: run its bake step first.";
        return {};
    }

    // One model view_model shows: its baked file, the name it is shown by,
    // and, for a set's part, where its set's assembly puts it.
    struct ShownModel
    {
        std::string name;
        std::string asset;
        std::filesystem::path baked;
        PlacedPart place;
    };
}

// The model stage's scene (modelling-pipeline.md M5, D8): a grey floor
// under a plain sun and sky, nothing of a project's, in the editor's own
// folder beside the models it shows. Written when it is not as here, so
// a stage made by an older editor is made again. Its folder, or empty
// with why.
std::string EditorUIProjectScene::WriteModelStage(std::string& outProblem)
{
    nlohmann::ordered_json floor = {
        {"name", "Floor"},
        {"components",
         nlohmann::ordered_json::array(
             {{{"type", "Transform"}, {"x", 0.0}, {"y", -0.05}, {"z", 0.0}, {"scaleX", 400.0}, {"scaleY", 0.1},
               {"scaleZ", 400.0}},
              {{"type", "MeshRenderer"}, {"mesh", "cube.obj"}, {"color", "#8F8E8A"}, {"roughness", 1.0}}})}};
    nlohmann::ordered_json scene = {
        {"version", 3},
        {"entities", nlohmann::ordered_json::array({floor})},
        {"environment",
         {{"sunDirection", {{"x", 0.45}, {"y", 1.0}, {"z", 0.65}}},
          {"sunIntensity", 1.0},
          {"skyColor", "#B9BDC1"},
          {"bounceColor", "#8F8E8A"}}}};
    std::string text = scene.dump(2) + "\n";

    std::filesystem::path directory = std::filesystem::path(Constants::ModelViewDir()) / "stage";
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    std::filesystem::path file = directory / "scene.json";
    std::ifstream existing(file, std::ios::binary);
    std::stringstream was;
    was << existing.rdbuf();
    existing.close();
    if (was.str() != text)
    {
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        out << text;
        if (!out.good())
        {
            outProblem = "The model stage's scene could not be written: " + file.string() + ".";
            return std::string();
        }
    }
    return directory.string();
}

void EditorUIProjectScene::RegisterModellingCommands(const AddCommand& plainAdd)
{
    // Every pipeline command runs in a Modelling node (D18): the one given,
    // else the one the workspace shows.
    AddCommand add = [this, &plainAdd](const CommandSpec& spec, CommandRegistry::Handler handler,
                                       CommandRegistry::Availability availability)
    {
        CommandSpec inNode = spec;
        inNode.inputSchema["properties"]["node"] = NodeProperty();
        plainAdd(inNode, [this, handler](const nlohmann::json& args, CommandReply reply)
        {
            PipelineNodeScope scope(args.contains("node") && args["node"].is_string() ? args["node"].get<std::string>()
                                                                                      : modelling.node);
            handler(args, reply);
        }, availability);
    };

    CommandSpec newModellingNode;
    newModellingNode.name = "new_modelling_node";
    newModellingNode.description =
        "Make a new Modelling node in the open project (project-flow.md D18), as the project's map's + Modelling "
        "does: a modelling of its own beside the others, its objects, images, drafts and concepts in "
        "modelling/<id>/ of the project, written into its modelling.json's \"nodes\" (made when it has none) by "
        "pipeline.py new-node; its models go to the project's models folder with every node's, and its style and "
        "palette are the project's until its entry says its own. It stands on the map with an edge into the Game. "
        "Its id follows its name (lower-case letters, digits and hyphens) unless given. open true opens its "
        "workspace once made.";
    newModellingNode.category = "project";
    newModellingNode.inputSchema =
        Schema({{"name", Property("string", "Its name, as the map shows it: \"Vehicles\".")},
                {"id", Property("string", "Its id and folder's name: lower-case letters, digits and hyphens. "
                                          "Default: from its name.")},
                {"open", Property("boolean", "Open its workspace once made. Default false.")}},
               {"name"});
    plainAdd(newModellingNode, [this](const nlohmann::json& args, CommandReply reply)
    {
        std::string name = Trimmed(args["name"].get<std::string>());
        if (name.empty())
        {
            reply.Fail("A Modelling node has a name: name is empty.");
            return;
        }
        std::string id = args.contains("id") ? args["id"].get<std::string>() : NodeIdFrom(name);
        if (!args.contains("id"))
        {
            // A name made twice is a second node, not a refusal.
            std::string base = id;
            int tried = 2;
            while (IsFlowNode("modelling:" + id) || id == "objects" || id == "images" || id == "drafts" ||
                   id == "concepts" || id == "kit")
            {
                id = base + "-" + std::to_string(tried);
                tried++;
            }
        }
        std::string projectDirectory = OpenProjectDirectory();
        if (projectDirectory.empty())
        {
            reply.Fail("No project is open.");
            return;
        }
        bool opens = args.value("open", false);
        flow.isMakingModelling = true;
        std::shared_ptr<MainThreadWork> handBack = mainThreadWork;
        std::thread([this, reply, projectDirectory, id, name, opens, handBack]() mutable
        {
            PipelineAnswer made = RunPipeline(projectDirectory, "", {"new-node", id, "--name=" + name, "--json"});
            std::lock_guard<std::mutex> guard(handBack->lock);
            handBack->waiting.push_back([this, reply, made, id, name, opens]() mutable
            {
                // The map reads its nodes again at once.
                flow.isMakingModelling = false;
                flow.assetsReadAt = std::chrono::steady_clock::time_point();
                if (!made.problem.empty())
                {
                    flow.modellingNameProblem = made.problem;
                    reply.Fail(made.problem, {{"id", id}});
                    return;
                }
                flow.isNamingModelling = false;
                flow.modellingName.clear();
                flow.modellingNameProblem.clear();
                if (opens)
                {
                    ShowModellingNode(id);
                    flow.workspace = "modelling";
                    flow.isShown = false;
                    flow.overlay.clear();
                    flow.card.clear();
                    SetModellingPanelShown(true);
                }
                reply.Succeed("Made the Modelling node " + name + " (modelling:" + id + "): its objects in " +
                                  made.json.value("folders", nlohmann::json::object()).value("objects", std::string()) +
                                  (opens ? ", its workspace open." : "; it stands on the map in a moment."),
                              made.json);
            });
            WindowService::WakeMainLoop();
        }).detach();
    }, []()
    {
        return Contexts::Get<ProjectService>()->ActiveProjectDirectory().empty() ? std::string("No project is open.")
                                                                                : std::string();
    });

    CommandSpec listModels;
    listModels.name = "list_models";
    listModels.description =
        "List the open project's objects in the modelling pipeline (modelling-pipeline.md), as `pipeline.py list` "
        "does: each one's name, title, the set it is a part of or its parts, its model's asset name, its next step "
        "and every step's condition (passed, pending, stale, absent, failed, rejected). Changes nothing. Needs "
        "Python 3 with Pillow and numpy; says so when there is none.";
    listModels.category = "project";
    listModels.readsOnly = true;
    listModels.inputSchema = Schema(nlohmann::json::object());
    add(listModels, [](const nlohmann::json&, CommandReply reply)
    {
        AnswerFromPipeline(reply, OpenProjectDirectory(), {"list", "--json"},
                           [](const nlohmann::json& json, CommandReply& answering)
        {
            nlohmann::json objects = json.value("objects", nlohmann::json::array());
            std::string names;
            for (const nlohmann::json& object : objects)
            {
                names += (names.empty() ? "" : ", ") + object.value("name", std::string());
            }
            std::string node = json.value("node", std::string());
            answering.Succeed(std::to_string(objects.size()) + " object" + (objects.size() == 1 ? "" : "s") +
                                  " in the modelling pipeline" + (node.empty() ? "" : "'s node " + node) +
                                  (names.empty() ? "." : ": " + names + "."),
                              {{"project", json.value("project", std::string())}, {"node", node}, {"objects", objects}});
        });
    }, nullptr);

    CommandSpec getModel;
    getModel.name = "get_model";
    getModel.description =
        "Read one object of the open project's modelling pipeline, as `pipeline.py status <name> --json` does: its "
        "size, budget and texture, its set or parts and their places, and each step with its condition, why, how it "
        "passed (the user's words, the date), its numbers, its open notes and its outputs. Changes nothing.";
    getModel.category = "project";
    getModel.readsOnly = true;
    getModel.inputSchema = Schema({{"object", Property("string", "The object's name, as list_models names it.")}},
                                  {"object"});
    add(getModel, [](const nlohmann::json& args, CommandReply reply)
    {
        std::string object = args["object"].get<std::string>();
        AnswerFromPipeline(reply, OpenProjectDirectory(), {"status", object, "--json"},
                           [object](const nlohmann::json& json, CommandReply& answering)
        {
            answering.Succeed(object + ": next " + (json["next"].is_null() ? std::string("nothing, every step has passed")
                                                                          : json["next"].get<std::string>()) + ".",
                              json);
        });
    }, nullptr);

    CommandSpec approveModelStep;
    approveModelStep.name = "approve_model_step";
    approveModelStep.description =
        "Pass a step of an object in the modelling pipeline on the user's word, as `pipeline.py approve` does: only "
        "a step the user passes (brief, ideas, split, sheet, closeups, breakdown, review, place), only once every step "
        "before it has passed, and only with the user's own words for this very step, kept as they said them with "
        "the date (never an agent's own judgement: the user says yes, the command records it). The ideas pass on "
        "the idea the user picked (choice); the split on the user's choice of one model (one) or a set of the parts "
        "cut from its look (parts), each part made first by new_model_part. Answers the step's row and the object's next step; the pipeline's refusal "
        "in its own words.";
    approveModelStep.category = "project";
    approveModelStep.inputSchema = Schema(
        {{"object", Property("string", "The object's name, as list_models names it.")},
         {"step", StepProperty("The step the user passes.")},
         {"words", Property("string", "The user's own words for this step, as they said them (\"onaylıyorum\").")},
         {"choice", Property("string", "For the ideas: the idea the user picked, idea-NN. For the split: one (one "
                                       "model) or parts (a set of the parts cut from its look).")}},
        {"object", "step", "words"});
    add(approveModelStep, [](const nlohmann::json& args, CommandReply reply)
    {
        std::string object = args["object"].get<std::string>();
        std::string step = args["step"].get<std::string>();
        std::string words = Trimmed(args["words"].get<std::string>());
        if (words.empty())
        {
            reply.Fail("An approval keeps the user's own words: words is empty.");
            return;
        }
        ApproveModelStep(reply, object, step, words, args.value("choice", std::string()), "editor");
    }, nullptr);

    CommandSpec noteModelStep;
    noteModelStep.name = "note_model_step";
    noteModelStep.description =
        "Leave what to mend on a step of an object in the modelling pipeline, as `pipeline.py reject` and the app's "
        "Fix with a note do: the step is to mend, its note open until it passes again. The user's note, in their "
        "words. Answers the step's row with its open notes.";
    noteModelStep.category = "project";
    noteModelStep.inputSchema = Schema(
        {{"object", Property("string", "The object's name, as list_models names it.")},
         {"step", StepProperty("The step to mend.")},
         {"note", Property("string", "What to mend, in the user's words.")}},
        {"object", "step", "note"});
    add(noteModelStep, [](const nlohmann::json& args, CommandReply reply)
    {
        std::string object = args["object"].get<std::string>();
        std::string step = args["step"].get<std::string>();
        std::string note = Trimmed(args["note"].get<std::string>());
        if (note.empty())
        {
            reply.Fail("A note says what to mend: note is empty.");
            return;
        }
        NoteModelStep(reply, object, step, note);
    }, nullptr);

    CommandSpec moveGraphNode;
    moveGraphNode.name = "move_graph_node";
    moveGraphNode.description =
        "Put a node of an object's build graph where it is to stand on the graph's map, as dragging its box does, "
        "several at once (places, as dragging chosen boxes together does: all of them, or none when one cannot "
        "be), or give it back to the layout (combined-modelling.md G6, G11). The place is kept beside the recipe, in the "
        "object's recipe-map.json, by `pipeline.py recipe <name> move`: it is no part of the build, and no node "
        "is made again for it. Answers every place kept.";
    moveGraphNode.category = "project";
    moveGraphNode.inputSchema = Schema(
        {{"object", Property("string", "The object, as list_models names it. Default: the one the workspace shows.")},
         {"graphNode", Property("string", "The node: a recipe node's id, or an inner node's (<group>/<inner>). "
                                          "A node of a set's open part's own recipe (<part's node>/<its node>) "
                                          "is the part's: its place is kept in the part's own recipe-map.json, "
                                          "and at is on the part's own map (get_state's box's own). "
                                          "Left out with auto, every node of the object's own is given back.")},
         {"at", Property("array", "[across, down]: where its box's corner stands, in the map's units, points at "
                                  "the boxes' own size from the laid-out graph's corner (get_state's "
                                  "layout.graph boxes tell each box's at). Taken to the nearest point of the "
                                  "map's grid, 16 units a cell.")},
         {"places", Property("object", "Several nodes at once: each node's id and its [across, down], as at is "
                                       "(taken to the grid). Not with graphNode, at or auto.")},
         {"auto", Property("boolean", "true: the node stands where the layout puts it again.")}});
    add(moveGraphNode, [this](const nlohmann::json& args, CommandReply reply)
    {
        std::string object = args.contains("object") && args["object"].is_string() ? args["object"].get<std::string>()
                                                                                    : modelling.chosenObject;
        if (object.empty())
        {
            reply.Fail("No object is chosen: name one (object).");
            return;
        }
        bool isAuto = args.contains("auto") && args["auto"].is_boolean() && args["auto"].get<bool>();
        bool hasPlace = args.contains("at");
        std::string graphNode = args.contains("graphNode") && args["graphNode"].is_string()
                                    ? args["graphNode"].get<std::string>()
                                    : std::string();
        bool hasPlaces = args.contains("places");
        if ((hasPlace ? 1 : 0) + (isAuto ? 1 : 0) + (hasPlaces ? 1 : 0) != 1 || (hasPlaces && !graphNode.empty()))
        {
            reply.Fail("A move is a node and where it stands (graphNode, at), several nodes and where each stands "
                       "(places), or auto true to give it back to the layout (with no graphNode, every node).");
            return;
        }
        // To the nearest point of the map's grid: no box stands off it.
        const float grid = ModellingPanel::GraphGrid;
        std::map<std::string, glm::vec2> places;
        nlohmann::json placesAsked = nlohmann::json::object();
        if (hasPlaces)
        {
            const nlohmann::json asked = args["places"].is_object() ? args["places"] : nlohmann::json::object();
            bool isRead = !asked.empty();
            for (auto entry = asked.begin(); entry != asked.end(); ++entry)
            {
                const nlohmann::json& at = entry.value();
                if (!at.is_array() || at.size() != 2 || !at[0].is_number() || !at[1].is_number())
                {
                    isRead = false;
                    break;
                }
                glm::vec2 onGrid(std::round(at[0].get<float>() / grid) * grid,
                                 std::round(at[1].get<float>() / grid) * grid);
                places[entry.key()] = onGrid;
                placesAsked[entry.key()] = {onGrid.x, onGrid.y};
            }
            if (!isRead)
            {
                reply.Fail("places is an object, each node's id and its [across, down], two numbers.");
                return;
            }
        }
        glm::vec2 place(0.0f);
        if (hasPlace)
        {
            const nlohmann::json& at = args["at"];
            if (graphNode.empty() || !at.is_array() || at.size() != 2 || !at[0].is_number() || !at[1].is_number())
            {
                reply.Fail("at is [across, down], two numbers, and graphNode the node that stands there.");
                return;
            }
            place = glm::vec2(std::round(at[0].get<float>() / grid) * grid, std::round(at[1].get<float>() / grid) * grid);
        }
        // The move is laid over the reading at once, when it is the graph
        // shown, and let go when the reading holds it or the write fails.
        std::shared_ptr<std::atomic<int>> outcome = std::make_shared<std::atomic<int>>(0);
        if (object == modelling.chosenObject)
        {
            ModellingPanel::GraphMove move;
            move.isAuto = isAuto;
            move.at = place;
            move.outcome = outcome;
            if (hasPlaces)
            {
                for (const auto& entry : places)
                {
                    move.at = entry.second;
                    modelling.graphMoves[entry.first] = move;
                }
            }
            else if (!graphNode.empty())
            {
                modelling.graphMoves[graphNode] = move;
            }
            else
            {
                // Every node the reading or a move here has put somewhere.
                std::vector<std::string> placed;
                const nlohmann::json rows =
                    modelling.hasGraph ? modelling.graph.value("nodes", nlohmann::json::array()) : nlohmann::json::array();
                for (const nlohmann::json& row : rows)
                {
                    if (row.contains("at") && row["at"].is_array())
                    {
                        placed.push_back(StringOf(row, "id"));
                    }
                    for (const nlohmann::json& plain : row.value("plain", nlohmann::json::array()))
                    {
                        if (plain.contains("at") && plain["at"].is_array())
                        {
                            placed.push_back(StringOf(plain, "id"));
                        }
                    }
                }
                for (const auto& entry : modelling.graphMoves)
                {
                    placed.push_back(entry.first);
                }
                for (const std::string& id : placed)
                {
                    modelling.graphMoves[id] = move;
                }
            }
        }
        // Whose map a node's place is kept in: the object's own, or, for a
        // node of a set's open part's own recipe (<part's node>/<its node>,
        // D38), that part's, under its own id there.
        auto ownerOf = [this, &object](const std::string& id, std::string& ownObject, std::string& ownId)
        {
            ownObject = object;
            ownId = id;
            size_t slash = id.find('/');
            if (slash == std::string::npos || object != modelling.chosenObject || !modelling.hasGraph)
            {
                return;
            }
            for (const nlohmann::json& row : modelling.graph.value("nodes", nlohmann::json::array()))
            {
                if (StringOf(row, "id") == id.substr(0, slash) && row.contains("part") && row["part"].is_object())
                {
                    ownObject = StringOf(row["part"], "object");
                    ownId = id.substr(slash + 1);
                }
            }
        };
        std::vector<std::vector<std::string>> calls;
        if (hasPlaces)
        {
            std::map<std::string, nlohmann::json> placesOf;
            for (auto entry = placesAsked.begin(); entry != placesAsked.end(); ++entry)
            {
                std::string ownObject;
                std::string ownId;
                ownerOf(entry.key(), ownObject, ownId);
                placesOf[ownObject][ownId] = entry.value();
            }
            for (const auto& entry : placesOf)
            {
                calls.push_back({"recipe", entry.first, "move", "--json", "--places", entry.second.dump()});
            }
        }
        else
        {
            std::vector<std::string> arguments = {"recipe", object, "move", "--json"};
            if (!graphNode.empty())
            {
                std::string ownId;
                ownerOf(graphNode, arguments[1], ownId);
                arguments.insert(arguments.end(), {"--id", ownId});
            }
            if (isAuto)
            {
                arguments.push_back("--auto");
            }
            else
            {
                arguments.insert(arguments.end(), {"--at", NumberArgument(place.x), NumberArgument(place.y)});
            }
            calls.push_back(arguments);
        }
        std::string projectDirectory = OpenProjectDirectory();
        std::string node = pipelineNode;
        size_t placesCount = places.size();
        std::thread([reply, projectDirectory, node, calls, outcome, object, graphNode, isAuto, placesCount]() mutable
        {
            // One at a time: each reads the map's file and writes it whole.
            static std::mutex writing;
            PipelineAnswer found;
            {
                std::lock_guard<std::mutex> one(writing);
                for (const std::vector<std::string>& arguments : calls)
                {
                    found = RunPipeline(projectDirectory, node, arguments);
                    if (!found.problem.empty())
                    {
                        break;
                    }
                }
            }
            outcome->store(found.problem.empty() ? 1 : 2);
            WindowService::WakeMainLoop();
            if (!found.problem.empty())
            {
                reply.Fail(found.problem, {{"exitCode", found.exitCode}});
                return;
            }
            if (placesCount > 0)
            {
                reply.Succeed(std::to_string(placesCount) + " of " + object + "'s nodes stand where they were put.",
                              found.json);
                return;
            }
            std::string what = graphNode.empty() ? std::string("Every node of ") + object + "'s graph"
                                                 : object + "'s " + graphNode;
            reply.Succeed(what + (isAuto ? " stands where the layout puts it." : " stands where it was put."),
                          found.json);
        }).detach();
    }, nullptr);

    CommandSpec runModelStep;
    runModelStep.name = "run_model_step";
    runModelStep.description =
        "Run a step of an object in the modelling pipeline, as `pipeline.py run` and the app's Run do: look, build, "
        "measure, bake, review and place cost nothing and pass on their numbers or wait for the user's word; ideas, "
        "sheet and closeups draw with a paid model and run only with spend true, which only the user's go-ahead for "
        "that drawing gives. Takes as long as the step does (a bake about a minute); answers the step's row: ok "
        "when it passed or waits for the user, not ok with why when its numbers failed or it could not run.";
    runModelStep.category = "project";
    runModelStep.inputSchema = Schema(
        {{"object", Property("string", "The object's name, as list_models names it.")},
         {"step", StepProperty("The step to run.")},
         {"spend", Property("boolean", "Let a drawing step draw, which costs money: only on the user's go-ahead.")}},
        {"object", "step"});
    add(runModelStep, [](const nlohmann::json& args, CommandReply reply)
    {
        RunModelStep(reply, args["object"].get<std::string>(), args["step"].get<std::string>(),
                     args.value("spend", false));
    }, nullptr);

    nlohmann::json sizeProperty = {{"type", "array"},
                                   {"description", "[long, deep, high], its real size in metres, each 0.01 to 50."}};
    CommandSpec newModel;
    newModel.name = "new_model";
    newModel.description =
        "Make a new object in the open project's modelling pipeline, as the modelling panel's + New and the app's "
        "form do: its name (its folder, a-z, 0-9 and _, which no object of the project has), what it is, its real size "
        "and its triangle budget, and its kind (a prop unless said; a vehicle, a building, a hand tool or a "
        "character, whose brief's headings and ideas' style the project's modelling.json may give); its pictures' "
        "folder and its model follow its name and kind. It starts at its brief, written with the user. Answers its "
        "status.";
    newModel.category = "project";
    nlohmann::json objectBudget = Property("integer", "Its triangle budget, 200 to 20000. Default 3000.");
    objectBudget["minimum"] = 200;
    objectBudget["maximum"] = 20000;
    newModel.inputSchema = Schema({{"object", Property("string", "Its name: its folder's, a-z, 0-9 and _.")},
                                   {"title", Property("string", "What it is, \"the survey cone\".")},
                                   {"size", sizeProperty},
                                   {"budget", objectBudget},
                                   {"kind", {{"type", "string"},
                                             {"enum", {"prop", "vehicle", "building", "tool", "character"}},
                                             {"description", "What it is. Default prop."}}}},
                                  {"object", "title", "size"});
    add(newModel, [](const nlohmann::json& args, CommandReply reply)
    {
        std::vector<double> size = Numbers(args["size"], 3);
        if (size.empty())
        {
            reply.Fail("size is [long, deep, high], three numbers in metres.");
            return;
        }
        MakeModel(reply, args["object"].get<std::string>(), Trimmed(args["title"].get<std::string>()), size,
                  args.value("budget", 3000), args.value("kind", std::string("prop")));
    }, nullptr);

    CommandSpec newModelPart;
    newModelPart.name = "new_model_part";
    newModelPart.description =
        "Make a part of a set in the modelling pipeline, as a box dragged over the set's look in the modelling panel "
        "does: a model of its own whose look is that box of the set's look (whose look step has passed), its brief "
        "and ideas the set's. Answers its status.";
    newModelPart.category = "project";
    nlohmann::json partBudget = Property("integer", "Its triangle budget, 200 to 40000. Default 3000.");
    partBudget["minimum"] = 200;
    partBudget["maximum"] = 40000;
    newModelPart.inputSchema =
        Schema({{"set", Property("string", "The set's name, as list_models names it.")},
                {"object", Property("string", "The part's name: its folder's, a-z, 0-9 and _.")},
                {"title", Property("string", "What it is, \"the office's roof\".")},
                {"cut", {{"type", "array"},
                         {"description", "[left, top, right, bottom], its box in the set's look, in its pixels."}}},
                {"size", sizeProperty},
                {"budget", partBudget}},
               {"set", "object", "title", "cut", "size"});
    add(newModelPart, [](const nlohmann::json& args, CommandReply reply)
    {
        std::vector<double> cut = Numbers(args["cut"], 4);
        std::vector<double> size = Numbers(args["size"], 3);
        if (cut.empty() || size.empty())
        {
            reply.Fail("cut is four numbers, left, top, right and bottom in the look's pixels; size three, in metres.");
            return;
        }
        MakeModelPart(reply, args["set"].get<std::string>(), args["object"].get<std::string>(),
                      Trimmed(args["title"].get<std::string>()), cut, size, args.value("budget", 3000));
    }, nullptr);

    CommandSpec placeModel;
    placeModel.name = "place_model";
    placeModel.description =
        "Put an object of the modelling pipeline into the open scene: its place step copies its baked model into "
        "the project's models (once its review has passed), then it is made as create_object makes an object, a "
        "MeshRenderer of the model, one undo step, saved at once, and selected; its place step then waits for the "
        "user's word, given once they have seen it. At position, or beside an object of the scene (past its side "
        "by the model's length), turned about up by turn degrees. A set is put as its parts, each its own model, "
        "children of one empty object, or with loose at the top of the scene each named after it, where the set's "
        "assembly puts them (each part's model must be placed already); its place step copies no model of one piece "
        "and waits for the user's word. parts true puts a set's parts without running its place step. A model "
        "marked a wall (pipeline.py wall) gets a box Collider of its size beside it, \"<its object> Wall\". With "
        "body (its kind's place.body: mesh or convexHull) each model put carries a Collider of its own shape on "
        "layer, so it is met as it is drawn, and a wall's box goes on wallLayer, which a game may keep for what "
        "its own rules read and nothing meets. Answers the object as get_object reads it.";
    placeModel.category = "authoring";
    placeModel.inputSchema = Schema(
        {{"object", Property("string", "The pipeline's object, as list_models names it.")},
         {"name", Property("string", "The scene object's name; the pipeline's object's name when left out.")},
         {"position", {{"type", "array"}, {"description", "[x, y, z] in the world, where its foot goes."}}},
         {"beside", Property("string", "An object of the scene to put it beside, as list_objects names it, in "
                                       "place of position.")},
         {"turn", Property("number", "Degrees about up. Default 0.")},
         {"parts", Property("boolean", "For a set: its parts, each its own model, where its assembly puts them, "
                                       "without running its place step. A set is put as its parts either way.")},
         {"loose", Property("boolean", "For a set: its parts at the top of the scene, each named after it (\"<name> "
                                       "<Part>\"), turned and placed with it, not children of one object. Default: "
                                       "its kind's in the project's modelling.json (kinds.<kind>.place.loose), else "
                                       "false.")},
         {"layer", Property("string", "The collider layer of each model's own Collider (body) and, unless "
                                      "wallLayer says another, of the box each wall stands as. Default: its "
                                      "kind's in modelling.json (kinds.<kind>.place.layer), else the default "
                                      "layer.")},
         {"body", Property("string", "The shape of the Collider each model put carries of its own model: mesh "
                                     "(its triangles, still), convexHull, or empty for none. Default: its kind's "
                                     "in modelling.json (kinds.<kind>.place.body), else none.")},
         {"wallLayer", Property("string", "The collider layer of the box each wall stands as. Default: its kind's "
                                          "in modelling.json (kinds.<kind>.place.wallLayer), else layer.")}},
        {"object"});
    add(placeModel, [this](const nlohmann::json& args, CommandReply reply)
    {
        std::string object = args["object"].get<std::string>();
        std::string sceneName = args.value("name", object);
        double turn = args.value("turn", 0.0);
        bool apart = args.value("parts", false);
        // Unset: its kind's (modelling.json), read with its status.
        int looseSaid = args.contains("loose") ? (args["loose"].get<bool>() ? 1 : 0) : -1;
        std::string layerSaid = args.value("layer", std::string());
        bool layerGiven = args.contains("layer");
        std::string bodySaid = args.value("body", std::string());
        bool bodyGiven = args.contains("body");
        std::string wallLayerSaid = args.value("wallLayer", std::string());
        bool wallLayerGiven = args.contains("wallLayer");
        if (bodyGiven && !bodySaid.empty() && bodySaid != "mesh" && bodySaid != "convexHull")
        {
            reply.Fail("body is mesh, convexHull or empty.");
            return;
        }
        if (args.contains("position") && args.contains("beside"))
        {
            reply.Fail("Give position or beside, not both.");
            return;
        }
        nlohmann::json at = nlohmann::json::array({0.0, 0.0, 0.0});
        bool besideSomething = false;
        if (args.contains("position"))
        {
            const nlohmann::json& given = args["position"];
            if (!given.is_array() || given.size() != 3 || !given[0].is_number() || !given[1].is_number() ||
                !given[2].is_number())
            {
                reply.Fail("position is [x, y, z], three numbers.");
                return;
            }
            at = given;
        }
        else if (args.contains("beside"))
        {
            CommandReply found = RunHere("get_object", {{"object", args["beside"]}});
            if (!found.Succeeded())
            {
                reply.Fail("No object to put it beside: " + found.Message());
                return;
            }
            at = found.Data()["transform"]["position"];
            besideSomething = true;
        }

        std::string projectDirectory = OpenProjectDirectory();
        std::string node = pipelineNode;
        std::shared_ptr<MainThreadWork> handBack = mainThreadWork;
        std::string key = ObjectKey(projectDirectory, node, object);
        if (!TakeObject(key))
        {
            reply.Fail(object + " is being changed by another modelling command: wait for its answer.");
            return;
        }
        std::thread([reply, projectDirectory, node, object, sceneName, turn, apart, at, besideSomething, handBack,
                     key, looseSaid, layerSaid, layerGiven, bodySaid, bodyGiven, wallLayerSaid,
                     wallLayerGiven]() mutable
        {
            // On this thread: the pipeline's place step (or, for parts, their models found) and the object's
            // numbers; then the scene's objects are made on the main thread.
            PipelineAnswer status = RunPipeline(projectDirectory, node, {"status", object, "--json"});
            PipelineAnswer placed;
            std::vector<PlacedPart> parts;
            std::string mesh;
            std::string problem = status.problem;
            // A set is put as its parts (the user, 2026-12-06): its place
            // step runs, copying nothing of one piece, and its parts follow.
            bool isSet = problem.empty() && !status.json.value("parent", nlohmann::json()).is_string() &&
                         !status.json.value("parts", nlohmann::json::array()).empty();
            if (problem.empty() && !apart)
            {
                placed = RunPipeline(projectDirectory, node, {"run", object, "place", "--json"});
                problem = placed.problem;
                if (problem.empty() && placed.json.value("condition", std::string()) == "failed")
                {
                    problem = object + "'s place failed: " + placed.json.value("why", std::string());
                }
                if (problem.empty() && !isSet)
                {
                    nlohmann::json outputs = placed.json.value("outputs", nlohmann::json::array());
                    mesh = outputs.empty() ? "" : MeshName(outputs[0].get<std::string>());
                    if (mesh.empty())
                    {
                        problem = "The project's models are not under assets/, where the game loads them from.";
                    }
                }
            }
            if (problem.empty() && (apart || isSet))
            {
                nlohmann::json assembly = status.json.value("assembly", nlohmann::json::object());
                nlohmann::json names = status.json.value("parts", nlohmann::json::array());
                if (names.empty())
                {
                    problem = object + " is no set: it has no parts to put apart.";
                }
                PipelineAnswer listed = RunPipeline(projectDirectory, node, {"list", "--json"});
                if (problem.empty() && !listed.problem.empty())
                {
                    problem = listed.problem;
                }
                for (const nlohmann::json& name : names)
                {
                    if (!problem.empty())
                    {
                        break;
                    }
                    std::string part = name.get<std::string>();
                    if (!assembly.contains(part))
                    {
                        problem = part + " has no place in " + object + "'s assembly (pipeline.py assemble).";
                        break;
                    }
                    std::string asset;
                    bool partWall = false;
                    std::vector<double> partSize;
                    for (const nlohmann::json& listedObject : listed.json.value("objects", nlohmann::json::array()))
                    {
                        if (listedObject.value("name", std::string()) == part)
                        {
                            asset = listedObject.value("asset", std::string());
                            partWall = listedObject.value("wall", false);
                            partSize = SizeOf(listedObject);
                        }
                    }
                    std::filesystem::path model = std::filesystem::path(projectDirectory) / "assets" / "models" /
                                                  (asset + ".glb");
                    std::error_code error;
                    if (asset.empty() || !std::filesystem::is_regular_file(model, error))
                    {
                        problem = part + "'s model is not placed yet (assets/models/" + asset +
                                  ".glb): run its place step first.";
                        break;
                    }
                    // One object for each place: a part that stands twice is made twice, its names made free.
                    for (const nlohmann::json& place : PlacesOf(assembly[part]))
                    {
                        PlacedPart found;
                        found.name = part;
                        found.mesh = "models/" + asset + ".glb";
                        found.wall = partWall && !partSize.empty();
                        found.size = partSize;
                        ReadPlace(place, found);
                        parts.push_back(found);
                    }
                }
            }
            ReleaseObject(key);
            if (!problem.empty())
            {
                reply.Fail(problem);
                return;
            }
            double length = 0.0;
            if (status.json.contains("size") && status.json["size"].is_array() && !status.json["size"].empty())
            {
                length = status.json["size"][0].get<double>();
            }
            // How its kind is put in a scene (modelling.json's kinds.<kind>.place), under what the call said.
            nlohmann::json kindPlace = status.json.value("place", nlohmann::json::object());
            bool loose = looseSaid >= 0 ? looseSaid == 1 : kindPlace.value("loose", false);
            std::string layer = layerGiven ? layerSaid : kindPlace.value("layer", std::string());
            // Its own shape, and its wall's box apart from it (Sands' G87 m: a body is the model's triangles,
            // the box what the game's rules read).
            std::string body = bodyGiven ? bodySaid : kindPlace.value("body", std::string());
            std::string wallLayer = wallLayerGiven ? wallLayerSaid : kindPlace.value("wallLayer", layer);
            std::vector<double> ownSize = SizeOf(status.json);
            bool ownWall = status.json.value("wall", false) && !ownSize.empty();
            nlohmann::json step = placed.json;
            std::lock_guard<std::mutex> guard(handBack->lock);
            handBack->waiting.push_back([reply, object, sceneName, turn, at, besideSomething, length, mesh, parts,
                                         step, loose, layer, body, wallLayer, ownSize, ownWall]() mutable
            {
                double x = at[0].get<double>() + (besideSomething ? length + 0.5 : 0.0);
                double y = at[1].get<double>();
                double z = at[2].get<double>();
                if (parts.empty())
                {
                    CommandReply made = RunHere("create_object",
                                                {{"name", sceneName},
                                                 {"components", ModelComponents(x, y, z, turn, mesh, body, layer)}});
                    if (!made.Succeeded())
                    {
                        reply.Fail("Its model is in the project, but no object was made: " + made.Message(),
                                   {{"step", step}});
                        return;
                    }
                    nlohmann::json data = made.Data();
                    data["step"] = step;
                    std::string wallSaid;
                    if (ownWall)
                    {
                        CommandReply wall = RunHere("create_object",
                                                    {{"name", data.value("name", sceneName) + " Wall"},
                                                     {"components",
                                                      WallComponents(x, y, z, turn, ownSize, wallLayer)}});
                        if (!wall.Succeeded())
                        {
                            reply.Fail("Put " + object + " in the scene, but not its wall: " + wall.Message(), data);
                            return;
                        }
                        data["wall"] = wall.Data();
                        wallSaid = ", and its wall " + wall.Data().value("name", std::string());
                    }
                    reply.Succeed("Put " + object + " in the scene as " + data.value("name", sceneName) + " (" +
                                      mesh + ")" + wallSaid + "; its place step waits for the user's word once "
                                      "they have seen it.",
                                  data);
                    return;
                }
                if (loose)
                {
                    // At the top of the scene, each part named after the set and placed and turned with it: what
                    // a game that reads only the scene's roots takes as walls and sites (Sands' G88 c).
                    double angle = turn * 3.14159265358979323846 / 180.0;
                    double cosine = std::cos(angle);
                    double sine = std::sin(angle);
                    nlohmann::json madeParts = nlohmann::json::array();
                    nlohmann::json madeWalls = nlohmann::json::array();
                    for (const PlacedPart& part : parts)
                    {
                        // The part's place in the set's frame (glTF's: x along, y up, z the across turned back),
                        // turned about up as the Transform's quaternion turns it.
                        double localX = part.along;
                        double localZ = -part.across;
                        double partX = x + localX * cosine + localZ * sine;
                        double partZ = z - localX * sine + localZ * cosine;
                        double partY = y + part.up;
                        std::string partLabel = PartLabel(part.name, object);
                        std::string label = partLabel.empty() ? sceneName : sceneName + " " + partLabel;
                        CommandReply made = RunHere(
                            "create_object", {{"name", label},
                                              {"components", ModelComponents(partX, partY, partZ, turn + part.turn,
                                                                             part.mesh, body, layer)}});
                        if (!made.Succeeded())
                        {
                            reply.Fail("Of " + object + "'s parts, " + label + " was not made: " + made.Message(),
                                       {{"parts", madeParts}, {"walls", madeWalls}});
                            return;
                        }
                        madeParts.push_back(made.Data());
                        if (part.wall)
                        {
                            CommandReply wall = RunHere(
                                "create_object",
                                {{"name", made.Data().value("name", label) + " Wall"},
                                 {"components", WallComponents(partX, partY, partZ, turn + part.turn, part.size,
                                                               wallLayer)}});
                            if (!wall.Succeeded())
                            {
                                reply.Fail(label + " was made, but not its wall: " + wall.Message(),
                                           {{"parts", madeParts}, {"walls", madeWalls}});
                                return;
                            }
                            madeWalls.push_back(wall.Data());
                        }
                    }
                    reply.Succeed("Put " + object + " in the scene as its " + std::to_string(madeParts.size()) +
                                      " parts at the top of the scene, named after " + sceneName + ", where its "
                                      "assembly puts them" +
                                      (madeWalls.empty() ? std::string()
                                                         : ", and " + std::to_string(madeWalls.size()) + " walls") +
                                      ".",
                                  {{"parts", madeParts}, {"walls", madeWalls}});
                    return;
                }
                CommandReply holder = RunHere("create_object", {{"name", sceneName}, {"preset", "empty"},
                                                                {"position", nlohmann::json::array({x, y, z})}});
                if (!holder.Succeeded())
                {
                    reply.Fail("No object was made for the set: " + holder.Message());
                    return;
                }
                std::string holderName = holder.Data().value("name", sceneName);
                if (turn != 0.0)
                {
                    RunHere("set_transform", {{"object", holderName},
                                              {"eulerDegrees", nlohmann::json::array({0.0, turn, 0.0})}});
                }
                nlohmann::json madeParts = nlohmann::json::array();
                for (const PlacedPart& part : parts)
                {
                    // The assembly's axes are the sheet's, Blender's (along, across, up); the scene's are glTF's,
                    // as its exporter turns them: x along, y up, z the across turned back.
                    CommandReply made = RunHere(
                        "create_object",
                        {{"name", part.name}, {"parent", holderName},
                         {"components", ModelComponents(part.along, part.up, -part.across, part.turn, part.mesh,
                                                        body, layer)}});
                    if (!made.Succeeded())
                    {
                        reply.Fail("The set's object " + holderName + " was made, but " + part.name + " was not: " +
                                       made.Message(),
                                   {{"set", holderName}, {"parts", madeParts}});
                        return;
                    }
                    madeParts.push_back(made.Data());
                    if (part.wall)
                    {
                        RunHere("create_object",
                                {{"name", made.Data().value("name", part.name) + " Wall"}, {"parent", holderName},
                                 {"components", WallComponents(part.along, part.up, -part.across, part.turn,
                                                               part.size, wallLayer)}});
                    }
                }
                reply.Succeed("Put " + object + " in the scene as " + holderName + ", its " +
                                  std::to_string(madeParts.size()) + " parts where its assembly puts them.",
                              {{"set", holder.Data()}, {"parts", madeParts}});
            });
        }).detach();
    }, nullptr);

    CommandSpec viewModel;
    viewModel.name = "view_model";
    viewModel.description =
        "Show an object of the modelling pipeline to be looked at, never kept, on the model stage: a scene of the "
        "editor's own, a grey floor under a plain sun and sky, drawn in the Scene view in the game's place "
        "(modelling-pipeline.md D8), never in the game's world, so nothing is written into scene.json or the project, "
        "the game's objects, selection and Scene camera stay as they were, and no undo step is made. Its baked model "
        "(once its bake has run, before or after its review), at the stage's middle or at position, turned about "
        "up by turn degrees; a set with parts true shows its parts' bakes where its assembly puts them. model names "
        "a GLB file to show instead of the object's bake (the modelling panel's, from the open project's folder), "
        "with size its length, depth and height for the camera. The Scene camera is the "
        "stage's while it is shown, put to look at the model when frame is true. The model shown before is taken "
        "away first; shown false takes it and the stage away, the game's world and camera shown again, as closing "
        "the project does. beside is no longer used: the stage holds nothing else. Orbit it with set_editor_camera "
        "about the focus it answers.";
    viewModel.category = "project";
    viewModel.inputSchema = Schema(
        {{"object", Property("string", "The pipeline's object, as list_models names it; not needed with shown false.")},
         {"shown", Property("boolean", "False takes the shown model away. Default true.")},
         {"position", {{"type", "array"}, {"description", "[x, y, z] in the world, where its foot goes."}}},
         {"beside", Property("string", "No longer used: the model stage holds nothing to stand beside.")},
         {"turn", Property("number", "Degrees about up. Default 0.")},
         {"parts", Property("boolean", "For a set: its parts' bakes, where its assembly puts them.")},
         {"model", Property("string", "A .glb file to show in place of the object's bake, its full path.")},
         {"size", {{"type", "array"}, {"description", "With model: [length, depth, height] in metres."}}},
         {"frame", Property("boolean", "Put the Scene camera to look at it. Default true.")}});
    add(viewModel, [this](const nlohmann::json& args, CommandReply reply)
    {
        GameHost* gameHost = Contexts::Get<GameHost>();
        IGame* game = gameHost->ActiveGame();
        if (game == nullptr)
        {
            reply.Fail("No game is open.");
            return;
        }
        if (!args.value("shown", true))
        {
            size_t count = shownModels.size();
            if (count > 0)
            {
                std::string stageProblem;
                std::string stageDirectory = WriteModelStage(stageProblem);
                if (!stageDirectory.empty())
                {
                    HideShownModels(*gameHost->OpenModelStage(stageDirectory));
                }
                shownModels.clear();
            }
            gameHost->ShowModelStage(false);
            reply.Succeed(count == 0 ? "No model was shown." : "The shown model and its stage are taken away.",
                          {{"hidden", count}});
            return;
        }
        if (!args.contains("object"))
        {
            reply.Fail("Name the object to show.");
            return;
        }
        std::string object = args["object"].get<std::string>();
        double turn = args.value("turn", 0.0);
        bool apart = args.value("parts", false);
        bool frame = args.value("frame", true);
        // The stage's middle, where its floor is lit and the camera first looks.
        nlohmann::json at = nlohmann::json::array({0.0, 0.0, 0.0});
        if (args.contains("position"))
        {
            const nlohmann::json& given = args["position"];
            if (!given.is_array() || given.size() != 3 || !given[0].is_number() || !given[1].is_number() ||
                !given[2].is_number())
            {
                reply.Fail("position is [x, y, z], three numbers.");
                return;
            }
            at = given;
        }

        std::string given;
        std::vector<double> givenSize = {1.0, 1.0, 1.0};
        if (args.contains("model"))
        {
            given = args["model"].get<std::string>();
            std::error_code error;
            std::filesystem::path file(given);
            if (apart || file.extension() != ".glb" || !std::filesystem::is_regular_file(file, error))
            {
                reply.Fail(apart ? "A set's parts are shown from their bakes, not from one model."
                                 : "model is no .glb file: " + given);
                return;
            }
            if (args.contains("size"))
            {
                const nlohmann::json& size = args["size"];
                if (!size.is_array() || size.size() != 3 || !size[0].is_number() || !size[1].is_number() ||
                    !size[2].is_number())
                {
                    reply.Fail("size is [length, depth, height], three numbers.");
                    return;
                }
                givenSize = size.get<std::vector<double>>();
            }
        }

        std::string projectDirectory = OpenProjectDirectory();
        std::string node = pipelineNode;
        std::shared_ptr<MainThreadWork> handBack = mainThreadWork;
        std::thread([reply, projectDirectory, node, object, turn, apart, frame, at, handBack, given, givenSize]() mutable
        {
            // On this thread: the object's status and its bakes found (a status a second or so each); the
            // copies and the objects on the main thread, where the assets are. A model given is shown as it is.
            PipelineAnswer status;
            if (given.empty())
            {
                status = RunPipeline(projectDirectory, node, {"status", object, "--json"});
            }
            else
            {
                // Named by its folder too: a build's check model and its bake share a file name, and one
                // copied over the other would show the old one until the assets' watch reads it again.
                std::filesystem::path file(given);
                status.json = {{"asset", file.stem().string() + "-" + file.parent_path().filename().string()},
                               {"size", givenSize}};
            }
            std::string problem = status.problem;
            std::vector<ShownModel> models;
            if (problem.empty() && !apart)
            {
                ShownModel model;
                model.name = object;
                model.asset = status.json.value("asset", object);
                model.baked = given.empty() ? BakedModel(projectDirectory, object, status.json, problem)
                                            : std::filesystem::path(given);
                models.push_back(model);
            }
            if (problem.empty() && apart)
            {
                nlohmann::json assembly = status.json.value("assembly", nlohmann::json::object());
                nlohmann::json names = status.json.value("parts", nlohmann::json::array());
                if (names.empty())
                {
                    problem = object + " is no set: it has no parts to show apart.";
                }
                for (const nlohmann::json& name : names)
                {
                    if (!problem.empty())
                    {
                        break;
                    }
                    std::string part = name.get<std::string>();
                    if (!assembly.contains(part))
                    {
                        problem = part + " has no place in " + object + "'s assembly (pipeline.py assemble).";
                        break;
                    }
                    PipelineAnswer partStatus = RunPipeline(projectDirectory, node, {"status", part, "--json"});
                    if (!partStatus.problem.empty())
                    {
                        problem = partStatus.problem;
                        break;
                    }
                    ShownModel model;
                    model.name = part;
                    model.asset = partStatus.json.value("asset", part);
                    model.baked = BakedModel(projectDirectory, part, partStatus.json, problem);
                    // Shown once for each place: a part that stands twice is shown twice.
                    for (const nlohmann::json& place : PlacesOf(assembly[part]))
                    {
                        ReadPlace(place, model.place);
                        models.push_back(model);
                    }
                }
            }
            if (!problem.empty())
            {
                reply.Fail(problem);
                return;
            }
            std::vector<double> size = {1.0, 1.0, 1.0};
            if (status.json.contains("size") && status.json["size"].is_array() && status.json["size"].size() == 3)
            {
                size = status.json["size"].get<std::vector<double>>();
            }
            std::lock_guard<std::mutex> guard(handBack->lock);
            handBack->waiting.push_back([reply, object, turn, apart, frame, at, models, size]() mutable
            {
                GameHost* host = Contexts::Get<GameHost>();
                if (host->ActiveGame() == nullptr)
                {
                    reply.Fail("The game closed before the model could be shown.");
                    return;
                }
                std::string stageProblem;
                std::string stageDirectory = WriteModelStage(stageProblem);
                if (stageDirectory.empty())
                {
                    reply.Fail(stageProblem);
                    return;
                }
                IGame* shownIn = host->OpenModelStage(stageDirectory);
                // Copied into the editor's own asset root, under a name of its own, so the project's files are not
                // touched; a copy written again is read again by the assets' watch.
                std::filesystem::path root = Constants::ModelViewDir();
                std::error_code error;
                std::filesystem::create_directories(root / "shown", error);
                nlohmann::json meshes = nlohmann::json::array();
                std::vector<std::string> meshNames;
                for (const ShownModel& model : models)
                {
                    std::filesystem::copy_file(model.baked, root / "shown" / (model.asset + ".glb"),
                                               std::filesystem::copy_options::overwrite_existing, error);
                    if (error)
                    {
                        reply.Fail("The model could not be copied to be shown: " + error.message());
                        return;
                    }
                    meshNames.push_back("shown/" + model.asset + ".glb");
                    meshes.push_back(meshNames.back());
                }
                AssetService* assets = Contexts::Get<AssetService>();
                assets->AddAssetRoot(root.string());
                assets->RescanAssets();

                HideShownModels(*shownIn);
                double x = at[0].get<double>();
                double y = at[1].get<double>();
                double z = at[2].get<double>();
                std::string problem;
                std::string shownName;
                if (!apart)
                {
                    nlohmann::json shown = {{"name", object + " (viewed)"},
                                            {"components", ModelComponents(x, y, z, turn, meshNames.front())}};
                    if (!shownIn->ShowObject(shown.dump(), shownName, problem))
                    {
                        reply.Fail("The model could not be shown: " + problem);
                        return;
                    }
                    shownModels.push_back(shownName);
                }
                else
                {
                    nlohmann::json holder = {
                        {"name", object + " (viewed)"},
                        {"components", nlohmann::json::array({{{"type", "Transform"}, {"x", x}, {"y", y}, {"z", z},
                                                               {"rotation", TurnAboutUp(turn)}}})}};
                    if (!shownIn->ShowObject(holder.dump(), shownName, problem))
                    {
                        reply.Fail("The set could not be shown: " + problem);
                        return;
                    }
                    shownModels.push_back(shownName);
                    for (size_t index = 0; index < models.size(); index++)
                    {
                        const PlacedPart& place = models[index].place;
                        // The assembly's axes are the sheet's (along, across, up); the scene's glTF's, as in
                        // place_model.
                        nlohmann::json components =
                            ModelComponents(place.along, place.up, -place.across, place.turn, meshNames[index]);
                        components[0]["parent"] = shownName;
                        nlohmann::json part = {{"name", models[index].name + " (viewed)"}, {"components", components}};
                        std::string partName;
                        if (!shownIn->ShowObject(part.dump(), partName, problem))
                        {
                            HideShownModels(*shownIn);
                            reply.Fail("The set's part " + models[index].name + " could not be shown: " + problem);
                            return;
                        }
                        shownModels.push_back(partName);
                    }
                }

                host->ShowModelStage(true);
                // Looked at from a little above, a quarter turn off its front, far enough back to see it whole.
                double height = size[2];
                double largest = std::max({size[0], size[1], size[2]});
                glm::vec3 focus(static_cast<float>(x), static_cast<float>(y + height * 0.5), static_cast<float>(z));
                float distance = static_cast<float>(std::max(1.0, largest * 2.2));
                if (frame)
                {
                    host->PlaceSceneCamera(focus, static_cast<float>(turn + 35.0), 18.0f, distance);
                }
                const EditorCamera& camera = host->SceneViewCamera();
                reply.Succeed("Showing " + object + " as " + shownName + " on the model stage, never saved; orbit "
                                  "it with set_editor_camera about its focus, and take it away with view_model "
                                  "shown false.",
                              {{"shown", shownModels},
                               {"meshes", meshes},
                               {"position", nlohmann::json::array({x, y, z})},
                               {"size", size},
                               {"focus", nlohmann::json::array({focus.x, focus.y, focus.z})},
                               {"distance", camera.Distance()},
                               {"yawDegrees", camera.YawDegrees()},
                               {"pitchDegrees", camera.PitchDegrees()}});
            });
        }).detach();
    }, nullptr);

    CommandSpec openModellingApp;
    openModellingApp.name = "open_modelling_app";
    openModellingApp.description =
        "Open the modelling panel, as show_modelling_panel with show true, the top bar's cube and Cmd+Shift+O "
        "(Ctrl+Shift+O on Windows) do: where the user reads each object's steps, its pictures, its measure and its "
        "model, and approves, picks or leaves a note. The pipeline's app was a page in the system's browser "
        "(tools/modelling/app.py) until modelling-pipeline.md M4 e moved it into this panel and removed it; the "
        "command keeps its name for those who call it. port, host and open are no longer used, and nothing is "
        "started or opened in a browser.";
    openModellingApp.category = "project";
    openModellingApp.inputSchema = Schema(
        {{"port", {{"type", "integer"}, {"minimum", 1024}, {"maximum", 65535},
                   {"description", "No longer used: the app was a browser page on this port."}}},
         {"host", Property("string", "No longer used: the address the browser app listened on.")},
         {"open", Property("boolean", "No longer used: whether the browser app's page was opened.")}});
    plainAdd(openModellingApp, [this](const nlohmann::json& args, CommandReply reply)
    {
        (void)args;
        SetModellingPanelShown(true);
        // url, started and processId were the browser app's: kept, empty.
        reply.Succeed("Opened the modelling panel (the browser app is gone since modelling-pipeline M4 e).",
                      {{"open", modelling.isOpen}, {"url", ""}, {"started", false}, {"processId", 0}});
    }, nullptr);

    CommandSpec showModellingPanel;
    showModellingPanel.name = "show_modelling_panel";
    showModellingPanel.description =
        "Open or shut Modelling's workspace (modelling-pipeline.md M4, project-flow.md M5, M6), in the Modelling "
        "node node names (D18: each node its own objects, the one shown until another is named): with no object "
        "chosen, the objects' map, every object of the modelling pipeline in the open project's own folder (no "
        "other worktree of its repository) a node, those under way large, those placed small, a set's parts folded into its node; an object "
        "chosen, its steps as a map of cards across the window; as the top bar's cube and "
        "Cmd+Shift+O (Ctrl+Shift+O on Windows) do. show says which, and it flips when left out and nothing else is "
        "given; object chooses an object, as a click on its node does (\"\" goes back to the objects' map, as the "
        "bar's Modelling and Escape do), its step map shown with no card open; step opens a step's card over the "
        "map beside its node, as a click on the node does (\"\" shuts it, as Escape, its Esc, a click on the node "
        "again or on the map outside it do); the breakdown has no node of its own (combined-modelling.md D41): "
        "the build's node says its state while it waits, fails or is stale, and its card opens beside the build's "
        "node, or over the graph beside its box, the graph's first, as a click on that box does; both put away a new object's or part's form being filled, which opens "
        "in a card beside + New or the split's node. It is drawn in the Scene view only. A step with a model (build, "
        "bake, review, place) shows it on the model stage, the Scene view at the card's top, turned and zoomed there "
        "as in the viewport; stage lays it over the map with the card at the window's right (\"map\") or puts it "
        "back (\"card\"), as its button does and Escape puts it back; choosing an object or a step puts it back "
        "too. picture opens one of the step's pictures over the map beside the card, by its path as the step lists "
        "it, as a click on it does (\"\" or Escape shuts it); "
        "grid shows the sheet's centimetres; review shows the review's sheet and model wiped, blended or alone, wipe "
        "where its line stands. An object built by a recipe (combined-modelling.md G3) has its build's graph: graph "
        "true shows it in the step map's place, as a click on the build step's node does (false, Escape or the "
        "top bar's path go back), read only, a box a node of recipe.json with its type, state, inputs left and "
        "outputs right, a wire for each in, a group folded into one box; group opens a group's box into its inner "
        "nodes (groupOpen false shuts it, as the box's open and its shut at the top left do). A set's build is a "
        "graph too (D37, D38): each part a box with its steps as dots, and group opens a part whose build is a "
        "recipe of its own into that recipe's nodes, left of its box on a ground of their own, each standing as "
        "the part's own map has it (its box's own); its card's buttons lead to the part's steps and graph. "
        "The graph's first box, breakdown, is the object's breakdown step (D41), unwired, its card the step's "
        "(step breakdown). enter goes into a part (D42), as its box's enter or its double click does: the part "
        "chosen, its graph shown when its build is a recipe, its steps when it is not; leave, as Escape there "
        "does, comes back to the set's graph as it was zoomed and moved. graphCard opens a node's "
        "card beside its box, what is set and wired, its note, what it last told and its log, as a click on the box "
        "does (\"\" shuts it, as Escape, its Esc or a click outside do); graphSelected chooses nodes together, as a "
        "rectangle drawn on the map does, for move_graph_node's places. Nothing in it edits the recipe or runs a node. "
        "get_state's editor.modelling says what it read and drew, its layout.graph each box, port and wire where it "
        "is drawn, and its pictures' memory.";
    showModellingPanel.category = "project";
    showModellingPanel.inputSchema =
        Schema({{"show", Property("boolean", "true to open it, false to shut it.")},
                {"node", Property("string", "The Modelling node to show (project-flow.md D18): one of the project's "
                                            "modelling.json \"nodes\", \"\" its first; another starts on its own "
                                            "objects' map.")},
                {"object", Property("string", "An object to choose, as list_models names it.")},
                {"step", ShownStepProperty()},
                {"picture", Property("string", "A picture of the step shown, by its path as the step lists it, to open over "
                                               "the viewport; \"\" shuts the one open.")},
                {"grid", Property("boolean", "Whether the sheet's centimetres lie over the sheet and the review.")},
                {"review", ReviewModeProperty()},
                {"wipe", WipeProperty()},
                {"stage", {{"type", "string"},
                           {"enum", {"card", "map"}},
                           {"description", "Where the model stage stands while a model is on view: at the step "
                                           "card's top (card) or over the map, the card beside it (map)."}}},
                {"graph", Property("boolean", "The chosen object's build graph (its recipe.json) shown in the step "
                                              "map's place (true), or the step map again (false). Refused for an "
                                              "object whose build is a build script alone.")},
                {"graphCard", Property("string", "A node of the graph whose card to open beside its box: a recipe "
                                                 "node's id, or an inner node's (<group>/<inner>) while its group is "
                                                 "open; \"\" shuts the card. Shows the graph.")},
                {"group", Property("string", "A group node of the graph (a node whose type is a group) to open into "
                                             "its inner nodes, or a set's part's node whose build is a recipe of its "
                                             "own, opened into that recipe's nodes (<part's node>/<its node>), or "
                                             "to shut with groupOpen false. Shows the graph.")},
                {"groupOpen", Property("boolean", "With group: open it (true, the default) or shut it (false).")},
                {"enter", Property("string", "A set's part's node of the graph shown, to go into: the part chosen, "
                                             "its graph shown when its build is a recipe, its step map when not.")},
                {"leave", Property("boolean", "true: out of the part entered, back to its set's graph as it was "
                                              "zoomed and moved.")},
                {"graphZoom", Property("number", "How large the graph is drawn over the size that fits its map: 1 "
                                                 "fits, 0.4 to 4, about the map's middle or the point graphAt names. "
                                                 "1 with no graphAt is the whole graph in the map's middle again, "
                                                 "wherever it was moved. Shows the graph.")},
                {"graphAt", Property("array", "[across, down], each 0 to 1: the point of the graph's boxes to stand "
                                              "at the middle of its map ([0.5, 0.5] their middle). Shows the "
                                              "graph.")},
                {"graphSelected", Property("array", "The graph's nodes chosen together, by id (an inner node's "
                                                    "<group>/<inner> while its group is open), as a rectangle "
                                                    "drawn on the map with the left button chooses the boxes it "
                                                    "touches; [] chooses none. A chosen box's drag moves them all. "
                                                    "Shows the graph.")}});
    plainAdd(showModellingPanel, [this](const nlohmann::json& args, CommandReply reply)
    {
        if (args.contains("graphCard") && args["graphCard"].is_string() &&
            args["graphCard"].get<std::string>() == "breakdown")
        {
            // Refused before anything is shown or shut.
            reply.Fail("The breakdown's box is the object's breakdown step (combined-modelling.md D41): its card "
                       "is the step's, with Approve and Fix (step breakdown).",
                       ModellingPanelState());
            return;
        }
        bool shown = args.contains("show") ? args["show"].get<bool>() : !modelling.isOpen;
        // Anything chosen in it keeps it open, or opens it.
        if (args.contains("object") || args.contains("step") || args.contains("picture") || args.contains("grid") ||
            args.contains("review") || args.contains("wipe") || args.contains("stage") || args.contains("node") ||
            args.contains("graph") || args.contains("graphCard") || args.contains("group") ||
            args.contains("graphZoom") || args.contains("graphAt") || args.contains("graphSelected") ||
            args.contains("enter") || args.contains("leave"))
        {
            shown = args.contains("show") ? shown : true;
        }
        if (args.contains("node"))
        {
            // Another node shows its own objects (D18), from its objects' map.
            std::string node = args["node"].get<std::string>();
            if (!node.empty() && !IsFlowNode("modelling:" + node))
            {
                reply.Fail("The project has no Modelling node \"" + node + "\" (new_modelling_node makes one).",
                           ModellingPanelState());
                return;
            }
            ShowModellingNode(node);
        }
        SetModellingPanelShown(shown);
        // An object or a step chosen (a row's click, a step's) puts a form
        // being filled away: the card shows what was chosen.
        if (args.contains("object") || args.contains("step") || args.contains("enter") || args.contains("leave"))
        {
            if (modelling.form != ModellingPanel::Form::None)
            {
                // Its fields let the keys go with it.
                BendGUI::ClearInputFocus();
            }
            modelling.form = ModellingPanel::Form::None;
            modelling.isDraggingCut = false;
            modelling.isStageLaidOver = false;
        }
        if (args.contains("enter"))
        {
            // Into a set's part (D42): the set's graph's view kept for the
            // way back.
            std::string id = args["enter"].get<std::string>();
            const nlohmann::json* part = nullptr;
            if (modelling.isGraphShown && modelling.graph.contains("nodes") && modelling.graph["nodes"].is_array())
            {
                for (const nlohmann::json& node : modelling.graph["nodes"])
                {
                    if (StringOf(node, "id") == id && node.contains("part") && node["part"].is_object())
                    {
                        part = &node["part"];
                    }
                }
            }
            if (part == nullptr || StringOf(*part, "object").empty())
            {
                reply.Fail("\"" + id + "\" is no part of the graph shown: enter takes a set's part's node while "
                           "the set's graph is shown.",
                           ModellingPanelState());
                return;
            }
            std::string partObject = StringOf(*part, "object");
            bool hasRecipe = part->contains("recipe") && (*part)["recipe"].is_string();
            std::string set = modelling.chosenObject;
            float zoom = modelling.graphZoom;
            float pan = modelling.graphPan;
            float scroll = modelling.graphScroll;
            ChooseModellingObject(partObject);
            modelling.enteredPart = partObject;
            modelling.enteredFromSet = set;
            modelling.enteredZoom = zoom;
            modelling.enteredPan = pan;
            modelling.enteredScroll = scroll;
            modelling.isGraphAsked = hasRecipe;
            reply.Succeed("Entered " + partObject + " from " + set + "'s graph: " +
                              (hasRecipe ? "its graph" : "its steps") + ", Escape or leave comes back.",
                          ModellingPanelState());
            return;
        }
        if (args.contains("leave") && args["leave"].get<bool>())
        {
            if (modelling.enteredPart.empty() || modelling.enteredPart != modelling.chosenObject)
            {
                reply.Fail("No part was entered from a set's graph (enter).", ModellingPanelState());
                return;
            }
            std::string part = modelling.enteredPart;
            std::string set = modelling.enteredFromSet;
            float zoom = modelling.enteredZoom;
            float pan = modelling.enteredPan;
            float scroll = modelling.enteredScroll;
            ChooseModellingObject(set);
            modelling.isGraphAsked = true;
            // Put back once the set's graph is read and shown.
            modelling.enteredZoom = zoom;
            modelling.enteredPan = pan;
            modelling.enteredScroll = scroll;
            modelling.isEnteredViewKept = true;
            reply.Succeed("Left " + part + ": " + set + "'s graph again.", ModellingPanelState());
            return;
        }
        if (args.contains("stage"))
        {
            std::string stage = args["stage"].get<std::string>();
            if (stage != "card" && stage != "map")
            {
                reply.Fail("stage is card or map, not " + stage + ".", ModellingPanelState());
                return;
            }
            modelling.isStageLaidOver = stage == "map";
        }
        if (args.contains("object"))
        {
            ChooseModellingObject(args["object"].get<std::string>());
        }
        if (args.contains("step") && args["step"].get<std::string>().empty())
        {
            // The step's card shut (M6 b, c); the step stays chosen for the
            // next opening.
            modelling.isStepCardOpen = false;
            modelling.hasOpenPicture = false;
        }
        else if (args.contains("step"))
        {
            if (args["step"].get<std::string>() != modelling.chosenStep)
            {
                modelling.chosenStep = args["step"].get<std::string>();
                modelling.hasOpenPicture = false;
                modelling.wordsField.clear();
                modelling.noteField.clear();
                modelling.pressProblem.clear();
            }
            modelling.isStepCardOpen = true;
        }
        if (args.contains("stage"))
        {
            // The stage is the card's: laid over or put back, it is open.
            modelling.isStepCardOpen = true;
        }
        // The build's graph (combined-modelling.md G3). A step's card opened
        // goes back to the step map; the graph, a node's card or a group asked
        // for shows the graph, which shuts the step's card. But the
        // breakdown's: it is the first box of the build's inside (D41), its
        // card opened and shut over the graph, which a node's card shuts.
        bool isGraphUp = modelling.isGraphShown || modelling.isGraphAsked;
        bool isBreakdownOverGraph = args.contains("step") && isGraphUp &&
                                    (args["step"].get<std::string>() == "breakdown" ||
                                     (args["step"].get<std::string>().empty() && modelling.chosenStep == "breakdown"));
        if (isBreakdownOverGraph)
        {
            modelling.graphCard.clear();
        }
        if (args.contains("step") && !args.contains("graph") && !isBreakdownOverGraph)
        {
            modelling.isGraphShown = false;
            modelling.isGraphAsked = false;
            modelling.graphCard.clear();
        }
        bool wantsGraph = args.value("graph", false) || args.contains("graphCard") || args.contains("group") ||
                          args.contains("graphZoom") || args.contains("graphAt") || args.contains("graphSelected");
        if (args.contains("graphSelected"))
        {
            bool isList = args["graphSelected"].is_array();
            for (const nlohmann::json& id : isList ? args["graphSelected"] : nlohmann::json::array())
            {
                isList = isList && id.is_string();
            }
            if (!isList)
            {
                reply.Fail("graphSelected is a list of the graph's nodes' ids ([] for none).", ModellingPanelState());
                return;
            }
        }
        if (args.contains("graphZoom") && !args["graphZoom"].is_number())
        {
            reply.Fail("graphZoom is a number: 1 is the size that fits, 0.4 to 4.", ModellingPanelState());
            return;
        }
        if (args.contains("graphAt") &&
            !(args["graphAt"].is_array() && args["graphAt"].size() == 2 && args["graphAt"][0].is_number() &&
              args["graphAt"][1].is_number()))
        {
            reply.Fail("graphAt is [across, down], two numbers from 0 to 1.", ModellingPanelState());
            return;
        }
        // Whether the graph waits for the object's detail: a step's card is
        // opened before it is read and filled once it is, and so is the graph,
        // but only an object whose detail names a recipe has one, so nothing
        // is shown on a guess.
        bool isGraphWaiting = false;
        if (args.contains("graph") && !args["graph"].get<bool>())
        {
            modelling.isGraphShown = false;
            modelling.isGraphAsked = false;
            modelling.graphCard.clear();
        }
        else if (wantsGraph)
        {
            if (modelling.chosenObject.empty())
            {
                reply.Fail("No object is chosen: its graph is shown once one is (object).", ModellingPanelState());
                return;
            }
            bool isDetailOfIt = modelling.hasDetail && StringOf(modelling.detail, "name") == modelling.chosenObject;
            if (isDetailOfIt && !ModellingObjectHasRecipe())
            {
                modelling.isGraphShown = false;
                modelling.isGraphAsked = false;
                modelling.graphCard.clear();
                reply.Fail(modelling.chosenObject + " has no recipe: its build is its build script alone, and the "
                           "build step's card is its (step build).", ModellingPanelState());
                return;
            }
            // The breakdown's card stays over the graph while the graph is
            // moved, zoomed or chosen in, and goes with a node's card or a
            // graph opened anew (D41).
            bool opensNodeCard = args.contains("graphCard") && !args["graphCard"].get<std::string>().empty();
            bool opensBreakdown = args.contains("step") && args["step"].get<std::string>() == "breakdown";
            bool keepsStepCard =
                opensBreakdown || (isGraphUp && modelling.chosenStep == "breakdown" && !opensNodeCard &&
                                   !args.contains("graph"));
            if (!modelling.isGraphShown)
            {
                ResetModellingGraphView();
            }
            modelling.isGraphShown = isDetailOfIt;
            modelling.isGraphAsked = !isDetailOfIt;
            isGraphWaiting = !isDetailOfIt;
            if (!keepsStepCard)
            {
                modelling.isStepCardOpen = false;
            }
            modelling.hasOpenPicture = false;
            modelling.isStageLaidOver = false;
        }
        if (args.contains("group"))
        {
            // A group the reading has: one of the recipe's own nodes whose
            // type runs as a group. Before the graph is read, it is kept.
            std::string group = args["group"].get<std::string>();
            bool isOpening = args.value("groupOpen", true);
            if (modelling.hasGraph)
            {
                std::string groups;
                bool isGroup = false;
                for (const nlohmann::json& node : modelling.graph.value("nodes", nlohmann::json::array()))
                {
                    // A group, or a set's part whose build is a recipe of
                    // its own (D38).
                    bool isPartWithRecipe = node.contains("part") && node["part"].is_object() &&
                                            node["part"].contains("recipe") && node["part"]["recipe"].is_string();
                    if (StringOf(node, "runs") == "group" || isPartWithRecipe)
                    {
                        groups += (groups.empty() ? "" : ", ") + StringOf(node, "id");
                        isGroup = isGroup || StringOf(node, "id") == group;
                    }
                }
                if (!isGroup)
                {
                    reply.Fail("The graph has no group " + group + ", nor a part of that name whose build is a "
                               "recipe of its own; those it has are " +
                                   (groups.empty() ? std::string("none") : groups) + ".",
                               ModellingPanelState());
                    return;
                }
            }
            std::vector<std::string>& open = modelling.openGroups;
            bool isOpen = std::find(open.begin(), open.end(), group) != open.end();
            if (isOpening && !isOpen)
            {
                open.push_back(group);
                // A part's own recipe is read with the next reading: now.
                modelling.graphStarted = std::chrono::steady_clock::time_point();
            }
            else if (!isOpening && isOpen)
            {
                open.erase(std::remove(open.begin(), open.end(), group), open.end());
                // A card of a node inside it goes with it.
                if (modelling.graphCard.compare(0, group.size() + 1, group + "/") == 0)
                {
                    modelling.graphCard.clear();
                }
            }
        }
        if (args.contains("graphCard"))
        {
            std::string card = args["graphCard"].get<std::string>();
            if (!card.empty() && modelling.hasGraph)
            {
                // A box drawn now: a recipe node's, or an open group's inner one.
                bool isBox = false;
                std::string boxes;
                for (const nlohmann::json& node : modelling.graph.value("nodes", nlohmann::json::array()))
                {
                    std::string id = StringOf(node, "id");
                    bool isOpenGroup = StringOf(node, "runs") == "group" &&
                                       std::find(modelling.openGroups.begin(), modelling.openGroups.end(), id) !=
                                           modelling.openGroups.end();
                    if (!isOpenGroup)
                    {
                        isBox = isBox || id == card;
                        boxes += (boxes.empty() ? "" : ", ") + id;
                        // An open part's own nodes, beside its box.
                        bool isOpenPart = std::find(modelling.openGroups.begin(), modelling.openGroups.end(), id) !=
                                              modelling.openGroups.end() &&
                                          node.contains("part") && node["part"].is_object() &&
                                          node["part"].contains("graph") && node["part"]["graph"].is_object();
                        if (isOpenPart)
                        {
                            for (const nlohmann::json& inner :
                                 node["part"]["graph"].value("nodes", nlohmann::json::array()))
                            {
                                std::string innerId = id + "/" + StringOf(inner, "id");
                                isBox = isBox || innerId == card;
                                boxes += ", " + innerId;
                            }
                        }
                        continue;
                    }
                    for (const nlohmann::json& plain : node.value("plain", nlohmann::json::array()))
                    {
                        isBox = isBox || StringOf(plain, "id") == card;
                        boxes += (boxes.empty() ? "" : ", ") + StringOf(plain, "id");
                    }
                }
                if (!isBox)
                {
                    reply.Fail("The graph shows no node " + card + ": it shows " + boxes +
                                   " (a group's inner nodes once it is open).",
                               ModellingPanelState());
                    return;
                }
            }
            if (card != modelling.graphCard)
            {
                modelling.graphCardScroll = 0.0f;
            }
            modelling.graphCard = card;
        }
        if (args.contains("graphSelected"))
        {
            // Those the graph shows are kept; the frame lets go of the rest.
            modelling.graphSelected.clear();
            for (const nlohmann::json& id : args["graphSelected"])
            {
                std::string chosen = id.get<std::string>();
                if (std::find(modelling.graphSelected.begin(), modelling.graphSelected.end(), chosen) ==
                    modelling.graphSelected.end())
                {
                    modelling.graphSelected.push_back(chosen);
                }
            }
        }
        if (args.contains("graphZoom") || args.contains("graphAt"))
        {
            // Laid out by the next frame: the point named, or the one at the
            // map's middle now, stands at the map's middle at the new size.
            glm::vec2 point(0.5f);
            if (modelling.graphContent.x > 0.0f && modelling.graphContent.y > 0.0f)
            {
                glm::vec2 middle(modelling.graphArea.x + modelling.graphArea.z * 0.5f,
                                 modelling.graphArea.y + modelling.graphArea.w * 0.5f);
                point = (middle - modelling.graphOrigin) / modelling.graphContent;
            }
            if (args.contains("graphAt"))
            {
                point = glm::vec2(std::clamp(args["graphAt"][0].get<float>(), 0.0f, 1.0f),
                                  std::clamp(args["graphAt"][1].get<float>(), 0.0f, 1.0f));
            }
            if (args.contains("graphZoom"))
            {
                modelling.graphZoom = std::clamp(args["graphZoom"].get<float>(), ModellingPanel::GraphZoomLeast,
                                                 ModellingPanel::GraphZoomMost);
            }
            modelling.hasGraphAnchor = true;
            modelling.isGraphAnchorAtMiddle = true;
            modelling.graphAnchorOf = point;
            modelling.isGraphDragged = false;
            if (modelling.graphZoom == 1.0f && !args.contains("graphAt"))
            {
                // The size that fits, asked for alone: the whole graph, back
                // in the map's middle.
                modelling.hasGraphAnchor = false;
                modelling.graphPan = 0.0f;
                modelling.graphScroll = 0.0f;
            }
        }
        if (args.contains("grid"))
        {
            modelling.showsGrid = args["grid"].get<bool>();
        }
        if (args.contains("review"))
        {
            modelling.reviewMode = args["review"].get<std::string>();
        }
        if (args.contains("wipe"))
        {
            modelling.wipeAt = args["wipe"].get<float>();
        }
        if (args.contains("picture"))
        {
            std::string picture = args["picture"].get<std::string>();
            if (picture.empty())
            {
                modelling.hasOpenPicture = false;
            }
            else
            {
                // One of the pictures the card has laid out for the step it
                // shows: a step chosen in the same call is laid out a frame
                // later, so its pictures are opened by a second.
                bool found = false;
                for (const ModellingPanel::Line& laid : modelling.detailLines)
                {
                    if (laid.kind == ModellingPanel::Line::Kind::Picture && laid.pictureRelative == picture)
                    {
                        modelling.openPicture = laid;
                        modelling.hasOpenPicture = true;
                        modelling.isStepCardOpen = true;
                        found = true;
                        break;
                    }
                }
                if (!found)
                {
                    std::string listed;
                    for (const ModellingPanel::Line& laid : modelling.detailLines)
                    {
                        if (laid.kind == ModellingPanel::Line::Kind::Picture)
                        {
                            listed += (listed.empty() ? "" : ", ") + laid.pictureRelative;
                        }
                    }
                    reply.Fail("The step shown has no picture " + picture + "; it shows " +
                                   (listed.empty() ? std::string("none") : listed) + ".",
                               ModellingPanelState());
                    return;
                }
            }
        }
        bool inScene = Contexts::Get<GameHost>()->ActiveView() == GameView::Scene;
        std::string said = shown ? "The modelling panel is open" : "The modelling panel is shut";
        if (shown && !inScene)
        {
            said += ", and drawn once the Scene view is shown";
        }
        if (isGraphWaiting)
        {
            said += "; " + modelling.chosenObject + "'s graph is asked for: it is shown once its detail is read and "
                    "names a recipe, and let go if it names none (layout.graph.asked)";
        }
        reply.Succeed(said + ".", ModellingPanelState());
    }, nullptr);
}

// THE MODELLING PANEL (modelling-pipeline.md M4 a, D7). What the browser app
// showed, in the editor: the open project's objects, in its own folder and no
// other worktree's (spaces.py, D9), and the chosen object's steps and what each says. Its readings
// are the pipeline's own commands, run on threads of their own: the list every
// ten seconds and the chosen object every five while the panel is open, never
// two of one kind at once. A reading that fails keeps what was read before and
// says why.

struct EditorUIProjectScene::ModellingReadings
{
    std::mutex lock;
    bool isListRunning = false;
    bool isDetailRunning = false;
    int listGeneration = 0;
    nlohmann::json objects = nlohmann::json::array();
    std::string listProblem;
    double listSeconds = 0.0;
    int detailGeneration = 0;
    // The object asked for, and the one the reading that landed is of: a
    // reading started before another object was chosen lands as its own.
    std::string detailObject;
    std::string detailLandedObject;
    nlohmann::json detail;
    std::string detailProblem;
    double detailSeconds = 0.0;
    // The sheet's grid (pipeline.py grid), for the object and sheet named by
    // its key, read once a sheet.
    bool isGridRunning = false;
    int gridGeneration = 0;
    std::string gridKey;
    nlohmann::json grid;
    std::string gridProblem;
    // The build's graph (combined-modelling.md G3): `recipe <object>
    // --json`, for the object asked, landing as the detail does.
    bool isGraphRunning = false;
    int graphGeneration = 0;
    std::string graphObject;
    std::string graphLandedObject;
    nlohmann::json graph;
    std::string graphProblem;
    double graphSeconds = 0.0;
};

namespace
{
    const auto ModellingListEvery = std::chrono::seconds(10);
    const auto ModellingDetailEvery = std::chrono::seconds(5);

    // A step's condition as the app said it (the browser app's words).
    std::string ConditionWord(const std::string& condition)
    {
        if (condition == "pending")
        {
            return "waiting";
        }
        if (condition == "absent")
        {
            return "drafts not here";
        }
        if (condition == "rejected")
        {
            return "to mend";
        }
        return condition;
    }

    // A dot of a step's condition, as the app drew them: passed green, stale
    // amber, failed and to mend red, waiting grey, and passed in another
    // worktree (its drafts not here) a green ring.
    void DrawConditionDot(float x, float y, float size, const std::string& condition)
    {
        glm::vec4 fill = Theme::TextGray;
        fill.a *= 0.35f;
        glm::vec4 ring(0.0f);
        float ringWidth = 0.0f;
        if (condition == "passed")
        {
            fill = Theme::StatusConnected;
        }
        else if (condition == "stale")
        {
            fill = Theme::StatusWaiting;
        }
        else if (condition == "failed" || condition == "rejected")
        {
            fill = Theme::StatusDown;
        }
        else if (condition == "absent")
        {
            fill = glm::vec4(0.0f);
            ring = Theme::StatusConnected;
            ringWidth = 1.5f;
        }
        BendGUI::DrawPanel(x, y, size, size, fill, size * 0.5f, ringWidth, ring);
    }

    std::string JsonText(const nlohmann::json& value)
    {
        if (value.is_string())
        {
            return value.get<std::string>();
        }
        if (value.is_array())
        {
            std::string joined;
            for (const nlohmann::json& item : value)
            {
                joined += (joined.empty() ? "" : " x ") + JsonText(item);
            }
            return joined;
        }
        if (value.is_number_float())
        {
            char written[32];
            std::snprintf(written, sizeof(written), "%g", value.get<double>());
            return written;
        }
        return value.dump();
    }

    // A colour at a share of its own alpha.
    // The step card's head (M6 c): its title, the object's and Esc.
    const float ModellingCardHead = 36.0f;

    glm::vec4 WithAlpha(glm::vec4 color, float alpha)
    {
        color.a *= alpha;
        return color;
    }

    // A map's ground, as the project's map's: a faint grid of dots.
    void DrawDottedGround(float x, float top, float width, float height)
    {
        const float spacing = 22.0f;
        const float dot = 1.2f;
        glm::vec4 dotColor = Theme::TextGray;
        dotColor.a = 0.09f;
        for (float y = top + spacing; y < top + height; y += spacing)
        {
            glm::vec2 start(x + spacing * 0.5f - dot * 0.5f, y);
            glm::vec2 end(x + width, y);
            BendGUI::DrawCurve(start, start, end, end, dot, dotColor, dot, spacing - dot);
        }
    }

    std::string StringOf(const nlohmann::json& object, const char* key)
    {
        if (!object.is_object() || !object.contains(key) || !object[key].is_string())
        {
            return "";
        }
        return object[key].get<std::string>();
    }
}

void EditorUIProjectScene::SetModellingPanelShown(bool shown)
{
    if (shown && !modelling.isOpen)
    {
        // Read again at once on opening: what was read before it was shut is
        // shown meanwhile.
        modelling.listStarted = std::chrono::steady_clock::time_point();
        modelling.detailStarted = std::chrono::steady_clock::time_point();
    }
    if (!shown)
    {
        // The stage opens in the card again (M5 c).
        modelling.isStageLaidOver = false;
    }
    modelling.isOpen = shown;
}

void EditorUIProjectScene::ShowModellingNode(const std::string& node)
{
    if (node == modelling.node)
    {
        return;
    }
    // Another node's objects are not this one's: start anew, as another
    // project does, keeping only how the panel was set.
    bool wasOpen = modelling.isOpen;
    float width = modelling.width;
    ReleaseModellingPictures();
    modelling = ModellingPanel();
    modelling.isOpen = wasOpen;
    modelling.width = width;
    modelling.node = node;
}

nlohmann::json EditorUIProjectScene::ReadModellingNodes(const std::string& projectDirectory)
{
    // Python is started only for a project whose modelling.json names nodes
    // of its own: the first's objects are the panel's list.
    bool hasNodes = false;
    std::ifstream file(std::filesystem::path(projectDirectory) / "modelling.json");
    if (file)
    {
        nlohmann::json said = nlohmann::json::parse(file, nullptr, false);
        hasNodes = said.is_object() && said.contains("nodes") && said["nodes"].is_object() && !said["nodes"].empty();
    }
    if (!hasNodes)
    {
        return {{"nodes", nlohmann::json::array({{{"node", ""}, {"name", "Modelling"}}})}};
    }
    PipelineAnswer answer = RunPipeline(projectDirectory, "", {"nodes", "--objects", "--json"});
    if (!answer.problem.empty())
    {
        return {{"problem", answer.problem}, {"nodes", nlohmann::json::array()}};
    }
    return {{"nodes", answer.json.value("nodes", nlohmann::json::array())}};
}

void EditorUIProjectScene::ChooseModellingObject(const std::string& name)
{
    if (name == modelling.chosenObject)
    {
        return;
    }
    modelling.chosenObject = name;
    modelling.chosenStep.clear();
    // A part entered is left by choosing anything else (D42).
    modelling.enteredPart.clear();
    modelling.isEnteredViewKept = false;
    // An object opens on its step map across the window (M6 b), its log
    // folded (M6 c).
    modelling.isStepCardOpen = false;
    modelling.isLogShown = false;
    modelling.hasOpenPicture = false;
    modelling.wordsField.clear();
    modelling.noteField.clear();
    modelling.pressProblem.clear();
    modelling.hasDetail = false;
    modelling.detail = nlohmann::json();
    modelling.detailProblem.clear();
    modelling.detailScroll = 0.0f;
    modelling.detailStarted = std::chrono::steady_clock::time_point();
    // Another object's graph is its own: shut, read anew when it is opened.
    modelling.isGraphShown = false;
    modelling.isGraphAsked = false;
    modelling.hasGraph = false;
    modelling.graph = nlohmann::json();
    modelling.graphProblem.clear();
    modelling.graphStarted = std::chrono::steady_clock::time_point();
    modelling.openGroups.clear();
    modelling.graphInnerOffsets.clear();
    modelling.graphInnerOrigins.clear();
    modelling.graphInsideAsked = -1;
    modelling.graphCard.clear();
    modelling.graphMoves.clear();
    ResetModellingGraphView();
    modelling.graphCardScroll = 0.0f;
}

void EditorUIProjectScene::ResetModellingGraphView()
{
    // A graph shown anew starts at the size that fits, where it fits.
    modelling.graphScroll = 0.0f;
    modelling.graphPan = 0.0f;
    modelling.graphZoom = 1.0f;
    modelling.hasGraphAnchor = false;
    modelling.isGraphDragged = false;
    modelling.graphHeldBox.clear();
    modelling.isGraphBoxDragged = false;
    modelling.graphHeldGroup.clear();
    modelling.graphSelected.clear();
    modelling.isGraphBandDrawn = false;
    modelling.isGraphBandWide = false;
    modelling.graphBandBase.clear();
}

size_t EditorUIProjectScene::ModellingChangesCount() const
{
    std::lock_guard<std::mutex> guard(busyLock);
    return busyObjects.size();
}

std::vector<std::string> EditorUIProjectScene::ModellingObjectsBeingChanged(const std::string& node) const
{
    std::string prefix = ObjectKey(OpenProjectDirectory(), node, "");
    std::vector<std::string> objects;
    std::lock_guard<std::mutex> guard(busyLock);
    for (const std::string& key : busyObjects)
    {
        if (key.compare(0, prefix.size(), prefix) == 0)
        {
            objects.push_back(key.substr(prefix.size()));
        }
    }
    return objects;
}

void EditorUIProjectScene::UpdateModellingReadings()
{
    // Pictures land and are let go of, and presses are answered, whether the
    // panel is open or not.
    UpdateModellingPictures();
    UpdateModellingPresses();
    UpdateModellingView();
    UpdateModellingRenders();
    // The list is read for the project's map too (project-flow.md M1 b):
    // its Modelling node counts the objects and what waits.
    if (!modelling.isOpen && !flow.isShown)
    {
        return;
    }
    std::string project = OpenProjectDirectory();
    if (project.empty())
    {
        return;
    }
    if (!modelling.project.empty() && project != modelling.project)
    {
        // Another project's objects are not this one's: start anew, keeping
        // only how the panel was set.
        bool wasOpen = modelling.isOpen;
        float width = modelling.width;
        ReleaseModellingPictures();
        modelling = ModellingPanel();
        modelling.isOpen = wasOpen;
        modelling.width = width;
    }
    std::string node = modelling.node;
    if (!modelling.readings)
    {
        // The first reading of this project: what was chosen before it, by
        // a command, stays chosen.
        modelling.project = project;
        modelling.readings = std::make_shared<ModellingReadings>();
    }

    std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
    std::shared_ptr<ModellingReadings> shared = modelling.readings;
    std::lock_guard<std::mutex> guard(shared->lock);

    if (shared->listGeneration != modelling.listSeen)
    {
        modelling.listSeen = shared->listGeneration;
        modelling.listProblem = shared->listProblem;
        modelling.listSeconds = shared->listSeconds;
        if (shared->listProblem.empty())
        {
            modelling.objects = shared->objects;
            modelling.hasList = true;
            modelling.listReadAt = now;
        }
    }
    if (shared->detailGeneration != modelling.detailSeen && shared->detailLandedObject == modelling.chosenObject)
    {
        modelling.detailSeen = shared->detailGeneration;
        if (modelling.detailProblem != shared->detailProblem)
        {
            modelling.detailProblem = shared->detailProblem;
            modelling.detailVersion++;
        }
        modelling.detailSeconds = shared->detailSeconds;
        if (shared->detailProblem.empty())
        {
            if (!modelling.hasDetail || shared->detail != modelling.detail)
            {
                modelling.detail = shared->detail;
                modelling.detailVersion++;
            }
            modelling.hasDetail = true;
            modelling.detailReadAt = now;
            // The graph (G3) is the object's only while its detail names a
            // recipe: one asked for before the detail was read is shown now,
            // or let go, and one shown is shut once the recipe is gone.
            if (modelling.isGraphAsked || modelling.isGraphShown)
            {
                bool hasRecipe = ModellingObjectHasRecipe();
                if (modelling.isGraphAsked && hasRecipe)
                {
                    modelling.isGraphShown = true;
                    ResetModellingGraphView();
                    if (modelling.isEnteredViewKept)
                    {
                        // Back from a part (D42): the set's graph as it was.
                        modelling.graphZoom = modelling.enteredZoom;
                        modelling.graphPan = modelling.enteredPan;
                        modelling.graphScroll = modelling.enteredScroll;
                    }
                }
                else if (!hasRecipe)
                {
                    modelling.isGraphShown = false;
                    modelling.graphCard.clear();
                }
                modelling.isGraphAsked = false;
                modelling.isEnteredViewKept = false;
            }
        }
    }
    if (shared->graphGeneration != modelling.graphSeen && shared->graphLandedObject == modelling.chosenObject)
    {
        modelling.graphSeen = shared->graphGeneration;
        modelling.graphSeconds = shared->graphSeconds;
        if (modelling.graphProblem != shared->graphProblem ||
            (shared->graphProblem.empty() && (!modelling.hasGraph || shared->graph != modelling.graph)))
        {
            modelling.graphVersion++;
        }
        modelling.graphProblem = shared->graphProblem;
        if (shared->graphProblem.empty())
        {
            modelling.graph = shared->graph;
            modelling.hasGraph = true;
            modelling.graphReadAt = now;
        }
    }
    if (shared->gridGeneration != modelling.gridSeen)
    {
        modelling.gridSeen = shared->gridGeneration;
        modelling.gridKey = shared->gridKey;
        modelling.grid = shared->grid;
        modelling.gridProblem = shared->gridProblem;
    }
    // The step shown: the one chosen while the object has it, else its next,
    // else, every step passed, its last.
    if (modelling.hasDetail && modelling.detail.contains("steps"))
    {
        const nlohmann::json& steps = modelling.detail["steps"];
        bool chosenThere = false;
        for (const nlohmann::json& step : steps)
        {
            chosenThere = chosenThere || StringOf(step, "step") == modelling.chosenStep;
        }
        if (!chosenThere && !steps.empty())
        {
            std::string next = StringOf(modelling.detail, "next");
            modelling.chosenStep = next.empty() ? StringOf(steps.back(), "step") : next;
        }
    }

    if (!shared->isListRunning && (modelling.listStarted == std::chrono::steady_clock::time_point() ||
                                   now - modelling.listStarted > ModellingListEvery))
    {
        shared->isListRunning = true;
        modelling.listStarted = now;
        std::thread([shared, project, node]()
        {
            std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
            PipelineAnswer answer = RunPipeline(project, node, {"list", "--json"});
            double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
            {
                std::lock_guard<std::mutex> landing(shared->lock);
                shared->listProblem = answer.problem;
                if (answer.problem.empty())
                {
                    shared->objects = answer.json.value("objects", nlohmann::json::array());
                }
                shared->listSeconds = seconds;
                shared->listGeneration++;
                shared->isListRunning = false;
            }
            // An idle editor sleeps until something happens: this has.
            WindowService::WakeMainLoop();
        }).detach();
    }
    // The chosen object and its sheet's grid are the panel's alone.
    if (modelling.isOpen && !modelling.chosenObject.empty() && !shared->isDetailRunning &&
        (shared->detailObject != modelling.chosenObject || modelling.detailStarted == std::chrono::steady_clock::time_point() ||
         now - modelling.detailStarted > ModellingDetailEvery))
    {
        shared->isDetailRunning = true;
        shared->detailObject = modelling.chosenObject;
        modelling.detailStarted = now;
        std::string object = modelling.chosenObject;
        std::thread([shared, project, node, object]()
        {
            std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
            PipelineAnswer answer = RunPipeline(project, node, {"detail", object});
            double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
            {
                std::lock_guard<std::mutex> landing(shared->lock);
                shared->detailProblem = answer.problem;
                shared->detailLandedObject = object;
                if (answer.problem.empty())
                {
                    shared->detail = answer.json;
                }
                shared->detailSeconds = seconds;
                shared->detailGeneration++;
                shared->isDetailRunning = false;
            }
            WindowService::WakeMainLoop();
        }).detach();
    }
    // The build's graph, while it is shown (combined-modelling.md G3), as
    // often as the detail.
    if (modelling.isOpen && modelling.isGraphShown && !modelling.chosenObject.empty() && !shared->isGraphRunning &&
        (shared->graphObject != modelling.chosenObject || modelling.graphStarted == std::chrono::steady_clock::time_point() ||
         now - modelling.graphStarted > ModellingDetailEvery))
    {
        shared->isGraphRunning = true;
        shared->graphObject = modelling.chosenObject;
        modelling.graphStarted = now;
        std::string object = modelling.chosenObject;
        // The nodes shown open: a part's among them is told with its own
        // recipe, which its box opens into (D38).
        std::string inside;
        for (const std::string& open : modelling.openGroups)
        {
            inside += (inside.empty() ? "" : ",") + open;
        }
        std::thread([shared, project, node, object, inside]()
        {
            std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
            std::vector<std::string> asked = {"recipe", object, "--json"};
            if (!inside.empty())
            {
                asked.insert(asked.end(), {"--inside", inside});
            }
            PipelineAnswer answer = RunPipeline(project, node, asked);
            double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
            {
                std::lock_guard<std::mutex> landing(shared->lock);
                shared->graphProblem = answer.problem;
                shared->graphLandedObject = object;
                if (answer.problem.empty())
                {
                    shared->graph = answer.json;
                }
                shared->graphSeconds = seconds;
                shared->graphGeneration++;
                shared->isGraphRunning = false;
            }
            WindowService::WakeMainLoop();
        }).detach();
    }
    // The sheet's grid, once for each sheet the card shows: reading its five
    // views takes seconds.
    if (modelling.isOpen && !modelling.gridWanted.empty() && !shared->isGridRunning &&
        shared->gridKey != modelling.gridWanted)
    {
        shared->isGridRunning = true;
        std::string wanted = modelling.gridWanted;
        std::string object = wanted.substr(0, wanted.find('|'));
        std::thread([shared, project, node, object, wanted]()
        {
            PipelineAnswer answer = RunPipeline(project, node, {"grid", object});
            {
                std::lock_guard<std::mutex> landing(shared->lock);
                shared->gridKey = wanted;
                shared->gridProblem = answer.problem;
                shared->grid = answer.problem.empty() ? answer.json : nlohmann::json();
                shared->gridGeneration++;
                shared->isGridRunning = false;
            }
            WindowService::WakeMainLoop();
        }).detach();
    }
}

float EditorUIProjectScene::DrawModellingButton(float endX, float buttonY, float buttonWidth, float buttonHeight)
{
    // Filled while the panel is open, as the gizmos' button is while they
    // are shown.
    float buttonX = endX - buttonWidth;
    glm::vec4 restColor = modelling.isOpen ? Theme::Button : Theme::Background;
    isModellingButtonHovered = false;
    bool clicked = BendGUI::DrawButton(buttonX, buttonY, buttonWidth, buttonHeight, restColor, Theme::Button,
                                       Theme::RadiusButton, 0.0f, Theme::Border, &isModellingButtonHovered);
    static unsigned int icon = 0;
    if (icon == 0)
    {
        icon = BendGUI::LoadIcon(Constants::IconModelling);
    }
    const float iconSize = 14.0f;
    BendGUI::DrawIcon(icon, buttonX + (buttonWidth - iconSize) / 2.0f, buttonY + (buttonHeight - iconSize) / 2.0f,
                      iconSize, iconSize, Theme::TextLightGray);
    if (clicked)
    {
        Contexts::Get<CommandRegistry>()->Execute("show_modelling_panel", nlohmann::json::object(), "button");
    }
    return buttonX;
}

void EditorUIProjectScene::DrawModellingWorkspace(int win_w, int win_h, int topOffset)
{
    // The Modelling workspace (project-flow.md M6, D15): with no object
    // chosen, the objects' map across the window (M6 a); an object chosen,
    // its step map across the window (D13, M6 b). The chosen step's card
    // opens over the map beside its node (M6 c), and a new object's or a
    // part's form beside the node it is made from. A step with a model on
    // view draws the model stage, the Scene view, at the card's top, or over
    // the map with the card at the window's right while it is laid over the
    // map (M5 c).
    std::chrono::steady_clock::time_point drawStart = std::chrono::steady_clock::now();
    size_t coversBefore = sidePanelCards.size();
    float window = (float)win_w;
    float cardWidth = std::round(std::min(std::max(window * 0.27f, 340.0f), 440.0f));
    float leftX = Theme::WindowPadding();
    float rightX = window - Theme::WindowPadding();
    float top = topOffset + Theme::PanelGap;
    float bottom = win_h - Theme::WindowPadding();
    modelling.drawnPanelWidth = cardWidth;
    bool isObjectsMap = modelling.chosenObject.empty();
    bool hasForm = modelling.form != ModellingPanel::Form::None;
    // The build's graph in the step map's place (combined-modelling.md G3),
    // its node's card its own; no step's card stands over it but the
    // breakdown's, beside its box (D41).
    bool isGraph = !isObjectsMap && modelling.isGraphShown && !hasForm;
    bool hasCard = hasForm || (!isObjectsMap && (!isGraph || modelling.chosenStep == "breakdown") &&
                               modelling.isStepCardOpen);

    // Escape shuts what is open, the last opened first: a picture, the stage
    // laid over the map, a form, the step's card; else it goes up a level (M6
    // a): a part to its set, an object to the objects' map, the objects' map
    // to the project's. Not while a field takes the key, the chat is up or a
    // modal is open.
    const int escapeKey = 256;
    bool isEscapeDown = Input::Editor::IsKeyDown(escapeKey);
    bool pressedEscapeAnywhere = isEscapeDown && !modelling.wasEscapeDown && !isChatCardShown && !IsModalOpen();
    bool pressedEscape = pressedEscapeAnywhere && !BendGUI::IsAnyInputActive();
    modelling.wasEscapeDown = isEscapeDown;

    // The pointer's press, read once a frame for the card's pictures (the
    // review's wipe, a set's cut).
    bool isLeftDown = Input::Editor::IsMouseDown(MouseButton::Left);
    bool isLeftPressed = isLeftDown && !modelling.wasLeftDown;
    modelling.wasLeftDown = isLeftDown;
    modelling.isLeftDown = isLeftDown;
    modelling.isLeftPressed = isLeftPressed;
    if (!isLeftDown)
    {
        modelling.isDraggingWipe = false;
    }

    // The model stage (M5 c), while a model is on view for the step open.
    bool hasStage = !modelling.viewedKey.empty() && !hasForm && hasCard && !isObjectsMap;
    bool isLaidOver = hasStage && modelling.isStageLaidOver;

    // The map, across the window; the stage laid over takes the step map's
    // place.
    auto clearStepMap = [this]()
    {
        modelling.mapRect = glm::vec4(0.0f);
        modelling.mapCards = nlohmann::json::array();
        modelling.mapEdges = nlohmann::json::array();
        modelling.mapPartOf = nlohmann::json::object();
        modelling.mapShortened = 0;
    };
    if (isObjectsMap)
    {
        DrawModellingObjectsMap(leftX, rightX - leftX, top, bottom);
        clearStepMap();
    }
    else
    {
        modelling.objectsMapRect = glm::vec4(0.0f);
        modelling.objectsNodes = nlohmann::json::array();
        modelling.objectsExtras = nlohmann::json::object();
        if (isLaidOver || isGraph)
        {
            clearStepMap();
        }
        else
        {
            DrawModellingStepMap(leftX, rightX - leftX, top, bottom);
        }
    }
    if (isGraph)
    {
        DrawModellingGraph(leftX, rightX - leftX, top, bottom);
        DrawModellingGraphCard(leftX, rightX, top, bottom);
    }
    else
    {
        modelling.graphRect = glm::vec4(0.0f);
        modelling.graphCardRect = glm::vec4(0.0f);
        modelling.graphCardEscapeRect = glm::vec4(0.0f);
        modelling.graphBoxes = nlohmann::json::array();
        modelling.graphWires = nlohmann::json::array();
        modelling.graphExtras = nlohmann::json::object();
        modelling.graphShortened = 0;
        modelling.graphOverlaps = 0;
    }

    // The card (M6 c): beside the node it is of, right of it, else left of
    // it, never over it, its top at the node's as the window lets it be; as
    // tall as it holds, up to the window, scrolling inside past that. While
    // the stage is laid over the map, at the window's right at full height.
    glm::vec4 anchor(0.0f);
    std::string anchorName;
    std::string condition;
    if (isObjectsMap)
    {
        const nlohmann::json made = modelling.objectsExtras.value("new", nlohmann::json());
        if (made.is_array() && made.size() == 4)
        {
            anchor = glm::vec4(made[0].get<float>(), made[1].get<float>(), made[2].get<float>(), made[3].get<float>());
            anchorName = "new";
        }
    }
    else if (isGraph)
    {
        // The breakdown's card beside its box (D41).
        for (const nlohmann::json& box : modelling.graphBoxes)
        {
            if (StringOf(box, "id") == modelling.chosenStep && box["rect"].is_array())
            {
                const nlohmann::json& rect = box["rect"];
                anchor = glm::vec4(rect[0].get<float>(), rect[1].get<float>(), rect[2].get<float>(), rect[3].get<float>());
                anchorName = modelling.chosenStep;
                condition = StringOf(box, "condition");
            }
        }
    }
    else
    {
        for (const nlohmann::json& node : modelling.mapCards)
        {
            // A step's own node, or the node that holds it: the build's
            // holds the breakdown (D41).
            bool isHeld = false;
            for (const nlohmann::json& held : node.value("holds", nlohmann::json::array()))
            {
                isHeld = isHeld || (held.is_string() && held.get<std::string>() == modelling.chosenStep);
            }
            if ((StringOf(node, "step") == modelling.chosenStep || isHeld) && node["rect"].is_array())
            {
                const nlohmann::json& rect = node["rect"];
                anchor = glm::vec4(rect[0].get<float>(), rect[1].get<float>(), rect[2].get<float>(), rect[3].get<float>());
                anchorName = StringOf(node, "step");
                condition = StringOf(node, "condition");
            }
        }
        // A step held by another's node: its own condition, from the
        // object's reading.
        bool hasOwnNode = false;
        for (const nlohmann::json& node : modelling.mapCards)
        {
            hasOwnNode = hasOwnNode || StringOf(node, "step") == modelling.chosenStep;
        }
        if (!hasOwnNode && modelling.hasDetail && StringOf(modelling.detail, "name") == modelling.chosenObject)
        {
            for (const nlohmann::json& step : modelling.detail.value("steps", nlohmann::json::array()))
            {
                if (StringOf(step, "step") == modelling.chosenStep)
                {
                    condition = StringOf(step, "condition");
                }
            }
        }
    }
    float inset = Theme::CardPadding();
    float stageWidth = cardWidth - inset * 2.0f;
    float stageHeight = hasStage && !isLaidOver
                            ? std::min(std::round(stageWidth * 0.75f), std::round((bottom - top) * 0.45f))
                            : 0.0f;
    float wanted = ModellingCardHead + (stageHeight > 0.0f ? stageHeight + 4.0f : 0.0f) +
                   modelling.detailContentHeight + inset * 2.0f;
    float cardHeight = std::min(std::max(wanted, 240.0f), bottom - top);
    glm::vec4 card(0.0f);
    glm::vec4 stage(0.0f);
    if (hasCard && isLaidOver)
    {
        card = glm::vec4(rightX - cardWidth, top, cardWidth, bottom - top);
        stage = glm::vec4(leftX, top, card.x - Theme::PanelGap - leftX, bottom - top);
    }
    else if (hasCard)
    {
        const float gap = 14.0f;
        float cardX = rightX - cardWidth;
        float cardY = top;
        if (anchor.z > 0.0f)
        {
            if (anchor.x + anchor.z + gap + cardWidth <= rightX)
            {
                cardX = anchor.x + anchor.z + gap;
            }
            else if (anchor.x - gap - cardWidth >= leftX)
            {
                cardX = anchor.x - gap - cardWidth;
            }
            cardY = std::clamp(anchor.y, top, std::max(top, bottom - cardHeight));
        }
        card = glm::vec4(cardX, cardY, cardWidth, cardHeight);
        if (stageHeight > 0.0f)
        {
            stage = glm::vec4(cardX + inset, cardY + ModellingCardHead, stageWidth, stageHeight);
        }
    }
    modelling.stageRect = stage;
    modelling.stepCardRect = card;
    modelling.cardAnchor = hasCard ? anchorName : "";
    modelling.stageButtonRect = glm::vec4(0.0f);
    modelling.cardHeadRect = glm::vec4(0.0f);
    modelling.cardEscapeRect = glm::vec4(0.0f);
    modelling.cardDetailRect = glm::vec4(0.0f);
    if (hasCard)
    {
        std::string title = modelling.chosenStep;
        if (modelling.form == ModellingPanel::Form::Object)
        {
            title = "a new object";
            condition.clear();
        }
        else if (modelling.form == ModellingPanel::Form::Part)
        {
            title = "a new part";
            condition.clear();
        }
        DrawModellingCard(card, stage, title, condition);
    }

    // A picture opened: over the map, beside the card.
    float pictureLeft = leftX;
    float pictureRight = rightX;
    if (hasCard && card.x + card.z * 0.5f > (leftX + rightX) * 0.5f)
    {
        pictureRight = card.x - Theme::PanelGap;
    }
    else if (hasCard)
    {
        pictureLeft = card.x + card.z + Theme::PanelGap;
    }
    modelling.pictureAreaRect = glm::vec4(0.0f);
    if (!isObjectsMap && modelling.hasOpenPicture)
    {
        modelling.pictureAreaRect = glm::vec4(pictureLeft, top, pictureRight - pictureLeft, bottom - top);
        DrawModellingOpenPicture(pictureLeft, top, pictureRight, bottom);
    }

    // A press on the map outside the card and its nodes shuts a step's card
    // (a form waits for Make or Esc).
    if (hasCard && !hasForm && !isLaidOver && !modelling.hasOpenPicture && !isObjectsMap &&
        BendGUI::WasLeftMousePressed())
    {
        float pointerX = (float)BendGUI::PointerX();
        float pointerY = (float)BendGUI::PointerY();
        auto isOn = [&](const nlohmann::json& rect)
        {
            return rect.is_array() && rect.size() == 4 && pointerX >= rect[0].get<float>() &&
                   pointerX <= rect[0].get<float>() + rect[2].get<float>() && pointerY >= rect[1].get<float>() &&
                   pointerY <= rect[1].get<float>() + rect[3].get<float>();
        };
        bool isOnSomething = pointerY < top || isOn(nlohmann::json::array({card.x, card.y, card.z, card.w}));
        for (const nlohmann::json& node : modelling.mapCards)
        {
            isOnSomething = isOnSomething || isOn(node["rect"]);
        }
        // Over the graph, its boxes (D41): a box's click is its own.
        for (const nlohmann::json& box : modelling.graphBoxes)
        {
            isOnSomething = isOnSomething || isOn(box["rect"]);
        }
        isOnSomething = isOnSomething || isOn(modelling.mapPartOf.value("rect", nlohmann::json()));
        if (!isOnSomething)
        {
            Contexts::Get<CommandRegistry>()->Execute("show_modelling_panel", {{"step", ""}}, "click");
        }
    }

    // The pointer and the Scene camera: the window keeps it from the camera
    // but where the stage is, and its button.
    sidePanelCards.resize(coversBefore);
    if (hasStage && !modelling.hasOpenPicture)
    {
        auto cover = [this](float x, float y, float width, float height)
        {
            if (width > 0.0f && height > 0.0f)
            {
                sidePanelCards.push_back({x, y, width, height});
            }
        };
        float windowHeight = (float)win_h;
        cover(0.0f, 0.0f, window, stage.y);
        cover(0.0f, stage.y + stage.w, window, windowHeight - (stage.y + stage.w));
        cover(0.0f, stage.y, stage.x, stage.w);
        cover(stage.x + stage.z, stage.y, window - (stage.x + stage.z), stage.w);
        const glm::vec4& button = modelling.stageButtonRect;
        cover(button.x, button.y, button.z, button.w);
    }
    else
    {
        // No stage: the game is drawn nowhere, and the whole window keeps
        // the pointer from the Scene camera, where the viewport last was.
        sidePanelCards.push_back({0.0f, 0.0f, window, (float)win_h});
    }

    if (pressedEscape && modelling.hasOpenPicture)
    {
        Contexts::Get<CommandRegistry>()->Execute("show_modelling_panel", {{"picture", ""}}, "key Escape");
    }
    else if (pressedEscape && isLaidOver)
    {
        Contexts::Get<CommandRegistry>()->Execute("show_modelling_panel", {{"stage", "card"}}, "key Escape");
    }
    else if (pressedEscapeAnywhere && hasForm && !modelling.hasOpenPicture && !isLaidOver)
    {
        // A form is put away by Escape even from its fields.
        PressModelling({{"kind", "cancel"}});
    }
    else if (pressedEscape && hasCard)
    {
        Contexts::Get<CommandRegistry>()->Execute("show_modelling_panel", {{"step", ""}}, "key Escape");
    }
    else if (pressedEscape && isGraph && !modelling.graphCard.empty())
    {
        Contexts::Get<CommandRegistry>()->Execute("show_modelling_panel", {{"graphCard", ""}}, "key Escape");
    }
    else if (pressedEscape && isGraph && !modelling.graphSelected.empty())
    {
        Contexts::Get<CommandRegistry>()->Execute("show_modelling_panel", {{"graphSelected", nlohmann::json::array()}},
                                                  "key Escape");
    }
    else if (pressedEscape && !modelling.enteredPart.empty() && modelling.enteredPart == modelling.chosenObject)
    {
        // Out of a part entered from its set's graph, back to that graph (D42).
        Contexts::Get<CommandRegistry>()->Execute("show_modelling_panel", {{"leave", true}}, "key Escape");
    }
    else if (pressedEscape && isGraph)
    {
        // Out of the graph, back to the object's steps.
        Contexts::Get<CommandRegistry>()->Execute("show_modelling_panel", {{"graph", false}}, "key Escape");
    }
    else if (pressedEscape && isObjectsMap)
    {
        Contexts::Get<CommandRegistry>()->Execute("show_flow", nlohmann::json::object(), "key Escape");
    }
    else if (pressedEscape)
    {
        // Up a level: a part to its set, anything else to the objects' map.
        std::string up;
        for (const nlohmann::json& object : modelling.objects)
        {
            if (StringOf(object, "name") == modelling.chosenObject)
            {
                up = StringOf(object, "parent");
            }
        }
        Contexts::Get<CommandRegistry>()->Execute("show_modelling_panel", {{"object", up}}, "key Escape");
    }

    double milliseconds =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - drawStart).count();
    if (modelling.drawMilliseconds.size() < 60)
    {
        modelling.drawMilliseconds.push_back(milliseconds);
    }
    else
    {
        modelling.drawMilliseconds[modelling.drawMillisecondsNext] = milliseconds;
    }
    modelling.drawMillisecondsNext = (modelling.drawMillisecondsNext + 1) % 60;
}

void EditorUIProjectScene::DrawModellingObjectsMap(float x, float width, float top, float bottom)
{
    // The objects' map (project-flow.md M6 a, D15): every object of the
    // pipeline a node, as the project's map draws its nodes. Those under way
    // large in a row with + New beside them, those placed small in rows under
    // them, a set's parts folded into its node and drawn as a stack with
    // their number, and an Assets node at the right, where a placed model
    // goes. A node's click opens its object's own step map.
    modelling.objectsNodes = nlohmann::json::array();
    modelling.objectsExtras = nlohmann::json::object();
    modelling.objectsShortened = 0;
    modelling.drawnRows = 0;
    float labelScale = Theme::LabelScale;
    float smallScale = Theme::LabelScale * 0.85f;
    float titleScale = Theme::LabelScale * 1.3f;
    float inset = Theme::CardPadding() + 6.0f;
    glm::vec4 dim = WithAlpha(Theme::TextGray, 0.7f);
    auto text = [&](const std::string& said, float at, float centreY, float scale, const glm::vec4& color, float room)
    {
        if (room <= 0.0f || said.empty())
        {
            return 0.0f;
        }
        std::string shown = said;
        if (BendGUI::GetTextWidth(said, scale) > room)
        {
            std::vector<std::string> cut = BendGUI::WrapText(said, room, scale, BendGUI::TextWrapMode::Ellipsis);
            shown = cut.empty() ? std::string() : cut.front();
            modelling.objectsShortened++;
        }
        BendGUI::DrawText(shown, at, BendGUI::GetCenteredTextBaseline(centreY, scale), scale, color);
        return BendGUI::GetTextWidth(shown, scale);
    };

    // The nodes: an object that is no listed set's part, its parts counted;
    // each placed, or under way with its word. A set is under way while one
    // of its parts is, and then says that part's word.
    std::vector<std::string> changing = ModellingChangingNow();
    const nlohmann::json& objects = modelling.objects;
    std::set<std::string> names;
    for (const nlohmann::json& object : objects)
    {
        names.insert(StringOf(object, "name"));
    }
    struct Node
    {
        size_t index = 0;
        size_t parts = 0;
        std::string state;
        std::string word;
        glm::vec4 color = glm::vec4(1.0f);
    };
    std::vector<Node> going;
    std::vector<Node> placed;
    size_t waitingCount = 0;
    size_t workingCount = 0;
    size_t failedCount = 0;
    for (size_t index = 0; index < objects.size(); ++index)
    {
        const nlohmann::json& object = objects[index];
        std::string parent = StringOf(object, "parent");
        if (!parent.empty() && names.count(parent) > 0)
        {
            continue;
        }
        Node node;
        node.index = index;
        node.word = ModellingObjectWord(object, changing, node.color, node.state);
        std::string name = StringOf(object, "name");
        for (const nlohmann::json& part : objects)
        {
            if (StringOf(part, "parent") != name)
            {
                continue;
            }
            node.parts++;
            glm::vec4 partColor;
            std::string partState;
            std::string partWord = ModellingObjectWord(part, changing, partColor, partState);
            if (node.state == "placed" && partState != "placed")
            {
                std::string partTitle = StringOf(part, "title");
                node.word = (partTitle.empty() ? StringOf(part, "name") : partTitle) + ": " + partWord;
                node.state = partState.empty() ? "next" : partState;
                node.color = partColor;
            }
        }
        if (node.state == "placed")
        {
            placed.push_back(node);
            continue;
        }
        waitingCount += node.state == "waiting" ? 1 : 0;
        workingCount += node.state == "working" ? 1 : 0;
        failedCount += node.state == "failed" ? 1 : 0;
        going.push_back(node);
    }

    float height = bottom - top;
    BeginSidePanelCard(x, top, width, height);
    modelling.objectsMapRect = glm::vec4(x, top, width, height);
    DrawDottedGround(x, top, width, height);

    // The heading: the Modelling node's name (D18), then what waits, works,
    // failed and is placed, each with its dot; or why the list could not be
    // read.
    float left = x + inset;
    float innerWidth = width - inset * 2.0f;
    std::string heading = "Modelling";
    for (const ProjectFlow::Node& node : flow.nodes)
    {
        if (node.id == ModellingFlowNode() && !node.name.empty())
        {
            heading = node.name;
        }
    }
    text(heading, left, top + inset + 13.0f, titleScale, Theme::TextLightGray, innerWidth);
    float summaryY = top + inset + 26.0f + 9.0f;
    nlohmann::json summary = nlohmann::json::array();
    if (!modelling.listProblem.empty())
    {
        text(modelling.listProblem, left, summaryY, smallScale, Theme::StatusDown, innerWidth);
        summary.push_back(modelling.listProblem);
    }
    else if (!modelling.hasList)
    {
        text("reading...", left, summaryY, smallScale, dim, innerWidth);
        summary.push_back("reading...");
    }
    else
    {
        std::vector<std::pair<std::string, glm::vec4>> parts;
        if (waitingCount > 0)
        {
            parts.push_back({std::to_string(waitingCount) + " wait for you", Theme::StatusWaiting});
        }
        if (workingCount > 0)
        {
            parts.push_back({std::to_string(workingCount) + " working", Theme::AppSign});
        }
        if (failedCount > 0)
        {
            parts.push_back({std::to_string(failedCount) + " failed", Theme::StatusDown});
        }
        size_t otherCount = going.size() - waitingCount - workingCount - failedCount;
        if (otherCount > 0)
        {
            parts.push_back({std::to_string(otherCount) + " under way", Theme::TextGray});
        }
        parts.push_back({std::to_string(placed.size()) + " placed in the game", Theme::StatusConnected});
        float partX = left;
        for (const auto& [said, color] : parts)
        {
            const float dot = 7.0f;
            BendGUI::DrawPanel(partX, summaryY - dot * 0.5f, dot, dot, color, dot * 0.5f);
            partX += dot + 6.0f;
            partX += text(said, partX, summaryY, smallScale, Theme::TextGray, left + innerWidth - partX) + 16.0f;
            summary.push_back(said);
        }
    }
    modelling.objectsExtras["summary"] = summary;

    // The sizes: large nodes for the work under way, small ones for what is
    // placed, each a picture a little wider than tall, its title and a line
    // of its word and step dots; the Assets node at the right of the rows.
    const float gap = 14.0f;
    const float nodePadding = 6.0f;
    const float lineStep = 17.0f;
    const float pictureGap = 6.0f;
    const float assetsWidth = 170.0f;
    const float assetsGap = 60.0f;
    float rowsRight = left + innerWidth - assetsWidth - assetsGap;
    float bigWidth = std::clamp(std::round(innerWidth * 0.2f), 200.0f, 360.0f);
    bigWidth = std::min(bigWidth, std::max(rowsRight - left, 120.0f));
    float smallWidth = std::clamp(std::round(innerWidth * 0.125f), 156.0f, 230.0f);
    float bigPicture = std::round((bigWidth - nodePadding * 2.0f) * 0.56f);
    float smallPicture = std::round((smallWidth - nodePadding * 2.0f) * 0.5f);
    float bigHeight = nodePadding * 2.0f + bigPicture + pictureGap + lineStep * 2.0f;
    float smallHeight = nodePadding * 2.0f + smallPicture + pictureGap + lineStep * 2.0f;
    float newWidth = std::round(smallWidth * 0.8f);
    const float labelHeight = 22.0f;
    const float groupGap = 26.0f;

    // Where each node stands, from the top of what scrolls: rows that wrap
    // at the room left of the Assets node.
    struct Placed
    {
        const Node* node = nullptr;
        glm::vec4 rect;
        bool isLarge = false;
    };
    std::vector<Placed> laid;
    float cursor = 0.0f;
    float goingLabelY = cursor;
    cursor += labelHeight;
    float rowX = left;
    float goingTop = cursor;
    for (const Node& node : going)
    {
        if (rowX > left && rowX + bigWidth > rowsRight)
        {
            rowX = left;
            cursor += bigHeight + gap;
        }
        laid.push_back({&node, glm::vec4(rowX, cursor, bigWidth, bigHeight), true});
        rowX += bigWidth + gap;
    }
    if (rowX > left && rowX + newWidth > rowsRight)
    {
        rowX = left;
        cursor += bigHeight + gap;
    }
    glm::vec4 newRect(rowX, cursor, newWidth, bigHeight);
    cursor += bigHeight + groupGap;
    float placedLabelY = cursor;
    cursor += labelHeight;
    float placedTop = cursor;
    rowX = left;
    float firstRowEnd = left;
    float firstRowTop = cursor;
    for (const Node& node : placed)
    {
        if (rowX > left && rowX + smallWidth > rowsRight)
        {
            rowX = left;
            cursor += smallHeight + gap;
        }
        laid.push_back({&node, glm::vec4(rowX, cursor, smallWidth, smallHeight), false});
        if (cursor == firstRowTop)
        {
            firstRowEnd = rowX + smallWidth;
        }
        rowX += smallWidth + gap;
    }
    cursor += placed.empty() ? 0.0f : smallHeight;
    float contentHeight = cursor + inset;
    glm::vec4 assetsRect(left + innerWidth - assetsWidth, placedTop, assetsWidth, smallHeight);
    (void)goingTop;

    // What scrolls: everything under the heading.
    float viewTop = top + inset + 26.0f + 18.0f + 16.0f;
    float viewHeight = bottom - viewTop;
    modelling.objectsScroll = std::clamp(modelling.objectsScroll, std::min(viewHeight - contentHeight, 0.0f), 0.0f);
    BendGUI::BeginScrollView(x, viewTop, width, viewHeight, modelling.objectsScroll, contentHeight);
    bool isPointerOverMap = BendGUI::IsPointerOver(x, viewTop, width, viewHeight);
    float shift = viewTop + modelling.objectsScroll;
    auto at = [&](const glm::vec4& rect) { return glm::vec4(rect.x, rect.y + shift, rect.z, rect.w); };
    auto rectJson = [](const glm::vec4& rect) { return nlohmann::json::array({rect.x, rect.y, rect.z, rect.w}); };

    text(going.empty() ? "under way: none, every object is placed" : "under way", left,
         goingLabelY + shift + labelHeight * 0.5f, smallScale, dim, innerWidth);
    text("placed in the game", left, placedLabelY + shift + labelHeight * 0.5f, smallScale, dim, innerWidth);

    // The edges, under the nodes: the placed flow into Assets; what is under
    // way goes there on the user's word, dashed.
    nlohmann::json edges = nlohmann::json::array();
    glm::vec4 assets = at(assetsRect);
    glm::vec4 madeNew = at(newRect);
    if (!placed.empty())
    {
        glm::vec2 start(firstRowEnd, assets.y + assets.w * 0.5f);
        glm::vec2 end(assets.x, assets.y + assets.w * 0.5f);
        BendGUI::DrawCurve(start, start, end, end, 1.4f, Theme::BorderLight);
        BendGUI::DrawPanel(end.x - 2.6f, end.y - 2.6f, 5.2f, 5.2f, Theme::BorderLight, 2.6f);
        float wordWidth = BendGUI::GetTextWidth("placed", smallScale);
        text("placed", (start.x + end.x - wordWidth) * 0.5f, start.y - 9.0f, smallScale, dim, end.x - start.x);
        edges.push_back({{"from", "placed"}, {"to", "assets"}, {"dashed", false}});
    }
    {
        glm::vec2 start(madeNew.x + madeNew.z, madeNew.y + madeNew.w * 0.5f);
        glm::vec2 end(assets.x + assets.z * 0.5f, assets.y);
        float reach = std::max(std::abs(end.x - start.x) * 0.6f, 40.0f);
        BendGUI::DrawCurve(start, start + glm::vec2(reach, 0.0f), end - glm::vec2(0.0f, std::abs(end.y - start.y) * 0.6f),
                           end, 1.4f, Theme::BorderLight, 3.0f, 5.0f);
        BendGUI::DrawPanel(end.x - 2.6f, end.y - 2.6f, 5.2f, 5.2f, Theme::BorderLight, 2.6f);
        const std::string onWord = "on your yes";
        text(onWord, start.x + 14.0f, start.y - 9.0f, smallScale, dim,
             std::max(end.x - start.x - 28.0f, 0.0f));
        edges.push_back({{"from", "under way"}, {"to", "assets"}, {"dashed", true}});
    }
    modelling.objectsExtras["edges"] = edges;

    // The nodes.
    std::string clicked;
    for (const Placed& item : laid)
    {
        const Node& node = *item.node;
        const nlohmann::json& object = objects[node.index];
        std::string name = StringOf(object, "name");
        glm::vec4 rect = at(item.rect);
        bool isSeen = rect.y + rect.w > viewTop && rect.y < viewTop + viewHeight;
        nlohmann::json shown = {{"name", name},
                                {"rect", rectJson(rect)},
                                {"group", item.isLarge ? "under way" : "placed"},
                                {"state", node.state},
                                {"word", node.word},
                                {"parts", node.parts},
                                {"dots", object.value("steps", nlohmann::json::array()).size()}};
        if (!isSeen)
        {
            shown["seen"] = false;
            modelling.objectsNodes.push_back(shown);
            continue;
        }
        ++modelling.drawnRows;
        glm::vec4 stroke = Theme::Border;
        float strokeWidth = Theme::StrokeRegular;
        if (node.state == "waiting")
        {
            stroke = Theme::StatusWaiting;
            strokeWidth = 1.5f;
        }
        else if (node.state == "failed")
        {
            stroke = Theme::StatusDown;
            strokeWidth = 1.5f;
        }
        else if (node.state == "working")
        {
            stroke = Theme::AppSign;
            strokeWidth = 1.5f;
        }
        if (BendGUI::DrawButton(rect.x, rect.y, rect.z, rect.w, Theme::Button, Theme::ButtonHover, Theme::RadiusButton,
                                strokeWidth, stroke) &&
            isPointerOverMap)
        {
            clicked = name;
        }

        // Its look, a stack behind it for a set, with its parts' number.
        float pictureHeight = item.isLarge ? bigPicture : smallPicture;
        float pictureX = rect.x + nodePadding;
        float pictureY = rect.y + nodePadding;
        float pictureWidth = rect.z - nodePadding * 2.0f;
        if (node.parts > 0)
        {
            const float step = 3.0f;
            BendGUI::DrawPanel(pictureX + step * 2.0f, pictureY, pictureWidth - step * 2.0f, pictureHeight - step * 2.0f,
                               WithAlpha(Theme::BorderLight, 0.6f), Theme::RadiusButtonSmall);
            BendGUI::DrawPanel(pictureX + step, pictureY + step, pictureWidth - step * 2.0f, pictureHeight - step * 2.0f,
                               Theme::BorderLight, Theme::RadiusButtonSmall);
            pictureY += step * 2.0f;
            pictureWidth -= step * 2.0f;
            pictureHeight -= step * 2.0f;
        }
        // Its model as it is now, drawn by the engine (modelling-pipeline.md
        // M6), once there is one and it has been drawn; its look until then.
        const nlohmann::json look = object.value("look", nlohmann::json());
        std::string lookRelative = look.is_object() ? StringOf(look, "path") : "";
        std::string render = ModellingRenderFor(name);
        bool isLookShown = false;
        bool isRenderShown = false;
        if (!render.empty())
        {
            const nlohmann::json model = object.value("model", nlohmann::json());
            isRenderShown = DrawModellingThumb(render, model.contains("version") ? model["version"].dump() : "0",
                                               false, pictureX, pictureY, pictureWidth, pictureHeight);
        }
        if (!isRenderShown && !lookRelative.empty())
        {
            std::string root = object.contains("where") ? StringOf(object["where"], "root") : "";
            isLookShown = DrawModellingThumb(root + "/" + lookRelative,
                                             look.contains("version") ? look["version"].dump() : "0", false, pictureX,
                                             pictureY, pictureWidth, pictureHeight);
        }
        else if (!isRenderShown)
        {
            BendGUI::DrawPanel(pictureX, pictureY, pictureWidth, pictureHeight, Theme::SceneBackground,
                               Theme::RadiusButtonSmall);
        }
        shown["look"] = lookRelative;
        shown["lookShown"] = isLookShown;
        shown["render"] = render;
        shown["renderShown"] = isRenderShown;
        if (node.parts > 0)
        {
            std::string count = std::to_string(node.parts) + (node.parts == 1 ? " part" : " parts");
            float badgeScale = smallScale * 0.95f;
            float badgeHeight = 15.0f;
            float badgeWidth = BendGUI::GetTextWidth(count, badgeScale) + 10.0f;
            float badgeX = pictureX + pictureWidth - badgeWidth - 4.0f;
            float badgeY = pictureY + pictureHeight - badgeHeight - 4.0f;
            BendGUI::DrawPanel(badgeX, badgeY, badgeWidth, badgeHeight, WithAlpha(Theme::Background, 0.9f),
                               Theme::RadiusButtonSmall);
            BendGUI::DrawText(count, badgeX + 5.0f, BendGUI::GetCenteredTextBaseline(badgeY + badgeHeight * 0.5f, badgeScale),
                              badgeScale, Theme::TextLightGray);
            shown["partsBadge"] = {badgeX, badgeY, badgeWidth, badgeHeight};
        }

        // Its title, then its word and its step dots at the right.
        float textX = rect.x + nodePadding + 3.0f;
        float room = rect.z - nodePadding * 2.0f - 6.0f;
        float firstLine = rect.y + nodePadding + (item.isLarge ? bigPicture : smallPicture) + pictureGap + lineStep * 0.5f;
        float secondLine = firstLine + lineStep;
        std::string title = StringOf(object, "title");
        text(title.empty() ? name : title, textX, firstLine, labelScale, Theme::TextLightGray, room);
        const nlohmann::json steps = object.value("steps", nlohmann::json::array());
        float dotSize = item.isLarge ? 6.0f : 5.0f;
        float dotGap = item.isLarge ? 2.0f : 1.6f;
        float dotsWidth = steps.size() * (dotSize + dotGap) - dotGap;
        float dotX = textX + room - dotsWidth;
        for (const nlohmann::json& step : steps)
        {
            DrawConditionDot(dotX, secondLine - dotSize * 0.5f, dotSize, StringOf(step, "condition"));
            dotX += dotSize + dotGap;
        }
        text(node.word, textX, secondLine, smallScale, node.color, room - dotsWidth - Theme::TextInset);
        modelling.objectsNodes.push_back(shown);
    }

    // + New: an object made from its brief (M4 c); its form opens in a card
    // beside it (M6 c).
    bool isMaking = modelling.form == ModellingPanel::Form::Object;
    bool isNewHovered = false;
    if (BendGUI::DrawButton(madeNew.x, madeNew.y, madeNew.z, madeNew.w, glm::vec4(0.0f), Theme::Button, Theme::RadiusButton,
                            Theme::StrokeRegular, isMaking ? Theme::Selection : Theme::BorderLight, &isNewHovered) &&
        isPointerOverMap)
    {
        PressModelling({{"kind", isMaking ? "cancel" : "new"}});
    }
    {
        float centreX = madeNew.x + madeNew.z * 0.5f;
        float centreY = madeNew.y + madeNew.w * 0.5f;
        const std::string plus = "+";
        const std::string newWord = "New object";
        const std::string newSays = "a brief first";
        float plusScale = titleScale * 1.2f;
        BendGUI::DrawText(plus, centreX - BendGUI::GetTextWidth(plus, plusScale) * 0.5f,
                          BendGUI::GetCenteredTextBaseline(centreY - 18.0f, plusScale), plusScale, Theme::TextGray);
        text(newWord, centreX - std::min(BendGUI::GetTextWidth(newWord, labelScale), madeNew.z - 12.0f) * 0.5f, centreY + 4.0f,
             labelScale, isNewHovered ? glm::vec4(Theme::TextLightGray) : glm::vec4(Theme::TextGray), madeNew.z - 12.0f);
        text(newSays, centreX - std::min(BendGUI::GetTextWidth(newSays, smallScale), madeNew.z - 12.0f) * 0.5f,
             centreY + 20.0f, smallScale, dim, madeNew.z - 12.0f);
    }
    modelling.objectsExtras["new"] = rectJson(madeNew);

    // Assets: where a placed model goes; a click opens its node's card on
    // the project's map.
    bool isAssetsHovered = false;
    if (BendGUI::DrawButton(assets.x, assets.y, assets.z, assets.w, Theme::Button, Theme::ButtonHover, Theme::RadiusButton,
                            Theme::StrokeRegular, Theme::Border, &isAssetsHovered) &&
        isPointerOverMap)
    {
        clicked = "\nassets";
    }
    {
        float headY = assets.y + 10.0f + 8.0f;
        text("Assets", assets.x + 12.0f, headY, labelScale, Theme::TextLightGray, assets.z - 24.0f);
        const std::string count = std::to_string(placed.size());
        float bigScale = titleScale * 1.15f;
        BendGUI::DrawText(count, assets.x + 12.0f, BendGUI::GetCenteredTextBaseline(headY + 26.0f, bigScale), bigScale,
                          Theme::TextLightGray);
        float countWidth = BendGUI::GetTextWidth(count, bigScale);
        text(placed.size() == 1 ? "model placed" : "models placed", assets.x + 12.0f + countWidth + 6.0f, headY + 27.0f,
             smallScale, Theme::TextGray, assets.z - 30.0f - countWidth);
        text("in the project's assets", assets.x + 12.0f, headY + 50.0f, smallScale, dim, assets.z - 24.0f);
    }
    modelling.objectsExtras["assets"] = rectJson(assets);
    BendGUI::EndScrollView();
    EndSidePanelCard();
    modelling.objectsExtras["contentHeight"] = contentHeight;
    modelling.objectsExtras["viewHeight"] = viewHeight;
    modelling.objectsExtras["scroll"] = modelling.objectsScroll;

    if (clicked == "\nassets")
    {
        Contexts::Get<CommandRegistry>()->Execute("open_node", {{"node", "assets"}}, "click");
    }
    else if (!clicked.empty())
    {
        Contexts::Get<CommandRegistry>()->Execute("show_modelling_panel", {{"object", clicked}}, "click");
    }
}

std::vector<std::string> EditorUIProjectScene::ModellingChangingNow() const
{
    std::vector<std::string> changing = ModellingObjectsBeingChanged(modelling.node);
    for (const ModellingPanel::Press& press : modelling.presses)
    {
        if (!press.reply.IsDone())
        {
            changing.push_back(press.object);
        }
    }
    return changing;
}

std::string EditorUIProjectScene::ModellingObjectWord(const nlohmann::json& object, const std::vector<std::string>& changing,
                                                      glm::vec4& color, std::string& state)
{
    // What the list and the step map say of an object: changing, a step
    // failed or to mend, a step waiting on the user, placed, or its next.
    std::string next = StringOf(object, "next");
    color = Theme::TextGray;
    state.clear();
    if (std::find(changing.begin(), changing.end(), StringOf(object, "name")) != changing.end())
    {
        color = Theme::AppSign;
        state = "working";
        return "changing";
    }
    // A step failed, or sent back to be mended.
    for (const nlohmann::json& step : object.value("steps", nlohmann::json::array()))
    {
        std::string condition = StringOf(step, "condition");
        if (condition == "failed" || condition == "rejected")
        {
            color = Theme::StatusDown;
            state = "failed";
            return StringOf(step, "step") + (condition == "failed" ? " failed" : " to mend");
        }
    }
    if (ModellingWaitsOnUser(object))
    {
        color = Theme::StatusWaiting;
        state = "waiting";
        return next + " waits";
    }
    if (ModellingHasPassed(object, "place"))
    {
        state = "placed";
        return "placed";
    }
    return next.empty() ? "done" : "next: " + next;
}

float EditorUIProjectScene::DrawModellingStepMap(float x, float width, float top, float bottom)
{
    // The chosen object's steps as the project's map draws its nodes
    // (project-flow.md M5 a, D13): a card a step, the first row left to
    // right and the rest back under it, linked in their order, the step
    // that waits on the user ringed, each with its picture (M5 b). Across
    // the window, its cards grown to it (M6 b); a step's card opens over it
    // beside its node (M6 c).
    modelling.mapCards = nlohmann::json::array();
    modelling.mapEdges = nlohmann::json::array();
    modelling.mapPartOf = nlohmann::json::object();
    modelling.mapShortened = 0;
    float labelScale = Theme::LabelScale;
    float smallScale = Theme::LabelScale * 0.85f;
    float titleScale = Theme::LabelScale * 1.3f;
    float inset = Theme::CardPadding() + 6.0f;
    glm::vec4 dim = Theme::TextGray;
    dim.a *= 0.7f;
    auto text = [&](const std::string& said, float at, float centreY, float scale, const glm::vec4& color, float room)
    {
        std::string shown = said;
        if (room <= 0.0f)
        {
            return;
        }
        if (BendGUI::GetTextWidth(said, scale) > room)
        {
            std::vector<std::string> cut = BendGUI::WrapText(said, room, scale, BendGUI::TextWrapMode::Ellipsis);
            shown = cut.empty() ? std::string() : cut.front();
            modelling.mapShortened++;
        }
        BendGUI::DrawText(shown, at, BendGUI::GetCenteredTextBaseline(centreY, scale), scale, color);
    };

    // The object as the list read it, and as its own reading says it once
    // that has landed (the steps' words are the reading's).
    const nlohmann::json* row = nullptr;
    for (const nlohmann::json& object : modelling.objects)
    {
        if (StringOf(object, "name") == modelling.chosenObject)
        {
            row = &object;
        }
    }
    bool hasDetail = modelling.hasDetail && StringOf(modelling.detail, "name") == modelling.chosenObject;
    const nlohmann::json& source = hasDetail ? modelling.detail : (row != nullptr ? *row : nlohmann::json::object());
    nlohmann::json steps = source.value("steps", nlohmann::json::array());
    // The breakdown is the first of the build's inside (combined-modelling.md
    // D41): no card of its own, its state said on the build's, its card
    // opened beside the build's node.
    nlohmann::json breakdownStep;
    for (size_t index = 0; index < steps.size(); ++index)
    {
        if (StringOf(steps[index], "step") == "breakdown")
        {
            breakdownStep = steps[index];
            steps.erase(index);
            break;
        }
    }

    if (modelling.chosenObject.empty() || steps.empty())
    {
        std::string said = modelling.chosenObject.empty() ? "Choose an object: its steps show here."
                                                          : "Reading " + modelling.chosenObject + "...";
        float height = inset * 2.0f + 20.0f;
        BeginSidePanelCard(x, top, width, height);
        text(said, x + inset, top + height * 0.5f, labelScale, Theme::TextGray, width - inset * 2.0f);
        EndSidePanelCard();
        modelling.mapRect = glm::vec4(x, top, width, height);
        return top + height;
    }

    std::vector<std::string> changing = ModellingChangingNow();
    bool isChanging = std::find(changing.begin(), changing.end(), modelling.chosenObject) != changing.end();
    std::string next = StringOf(source, "next");
    glm::vec4 wordColor;
    std::string objectState;
    std::string objectWord =
        ModellingObjectWord(row != nullptr ? *row : source, changing, wordColor, objectState);

    // The cards' size (M6 b): as wide as the map lets a row of them be, up
    // to 300 points, and as tall as two rows let them stand, their pictures
    // five to three.
    size_t count = steps.size();
    size_t firstCount = (count + 1) / 2;
    // The first row ends at the close-ups, the second begins at the build
    // (G88 a's split made it twelve, the breakdown inside the build eleven).
    for (size_t index = 0; index < count; ++index)
    {
        if (StringOf(steps[index], "step") == "closeups" && index + 1 < count)
        {
            firstCount = index + 1;
        }
    }
    const float gap = 14.0f;
    const float rowGap = 28.0f;
    float innerWidth = width - inset * 2.0f;
    float cardWidth = std::min(300.0f, (innerWidth - gap * (float)(firstCount - 1)) / (float)firstCount);
    // Each card its step's picture (M5 b), a little wider than tall, then
    // its name and its word.
    const float cardPadding = 7.0f;
    const float lineStep = 16.0f;
    const float pictureGap = 5.0f;
    float headingHeight = 26.0f + 18.0f + 16.0f;
    float height = bottom - top;
    const float cardText = cardPadding * 2.0f + pictureGap + lineStep * 2.0f;
    // A set's parts (combined-modelling.md D38) are nodes of its build's
    // graph, each opening into its own work there, and not rows here: the
    // heading counts them, the build's node says how many are built, and
    // its card lists each one's steps.
    nlohmann::json partNames = row != nullptr ? row->value("parts", nlohmann::json::array())
                                              : source.value("parts", nlohmann::json::array());
    int partsCount = 0;
    int partsBuilt = 0;
    if (StringOf(source, "parent").empty() && partNames.is_array())
    {
        for (const nlohmann::json& partName : partNames)
        {
            if (!partName.is_string())
            {
                continue;
            }
            partsCount++;
            for (const nlohmann::json& object : modelling.objects)
            {
                if (StringOf(object, "name") == partName.get<std::string>() && ModellingHasPassed(object, "build"))
                {
                    partsBuilt++;
                }
            }
        }
    }
    float tallest = (height - inset * 2.0f - headingHeight - rowGap) * 0.5f - cardText;
    float pictureHeight = std::round(std::max(std::min((cardWidth - cardPadding * 2.0f) * 0.6f, tallest), 44.0f));
    // A picture held lower by the height keeps the card from growing wider
    // than its picture reads.
    cardWidth = std::max(std::min(cardWidth, std::round(pictureHeight / 0.6f + cardPadding * 2.0f)),
                         std::min(cardWidth, 120.0f));
    float cardHeight = cardText + pictureHeight;
    // The rows centred in a map wider than they are, the heading over them.
    float rowsWidth = cardWidth * (float)firstCount + gap * (float)(firstCount - 1);
    float cardsLeft = x + inset + std::max((innerWidth - rowsWidth) * 0.5f, 0.0f);
    float headingRoom = std::min(innerWidth, rowsWidth);

    BeginSidePanelCard(x, top, width, height);
    modelling.mapRect = glm::vec4(x, top, width, height);
    DrawDottedGround(x, top, width, height);

    // The heading: the object's title, then its name and its word.
    std::string title = StringOf(source, "title");
    text(title.empty() ? modelling.chosenObject : title, cardsLeft, top + inset + 13.0f, titleScale, Theme::TextLightGray,
         headingRoom);
    std::string about = modelling.chosenObject + " - ";
    float aboutY = top + inset + 26.0f + 9.0f;
    float aboutX = cardsLeft;
    // A part's heading leads back to its set (M5 d): "part of" and the
    // set's title, a click choosing it; a set's says how many parts.
    std::string parentName = StringOf(source, "parent");
    std::string partOfClicked;
    if (!parentName.empty())
    {
        std::string parentTitle = parentName;
        for (const nlohmann::json& object : modelling.objects)
        {
            if (StringOf(object, "name") == parentName && !StringOf(object, "title").empty())
            {
                parentTitle = StringOf(object, "title");
            }
        }
        const std::string lead = "part of ";
        float leadWidth = BendGUI::GetTextWidth(lead, smallScale);
        float linkWidth = std::min(BendGUI::GetTextWidth(parentTitle, smallScale), std::max(headingRoom * 0.5f, 40.0f));
        text(lead, aboutX, aboutY, smallScale, dim, headingRoom);
        float linkX = aboutX + leadWidth;
        bool isLinkHovered = false;
        if (BendGUI::DrawButton(linkX - 2.0f, aboutY - 8.0f, linkWidth + 4.0f, 16.0f, glm::vec4(0.0f), glm::vec4(0.0f),
                                Theme::RadiusButtonSmall, 0.0f, Theme::Border, &isLinkHovered))
        {
            partOfClicked = parentName;
        }
        glm::vec4 linkColor = isLinkHovered ? glm::vec4(Theme::TextLightGray) : glm::vec4(Theme::TextGray);
        text(parentTitle, linkX, aboutY, smallScale, linkColor, linkWidth);
        BendGUI::DrawPanel(linkX, aboutY + 6.0f, linkWidth, 1.0f, WithAlpha(linkColor, 0.6f));
        modelling.mapPartOf = {{"name", parentName}, {"rect", {linkX - 2.0f, aboutY - 8.0f, linkWidth + 4.0f, 16.0f}}};
        const std::string between = "  -  ";
        aboutX = linkX + linkWidth + BendGUI::GetTextWidth(between, smallScale);
        text(between, linkX + linkWidth, aboutY, smallScale, dim, headingRoom);
    }
    else if (partsCount > 0)
    {
        about = "a set of " + std::to_string(partsCount) + (partsCount == 1 ? " part - " : " parts - ") + about;
    }
    float aboutRoom = headingRoom - (aboutX - cardsLeft);
    float aboutWidth = BendGUI::GetTextWidth(about, smallScale);
    text(about, aboutX, aboutY, smallScale, dim, aboutRoom);
    text(objectWord, aboutX + aboutWidth, aboutY, smallScale, wordColor, aboutRoom - aboutWidth);

    // Where each card stands.
    float cardsTop = top + inset + headingHeight;
    float secondTop = cardsTop + cardHeight + rowGap;
    auto place = [&](size_t index)
    {
        size_t column = index < firstCount ? index : (firstCount - 1) - (index - firstCount);
        return glm::vec2(cardsLeft + (float)column * (cardWidth + gap), index < firstCount ? cardsTop : secondTop);
    };

    // Each card's state and word.
    struct Card
    {
        std::string step;
        std::string condition;
        std::string state;
        std::string word;
        glm::vec4 wordColor;
        std::string says;
    };
    std::vector<Card> cards;
    auto cardOf = [&](const nlohmann::json& step)
    {
        Card card;
        card.step = StringOf(step, "step");
        card.condition = StringOf(step, "condition");
        card.says = StringOf(step, "says");
        card.wordColor = dim;
        bool isNext = card.step == next;
        std::string gate = StringOf(step, "gate");
        if (card.condition == "passed")
        {
            card.state = "passed";
            card.word = "passed";
        }
        else if (card.condition == "failed" || card.condition == "rejected")
        {
            card.state = "failed";
            card.word = card.condition == "failed" ? "failed" : "to mend";
            card.wordColor = Theme::StatusDown;
        }
        else if (card.condition == "stale")
        {
            card.state = "stale";
            card.word = "stale";
            card.wordColor = Theme::StatusWaiting;
        }
        else if (card.condition == "absent")
        {
            card.state = "passed";
            card.word = "passed elsewhere";
        }
        else if (isNext && isChanging)
        {
            card.state = "working";
            card.word = "working";
            card.wordColor = Theme::AppSign;
        }
        else if (isNext && gate == "user" && step.value("made", false))
        {
            card.state = "waiting";
            card.word = "waits for you";
            card.wordColor = Theme::StatusWaiting;
        }
        else if (isNext)
        {
            card.state = "next";
            card.word = gate == "user" ? "next, to make" : "next";
            card.wordColor = Theme::TextGray;
        }
        else
        {
            card.state = "later";
            card.word = "";
        }
        return card;
    };
    for (const nlohmann::json& step : steps)
    {
        Card card = cardOf(step);
        if (card.step == "build" && breakdownStep.is_object())
        {
            // The breakdown inside it (D41): while it waits, fails or is
            // stale, the build's card says so in the breakdown's words and
            // ring, since the build waits on it.
            Card breakdown = cardOf(breakdownStep);
            bool isBreakdownSaid = breakdown.state == "waiting" || breakdown.state == "failed" ||
                                   breakdown.state == "stale" || breakdown.state == "working" ||
                                   breakdown.state == "next";
            if (isBreakdownSaid)
            {
                card.state = breakdown.state;
                card.word = "breakdown " + breakdown.word;
                card.wordColor = breakdown.wordColor;
            }
        }
        if (card.step == "build" && partsCount > 0)
        {
            // A set's build puts its parts together: how many are built.
            std::string built =
                std::to_string(partsBuilt) + " of " + std::to_string(partsCount) + (partsCount == 1 ? " part" : " parts") + " built";
            card.word = card.word.empty() ? built : card.word + " - " + built;
        }
        cards.push_back(card);
    }

    // The links, under the cards: each in the colour of the step it leads
    // into, dashed into one not made yet.
    for (size_t index = 0; index + 1 < cards.size(); ++index)
    {
        glm::vec2 from = place(index);
        glm::vec2 to = place(index + 1);
        glm::vec2 start;
        glm::vec2 end;
        if (index + 1 == firstCount)
        {
            start = from + glm::vec2(cardWidth * 0.5f, cardHeight);
            end = to + glm::vec2(cardWidth * 0.5f, 0.0f);
        }
        else if (index + 1 < firstCount)
        {
            start = from + glm::vec2(cardWidth, cardHeight * 0.5f);
            end = to + glm::vec2(0.0f, cardHeight * 0.5f);
        }
        else
        {
            start = from + glm::vec2(0.0f, cardHeight * 0.5f);
            end = to + glm::vec2(cardWidth, cardHeight * 0.5f);
        }
        const Card& into = cards[index + 1];
        glm::vec4 color = Theme::BorderLight;
        std::string colorName = "border";
        float dash = 0.0f;
        float dashGap = 0.0f;
        if (into.state == "waiting")
        {
            color = Theme::StatusWaiting;
            colorName = "waiting";
        }
        else if (into.state == "failed")
        {
            color = Theme::StatusDown;
            colorName = "failed";
        }
        else if (into.state == "working")
        {
            color = Theme::AppSign;
            colorName = "working";
        }
        else if (into.state == "later" || into.state == "next")
        {
            dash = 3.0f;
            dashGap = 5.0f;
        }
        BendGUI::DrawCurve(start, start, end, end, 1.4f, color, dash, dashGap);
        modelling.mapEdges.push_back({{"from", cards[index].step}, {"to", into.step}, {"color", colorName},
                                      {"dashed", dash > 0.0f}});
    }

    // The cards.
    bool isPointerOverMap = BendGUI::IsPointerOver(x, top, width, height);
    std::string clickedStep;
    for (size_t index = 0; index < cards.size(); ++index)
    {
        const Card& card = cards[index];
        glm::vec2 at = place(index);
        // The build's node is the breakdown's too (D41).
        bool isChosen = (card.step == modelling.chosenStep ||
                         (card.step == "build" && modelling.chosenStep == "breakdown")) &&
                        modelling.isStepCardOpen;
        glm::vec4 stroke = Theme::Border;
        float strokeWidth = Theme::StrokeRegular;
        if (card.state == "waiting")
        {
            stroke = Theme::StatusWaiting;
            strokeWidth = 1.5f;
        }
        else if (card.state == "failed")
        {
            stroke = Theme::StatusDown;
            strokeWidth = 1.5f;
        }
        else if (card.state == "working")
        {
            stroke = Theme::AppSign;
            strokeWidth = 1.5f;
        }
        if (isChosen)
        {
            stroke = Theme::Selection;
            strokeWidth = 1.5f;
        }
        glm::vec4 fill = isChosen ? Theme::ButtonHover : Theme::Button;
        if (BendGUI::DrawButton(at.x, at.y, cardWidth, cardHeight, fill, Theme::ButtonHover, Theme::RadiusButton, strokeWidth,
                                stroke) &&
            isPointerOverMap)
        {
            clickedStep = card.step;
        }
        bool isLater = card.state == "later";
        float textX = at.x + cardPadding;
        float room = cardWidth - cardPadding * 2.0f;

        // Its picture, or what the step does where it has none (a brief, a
        // model's steps until M5 c, a step not made).
        nlohmann::json picture = hasDetail ? ModellingStepPicture(steps[index]) : nlohmann::json();
        bool isPictureShown = false;
        if (picture.is_object())
        {
            isPictureShown = DrawModellingThumb(picture["path"].get<std::string>(), picture["version"].get<std::string>(),
                                                picture["review"].get<bool>(), textX, at.y + cardPadding, room,
                                                pictureHeight);
        }
        else
        {
            BendGUI::DrawPanel(textX, at.y + cardPadding, room, pictureHeight, Theme::SceneBackground,
                               Theme::RadiusButtonSmall);
            const float saysStep = 13.0f;
            float saysRoom = std::max(room - Theme::TextInset * 2.0f, 20.0f);
            size_t most = (size_t)std::max(1.0f, std::floor((pictureHeight - 8.0f) / saysStep));
            std::vector<std::string> says = BendGUI::WrapText(card.says, saysRoom, smallScale);
            if (says.size() > most)
            {
                std::string rest;
                for (size_t line = most - 1; line < says.size(); ++line)
                {
                    rest += (rest.empty() ? "" : " ") + says[line];
                }
                says.resize(most - 1);
                std::vector<std::string> cut = BendGUI::WrapText(rest, saysRoom, smallScale, BendGUI::TextWrapMode::Ellipsis);
                says.push_back(cut.empty() ? std::string() : cut.front());
            }
            glm::vec4 saysColor = dim;
            saysColor.a *= isLater ? 0.6f : 0.85f;
            float saysTop = at.y + cardPadding + 4.0f + saysStep * 0.5f;
            for (size_t line = 0; line < says.size(); ++line)
            {
                BendGUI::DrawText(says[line], textX + Theme::TextInset,
                                  BendGUI::GetCenteredTextBaseline(saysTop + saysStep * (float)line, smallScale),
                                  smallScale, saysColor);
            }
        }

        float firstY = at.y + cardPadding + pictureHeight + pictureGap + lineStep * 0.5f;
        DrawConditionDot(textX, firstY - 3.5f, 7.0f, card.condition);
        text(card.step, textX + 12.0f, firstY, labelScale, isLater ? dim : glm::vec4(Theme::TextLightGray), room - 12.0f);
        // A recipe's build step opens its graph (combined-modelling.md G3):
        // said at the right of its word, which keeps the room left of it.
        bool opensGraph = card.step == "build" && hasDetail && ModellingObjectHasRecipe();
        float wordRoom = room;
        if (opensGraph)
        {
            const std::string graphWord = "graph";
            float graphWidth = BendGUI::GetTextWidth(graphWord, smallScale);
            if (graphWidth + 8.0f < room)
            {
                text(graphWord, textX + room - graphWidth, firstY + lineStep, smallScale, Theme::TextLightGray, graphWidth);
                wordRoom = room - graphWidth - 8.0f;
            }
        }
        text(card.word, textX, firstY + lineStep, smallScale, card.wordColor, wordRoom);
        modelling.mapCards.push_back({{"step", card.step},
                                      {"rect", {at.x, at.y, cardWidth, cardHeight}},
                                      {"condition", card.condition},
                                      {"state", card.state},
                                      {"word", card.word},
                                      {"chosen", isChosen},
                                      {"picture", picture.is_object() ? picture["relative"] : nlohmann::json("")},
                                      {"pictureShown", isPictureShown},
                                      {"pictureRect", {textX, at.y + cardPadding, room, pictureHeight}},
                                      {"opensGraph", opensGraph},
                                      {"holds", card.step == "build" && breakdownStep.is_object()
                                                    ? nlohmann::json::array({"breakdown"})
                                                    : nlohmann::json::array()}});
    }

    EndSidePanelCard();
    if (clickedStep == "build" && hasDetail && ModellingObjectHasRecipe())
    {
        // A recipe's build step opens its graph (combined-modelling.md G3).
        Contexts::Get<CommandRegistry>()->Execute("show_modelling_panel", {{"graph", true}}, "click");
    }
    else if (!clickedStep.empty())
    {
        // A click on the step open shuts its card (M6 b, c), the build's
        // the breakdown's too (D41).
        bool isShut = (clickedStep == modelling.chosenStep ||
                       (clickedStep == "build" && modelling.chosenStep == "breakdown")) &&
                      modelling.isStepCardOpen;
        Contexts::Get<CommandRegistry>()->Execute("show_modelling_panel", {{"step", isShut ? "" : clickedStep}},
                                                  "click");
    }
    if (!partOfClicked.empty())
    {
        Contexts::Get<CommandRegistry>()->Execute("show_modelling_panel", {{"object", partOfClicked}}, "click");
    }
    return top + height;
}

void EditorUIProjectScene::LayOutModellingDetail(float textX, float textWidth)
{
    using Line = ModellingPanel::Line;
    float labelScale = Theme::LabelScale;
    float smallScale = Theme::LabelScale * 0.85f;
    float lineHeight = 17.0f;
    std::vector<Line>& lines = modelling.detailLines;
    if (modelling.form != ModellingPanel::Form::None)
    {
        LayOutModellingForm(textX, textWidth);
        return;
    }
    lines.clear();
    float y = 0.0f;

    auto line = [&](const std::string& text, float at, float scale, glm::vec4 color)
    {
        Line laid;
        laid.text = text;
        laid.x = at;
        laid.y = y;
        laid.height = lineHeight;
        laid.scale = scale;
        laid.color = color;
        lines.push_back(laid);
        y += lineHeight;
    };
    auto wrapped = [&](const std::string& text, float at, float room, float scale, glm::vec4 color)
    {
        for (const std::string& piece : BendGUI::WrapText(text, std::max(room, 40.0f), scale))
        {
            line(piece, at, scale, color);
        }
    };
    auto dot = [&](float at, float top, float size, const std::string& condition)
    {
        Line laid;
        laid.kind = Line::Kind::Dot;
        laid.x = at;
        laid.y = top;
        laid.width = size;
        laid.height = size;
        laid.condition = condition;
        lines.push_back(laid);
    };
    glm::vec4 dim = Theme::TextGray;
    dim.a *= 0.7f;

    if (!modelling.detailProblem.empty())
    {
        wrapped(modelling.detailProblem, textX, textWidth, smallScale, Theme::StatusDown);
        y += 6.0f;
    }
    if (!modelling.hasDetail)
    {
        modelling.detailContentHeight = y;
        return;
    }
    const nlohmann::json& detail = modelling.detail;

    // The object's size and budget, and its set or its parts: its title,
    // name, where it is read and its steps are the step map's (M5 a).
    std::string about;
    if (detail.contains("size"))
    {
        about += JsonText(detail["size"]) + " m";
    }
    if (detail.contains("budget"))
    {
        about += std::string(about.empty() ? "" : " - ") + JsonText(detail["budget"]) + " triangles";
    }
    std::string parent = StringOf(detail, "parent");
    if (!parent.empty())
    {
        about += std::string(about.empty() ? "" : " - ") + "a part of " + parent;
    }
    else if (detail.contains("part_rows") && !detail["part_rows"].empty())
    {
        about += std::string(about.empty() ? "" : " - ") + std::to_string(detail["part_rows"].size()) +
                 (detail["part_rows"].size() == 1 ? " part, listed under it" : " parts, listed under it");
    }
    if (!about.empty())
    {
        wrapped(about, textX, textWidth, smallScale, dim);
        y += 8.0f;
    }
    const nlohmann::json steps = detail.value("steps", nlohmann::json::array());

    // The step shown: what it is, its condition and why, how it passed, its
    // runs and who passes it, its numbers and its notes.
    bool isProblemShown = false;
    auto layOutStep = [&](const nlohmann::json& step, const std::string& stepName, bool isInside)
    {
        std::string condition = StringOf(step, "condition");
        // Its name is the card's head (M6 c); a step inside another's card
        // has its own name over it.
        if (isInside)
        {
            y += 10.0f;
            line(stepName + ", inside it", textX, labelScale, Theme::TextLightGray);
        }
        wrapped(StringOf(step, "says"), textX, textWidth, smallScale, dim);
        y += 4.0f;
        dot(textX, y + (lineHeight - 8.0f) * 0.5f, 8.0f, condition);
        line(ConditionWord(condition), textX + 14.0f, labelScale, Theme::TextLightGray);
        std::string why = StringOf(step, "why");
        if (!why.empty())
        {
            wrapped(why, textX, textWidth, smallScale, Theme::TextGray);
        }
        bool isPutTogether = stepName == "build" || stepName == "bake";
        if (isPutTogether && detail.contains("part_rows") && detail["part_rows"].is_array() &&
            !detail["part_rows"].empty())
        {
            // A set's parts (combined-modelling.md D38), which this step
            // puts together: how many are through it, and each one's steps
            // as a row of dots with the step it is at.
            const nlohmann::json& parts = detail["part_rows"];
            int through = 0;
            for (const nlohmann::json& part : parts)
            {
                for (const nlohmann::json& partStep : part.value("steps", nlohmann::json::array()))
                {
                    if (StringOf(partStep, "step") == stepName && StringOf(partStep, "condition") == "passed")
                    {
                        through++;
                    }
                }
            }
            y += 6.0f;
            line(std::to_string(through) + " of " + std::to_string(parts.size()) +
                     (parts.size() == 1 ? " part " : " parts ") + (stepName == "build" ? "built" : "baked"),
                 textX, smallScale, Theme::TextLightGray);
            for (const nlohmann::json& part : parts)
            {
                const float partDot = 6.0f;
                float dotX = textX;
                for (const nlohmann::json& partStep : part.value("steps", nlohmann::json::array()))
                {
                    dot(dotX, y + (lineHeight - partDot) * 0.5f, partDot, StringOf(partStep, "condition"));
                    dotX += partDot + 2.5f;
                }
                std::string partNext = StringOf(part, "next");
                line(StringOf(part, "name") + (partNext.empty() ? std::string("  through") : "  at " + partNext),
                     dotX + 6.0f, smallScale, Theme::TextGray);
            }
            y += 4.0f;
        }
        if (condition == "passed" && step.contains("passed") && step["passed"].is_object())
        {
            const nlohmann::json& passed = step["passed"];
            std::string by = StringOf(passed, "by");
            std::string said;
            if (by == "history" && stepName == "split")
            {
                said = std::string(StringOf(passed, "choice") == "parts" ? "a set of parts" : "one model") +
                       ", from before the pipeline asked";
            }
            else if (by == "history")
            {
                said = "designed before the pipeline's design steps";
            }
            else if (by == "set" && stepName == "split")
            {
                said = "one model: a part of " + parent;
            }
            else if (by == "set")
            {
                said = "the set's, " + parent + "'s";
            }
            else
            {
                said = "passed " + StringOf(passed, "date");
                std::string choice = StringOf(passed, "choice");
                if (!choice.empty() && stepName == "split")
                {
                    said += choice == "parts" ? ", a set of parts" : ", one model";
                }
                else if (!choice.empty())
                {
                    said += ", " + choice + " picked";
                }
                std::string words = StringOf(passed, "words");
                said += !words.empty() ? " on \"" + words + "\"" : (by == "user" ? " on your yes" : " on its numbers");
            }
            wrapped(said, textX, textWidth, smallScale, Theme::TextGray);
        }
        std::string gate = StringOf(step, "gate");
        line("runs: " + JsonText(step.value("runs", nlohmann::json(0))) + " - passes on " +
                 (gate == "user" ? std::string("your yes") : std::string("its numbers")),
             textX, smallScale, dim);

        // The user's press (M4 c): Run for a step that costs nothing; for a
        // step on their word, Approve with a word if they like, or a note of
        // what to mend. A part's brief and ideas are its set's.
        const float fieldHeight = Theme::HeightButtonSmall + 4.0f;
        auto button = [&](const std::string& label, const nlohmann::json& action, float right)
        {
            Line laid;
            laid.kind = Line::Kind::Button;
            laid.text = label;
            laid.width = BendGUI::GetTextWidth(label, smallScale) + Theme::TextInset * 2.0f;
            laid.x = right - laid.width;
            laid.y = y + (fieldHeight - Theme::HeightButtonSmall) * 0.5f;
            laid.height = Theme::HeightButtonSmall;
            laid.scale = smallScale;
            laid.action = action;
            lines.push_back(laid);
            return laid.width;
        };
        auto field = [&](const std::string& name, const std::string& placeholder, float width,
                         const nlohmann::json& submit)
        {
            Line laid;
            laid.kind = Line::Kind::Input;
            laid.text = placeholder;
            laid.x = textX;
            laid.y = y;
            laid.width = width;
            laid.height = fieldHeight;
            laid.scale = smallScale;
            laid.action = {{"field", name}, {"submit", submit}};
            lines.push_back(laid);
        };
        bool isSetsOwn = (!parent.empty() && !detail.value("own_design", false) &&
                          (stepName == "brief" || stepName == "ideas")) ||
                         (!parent.empty() && stepName == "split");
        bool isDrawing = stepName == "ideas" || stepName == "sheet" ||
                         stepName == "closeups";
        y += 6.0f;
        if (step.value("free", false))
        {
            // Its label says while it runs (DrawModellingButtonLine).
            nlohmann::json run = {{"kind", "run"}, {"step", stepName}};
            float width = BendGUI::GetTextWidth("Run " + stepName, smallScale) + Theme::TextInset * 2.0f;
            button("Run " + stepName, run, textX + width);
            y += fieldHeight + 4.0f;
        }
        else if (isDrawing && !isSetsOwn && condition != "passed")
        {
            wrapped("It draws with a paid model: Claude runs it, once you say so in chat.", textX, textWidth,
                    smallScale, Theme::TextGray);
        }
        if (gate == "user" && !isSetsOwn)
        {
            y += 4.0f;
            line("your word", textX, smallScale, Theme::TextLightGray);
            if (stepName == "ideas")
            {
                wrapped(condition != "passed" ? "Pick one of the ideas below, with a word if you like. Or say what you "
                                                "would rather see: Claude draws more."
                                              : "If you would rather have others, say what to change: Claude draws "
                                                "more, and you pick again.",
                        textX, textWidth, smallScale, Theme::TextGray);
                field("words", "a word with your pick (optional)", textWidth, nullptr);
                y += fieldHeight + 4.0f;
            }
            else if (stepName == "split")
            {
                // The user's choice (G88 a): one model, or the parts cut
                // from the look, each a model of its own.
                bool hasParts = !detail.value("parts", nlohmann::json::array()).empty();
                wrapped(condition != "passed"
                            ? (hasParts ? "Its parts are cut: choose Parts to go on as their set, with a word if you "
                                          "like."
                                        : "Choose One model to go on as it is. For parts, drag a box over its look "
                                          "for each, then choose Parts.")
                            : "Chosen. A part cut or taken away asks it again.",
                        textX, textWidth, smallScale, Theme::TextGray);
                nlohmann::json asParts = {{"kind", "split"}, {"choice", "parts"}, {"primary", hasParts}};
                nlohmann::json asOne = {{"kind", "split"}, {"choice", "one"}, {"primary", !hasParts}};
                float partsWidth = button("Parts", asParts, textX + textWidth);
                float oneWidth = button("One model", asOne, textX + textWidth - partsWidth - 6.0f);
                field("words", "a word with it (optional)", textWidth - partsWidth - oneWidth - 12.0f, nullptr);
                y += fieldHeight + 4.0f;
            }
            else if (condition != "passed")
            {
                wrapped("Approve, with a word if you like; it is kept with the date. Or say what to mend: Claude reads "
                        "it.",
                        textX, textWidth, smallScale, Theme::TextGray);
                nlohmann::json approve = {{"kind", "approve"}, {"step", stepName}, {"primary", true}};
                float width = button("Approve", approve, textX + textWidth);
                field("words", "a word with it (optional)", textWidth - width - 6.0f, approve);
                y += fieldHeight + 4.0f;
            }
            else
            {
                wrapped("It passed on your yes. If something should change, say what to mend: Claude reads it.", textX,
                        textWidth, smallScale, Theme::TextGray);
            }
            nlohmann::json note = {{"kind", "note"}, {"step", stepName}};
            float width = button("Fix with a note", note, textX + textWidth);
            field("note", "what to mend", textWidth - width - 6.0f, note);
            y += fieldHeight + 4.0f;
        }
        if (!modelling.pressProblem.empty() && !isProblemShown)
        {
            wrapped(modelling.pressProblem, textX, textWidth, smallScale, Theme::StatusDown);
            isProblemShown = true;
        }

        // Its numbers, the ones the app showed, in its words, each value at
        // the card's right.
        static const std::vector<std::pair<std::string, std::string>> numberNames = {
            {"tris", "triangles"}, {"bbox_err_mm", "box off (mm)"}, {"size", "size (m)"}, {"ngons", "n-gons"},
            {"uv_fill", "UV fill"}, {"texture", "texture"},        {"exit", "exit"},     {"bytes", "bytes"}};
        const nlohmann::json numbers = step.value("numbers", nlohmann::json::object());
        bool numbersHeaded = false;
        for (const auto& [key, label] : numberNames)
        {
            if (!numbers.contains(key))
            {
                continue;
            }
            if (!numbersHeaded)
            {
                y += 6.0f;
                line("numbers", textX, smallScale, Theme::TextLightGray);
                numbersHeaded = true;
            }
            std::string value = JsonText(numbers[key]);
            float valueX = textX + textWidth - BendGUI::GetTextWidth(value, smallScale);
            line(label, textX, smallScale, Theme::TextGray);
            y -= lineHeight;
            line(value, valueX, smallScale, Theme::TextLightGray);
        }

        // Its notes: the open ones bright, the closed with how they closed.
        const nlohmann::json notes = step.value("notes", nlohmann::json::array());
        if (!notes.empty())
        {
            y += 6.0f;
            line("notes", textX, smallScale, Theme::TextLightGray);
            for (const nlohmann::json& note : notes)
            {
                bool open = note.value("open", false);
                std::string text = StringOf(note, "date") + " - " + StringOf(note, "note");
                if (!open)
                {
                    text += " (" + StringOf(note, "closed") + ")";
                }
                wrapped(text, textX, textWidth, smallScale, open ? glm::vec4(Theme::StatusWaiting) : dim);
            }
        }

        // What it made, to see: its pictures and text (M4 b).
        LayOutModellingStepView(step, textX, textWidth, y);
    };
    const nlohmann::json* chosen = nullptr;
    const nlohmann::json* breakdown = nullptr;
    for (const nlohmann::json& step : steps)
    {
        if (StringOf(step, "step") == modelling.chosenStep)
        {
            chosen = &step;
        }
        if (StringOf(step, "step") == "breakdown")
        {
            breakdown = &step;
        }
    }
    // The build's card holds the breakdown (combined-modelling.md D41): at
    // its top while the build waits on it, under the build's own once it has
    // passed.
    bool holdsBreakdown = chosen != nullptr && breakdown != nullptr && modelling.chosenStep == "build";
    std::string breakdownCondition = breakdown != nullptr ? StringOf(*breakdown, "condition") : std::string();
    bool isBreakdownFirst = holdsBreakdown && breakdownCondition != "passed" && breakdownCondition != "absent";
    if (isBreakdownFirst)
    {
        layOutStep(*breakdown, "breakdown", true);
        y += 10.0f;
        line("build", textX, labelScale, Theme::TextLightGray);
    }
    if (chosen != nullptr)
    {
        layOutStep(*chosen, modelling.chosenStep, false);
    }
    if (holdsBreakdown && !isBreakdownFirst)
    {
        layOutStep(*breakdown, "breakdown", true);
    }

    // The object's log, newest first, as the app's was: folded under its
    // button until asked for (M6 c).
    const nlohmann::json log = detail.value("log", nlohmann::json::array());
    if (!log.empty())
    {
        y += 10.0f;
        const float buttonHeight = Theme::HeightButtonSmall + 4.0f;
        Line fold;
        fold.kind = Line::Kind::Button;
        fold.text = modelling.isLogShown ? "Fold the log"
                                         : "The log, " + std::to_string(log.size()) +
                                               (log.size() == 1 ? " entry" : " entries");
        fold.width = BendGUI::GetTextWidth(fold.text, smallScale) + Theme::TextInset * 2.0f;
        fold.x = textX;
        fold.y = y + (buttonHeight - Theme::HeightButtonSmall) * 0.5f;
        fold.height = Theme::HeightButtonSmall;
        fold.scale = smallScale;
        fold.action = {{"kind", "log"}};
        lines.push_back(fold);
        y += buttonHeight + 4.0f;
    }
    if (!log.empty() && modelling.isLogShown)
    {
        for (auto entry = log.rbegin(); entry != log.rend(); ++entry)
        {
            std::string time = StringOf(*entry, "time");
            std::replace(time.begin(), time.end(), 'T', ' ');
            std::string text = time + " - " + StringOf(*entry, "step") + " - " + StringOf(*entry, "event");
            std::string words = StringOf(*entry, "words");
            if (!words.empty())
            {
                text += " \"" + words + "\"";
            }
            std::string note = StringOf(*entry, "note");
            if (!note.empty())
            {
                text += " - " + note;
            }
            std::string why = StringOf(*entry, "why");
            if (!why.empty())
            {
                text += " - " + why;
            }
            wrapped(text, textX, textWidth, smallScale, dim);
        }
    }
    modelling.detailContentHeight = y;
}

void EditorUIProjectScene::DrawModellingDetail(float x, float width, float top, float bottom, bool isFramed)
{
    using Line = ModellingPanel::Line;
    float labelScale = Theme::LabelScale;
    float inset = Theme::CardPadding();
    float textX = inset + Theme::TextInset;
    float textWidth = width - (inset + Theme::TextInset) * 2.0f;
    float height = bottom - top;
    if (isFramed)
    {
        BeginSidePanelCard(x, top, width, height);
    }
    else
    {
        // Inside the step's card (M6 c), which draws the frame.
        BendGUI::BeginRoundedClip(x + Theme::StrokeRegular, top, width - Theme::StrokeRegular * 2.0f,
                                  height - Theme::StrokeRegular, Theme::RadiusPanel - Theme::StrokeRegular);
    }

    bool isForm = modelling.form != ModellingPanel::Form::None;
    if (!isForm && (modelling.chosenObject.empty() || (!modelling.hasDetail && modelling.detailProblem.empty())))
    {
        std::string said = modelling.chosenObject.empty() ? "Choose an object above: its steps show here."
                                                          : "Reading " + modelling.chosenObject + "...";
        BendGUI::DrawText(said, x + textX, BendGUI::GetCenteredTextBaseline(top + inset + 8.5f, labelScale), labelScale,
                          Theme::TextGray);
        EndSidePanelCard();
        return;
    }

    // Laid out again only when what it says, the step shown or its width
    // changed; the lines' x are from the card's left, so a move alone does
    // not lay it out.
    std::string key = modelling.chosenObject + "|" + std::to_string(modelling.detailVersion) + "|" +
                      modelling.chosenStep + "|" + std::to_string((int)std::round(width)) + "|" +
                      (modelling.hasDetail ? "read" : "") + "|" + std::to_string(modelling.pressVersion) + "|" +
                      std::to_string((int)modelling.form);
    if (key != modelling.detailLayoutKey)
    {
        modelling.detailLayoutKey = key;
        modelling.detailLayouts++;
        LayOutModellingDetail(textX, textWidth);
    }

    float contentHeight = modelling.detailContentHeight + inset * 2.0f;
    BendGUI::BeginScrollView(x, top, width, height, modelling.detailScroll, std::max(contentHeight, height));
    // The card's clip, as BeginSidePanelCard set it, for a wipe to put back.
    modelling.hasCardClip = true;
    modelling.cardClip = glm::vec4(x + Theme::StrokeRegular, top + Theme::StrokeRegular, width - Theme::StrokeRegular * 2.0f,
                                   height - Theme::StrokeRegular * 2.0f);
    modelling.cardClipRadius = Theme::RadiusPanel - Theme::StrokeRegular;
    bool isPointerOverCard = BendGUI::IsPointerOver(x, top, width, height);
    float originY = top + inset + modelling.detailScroll;
    modelling.cardShown = nlohmann::json::array();
    std::string clickedStep;
    std::string clickedPicture;
    bool isPictureClicked = false;
    for (const Line& laid : modelling.detailLines)
    {
        float lineTop = originY + laid.y;
        if (lineTop + laid.height < top || lineTop > bottom)
        {
            continue;
        }
        if (laid.kind == Line::Kind::Text)
        {
            BendGUI::DrawText(laid.text, x + laid.x, BendGUI::GetCenteredTextBaseline(lineTop + laid.height * 0.5f, laid.scale),
                              laid.scale, laid.color);
        }
        else if (laid.kind == Line::Kind::Dot)
        {
            DrawConditionDot(x + laid.x, lineTop, laid.width, laid.condition);
        }
        else if (laid.kind == Line::Kind::Picture)
        {
            DrawModellingPicture(laid, x + laid.x, lineTop, laid.width, laid.height, 2048);
            if (StringOf(laid.action, "kind") == "cut")
            {
                modelling.cardShown.push_back({{"kind", "cut"},
                                                 {"picture", laid.pictureRelative},
                                                 {"pixels", {laid.pictureWidth, laid.pictureHeight}},
                                                 {"rect", {x + laid.x, lineTop, laid.width, laid.height}}});
            }
            // A click opens it over the viewport, and on the one open shuts
            // it; the review's is dragged instead, and opened by its button,
            // and a set's look takes a box dragged (DrawModellingPicture).
            if (laid.overlay != Line::Overlay::Wipe && StringOf(laid.action, "kind") != "cut" &&
                modelling.isLeftPressed && isPointerOverCard &&
                BendGUI::IsPointerOver(x + laid.x, lineTop, laid.width, laid.height))
            {
                bool isOpen = modelling.hasOpenPicture && modelling.openPicture.pictureRelative == laid.pictureRelative;
                clickedPicture = isOpen ? "" : laid.pictureRelative;
                isPictureClicked = true;
            }
        }
        else if (laid.kind == Line::Kind::Fill)
        {
            BendGUI::DrawPanel(x + laid.x, lineTop, laid.width, laid.height, laid.color, laid.radius);
        }
        else if (laid.kind == Line::Kind::Button)
        {
            DrawModellingButtonLine(laid, x + laid.x, lineTop, isPointerOverCard);
            modelling.cardShown.push_back({{"kind", StringOf(laid.action, "kind")},
                                             {"text", laid.text},
                                             {"choice", StringOf(laid.action, "choice")},
                                             {"primary", laid.action.is_object() && laid.action.value("primary", false)},
                                             {"rect", {x + laid.x, lineTop, laid.width, laid.height}}});
        }
        else if (laid.kind == Line::Kind::Input)
        {
            DrawModellingInputLine(laid, x + laid.x, lineTop);
        }
        else
        {
            bool isChosen = laid.text == modelling.chosenStep;
            glm::vec4 background = isChosen ? Theme::ButtonHover : Theme::Button;
            if (BendGUI::DrawButton(x + laid.x, lineTop, laid.width, laid.height, background, Theme::ButtonHover,
                                    Theme::RadiusButtonSmall, isChosen ? Theme::StrokeRegular : 0.0f,
                                    Theme::Selection) &&
                isPointerOverCard)
            {
                clickedStep = laid.text;
            }
            DrawConditionDot(x + laid.x + Theme::TextInset, lineTop + (laid.height - 7.0f) * 0.5f, 7.0f, laid.condition);
            BendGUI::DrawText(laid.text, x + laid.x + Theme::TextInset + 10.0f,
                              BendGUI::GetCenteredTextBaseline(lineTop + laid.height * 0.5f, laid.scale), laid.scale,
                              isChosen ? Theme::TextLightGray : Theme::TextGray);
        }
    }
    BendGUI::EndScrollView();
    EndSidePanelCard();
    modelling.hasCardClip = false;
    if (!clickedStep.empty())
    {
        Contexts::Get<CommandRegistry>()->Execute("show_modelling_panel", {{"step", clickedStep}}, "click");
    }
    if (isPictureClicked)
    {
        Contexts::Get<CommandRegistry>()->Execute("show_modelling_panel", {{"picture", clickedPicture}}, "click");
    }
}

void EditorUIProjectScene::DrawModellingStage(const glm::vec4& rect)
{
    // The model stage (project-flow.md M5 c): the Scene view drawn into a
    // card of its own, as DrawGamePanel draws it into the viewport, so the
    // pointer turns and zooms it there as there (GameHost reads the
    // pointer against where the game was last drawn); the corners masked
    // round after it, the card's border drawn again over it.
    float radius = Theme::RadiusPanel;
    BendGUI::DrawPanel(rect.x, rect.y, rect.z, rect.w, Theme::SceneBackground, radius);
    GameHost* host = Contexts::Get<GameHost>();
    WindowService* windowService = Contexts::Get<WindowService>();
    int framebufferWidth = 0;
    int framebufferHeight = 0;
    int windowWidth = 0;
    int windowHeight = 0;
    windowService->GetFramebufferSize(&framebufferWidth, &framebufferHeight);
    windowService->GetBridge()->GetWindowSize(&windowWidth, &windowHeight);
    if (host != nullptr && framebufferWidth > 0 && framebufferHeight > 0 && windowWidth > 0 && windowHeight > 0)
    {
        float scaleX = (float)framebufferWidth / (float)windowWidth;
        float scaleY = (float)framebufferHeight / (float)windowHeight;
        GameViewport viewport;
        viewport.framebufferX = (int)std::lround(rect.x * scaleX);
        viewport.framebufferWidth = (int)std::lround(rect.z * scaleX);
        viewport.framebufferHeight = (int)std::lround(rect.w * scaleY);
        viewport.framebufferY = (int)std::lround(framebufferHeight - (rect.y + rect.w) * scaleY);
        viewport.panelX = rect.x;
        viewport.panelY = rect.y;
        viewport.panelWidth = rect.z;
        viewport.panelHeight = rect.w;
        host->RenderActiveGame(viewport, Theme::SceneBackground);
        gameViewport = viewport;
    }
    BendGUI::DrawPanelHole(rect.x, rect.y, rect.z, rect.w, Theme::Background, radius, Theme::StrokeRegular,
                           Theme::Border);

    // What stands on it, at its top left: the set's parts, or the model's
    // file; what kept it from being shown instead, when something did.
    float smallScale = Theme::LabelScale * 0.85f;
    float inset = Theme::CardPadding();
    float chipHeight = Theme::HeightButtonSmall;
    std::string viewed = modelling.viewedKey.substr(0, modelling.viewedKey.rfind('|'));
    std::string said = viewed == "parts" ? "the set's parts, assembled"
                                          : std::filesystem::path(viewed).filename().string();
    glm::vec4 saidColor = Theme::TextGray;
    if (!modelling.viewProblem.empty())
    {
        said = modelling.viewProblem;
        saidColor = Theme::StatusDown;
    }

    // Its button, at its top right: over the map, or back into the card.
    std::string label = modelling.isStageLaidOver ? "Back  Esc" : "Over the map";
    float buttonWidth = std::round(BendGUI::GetTextWidth(label, Theme::LabelScale) + Theme::TextInset * 2.0f);
    float buttonX = rect.x + rect.z - inset - buttonWidth;
    float buttonY = rect.y + inset;
    modelling.stageButtonRect = glm::vec4(buttonX, buttonY, buttonWidth, chipHeight);
    // The button keeps a press from turning the stage.
    sidePanelCards.push_back({buttonX, buttonY, buttonWidth, chipHeight});
    bool isPressed = BendGUI::DrawButton(buttonX, buttonY, buttonWidth, chipHeight, Theme::Button, Theme::ButtonHover,
                                         Theme::RadiusButtonSmall, 0.0f, Theme::Border);
    BendGUI::DrawText(label, buttonX + Theme::TextInset,
                      BendGUI::GetCenteredTextBaseline(buttonY + chipHeight * 0.5f, Theme::LabelScale),
                      Theme::LabelScale, Theme::TextLightGray);

    float saidRoom = buttonX - Theme::PanelGap - (rect.x + inset) - Theme::TextInset * 2.0f;
    if (saidRoom > 24.0f && !said.empty())
    {
        if (BendGUI::GetTextWidth(said, smallScale) > saidRoom)
        {
            std::vector<std::string> cut = BendGUI::WrapText(said, saidRoom, smallScale, BendGUI::TextWrapMode::Ellipsis);
            said = cut.empty() ? std::string() : cut.front();
        }
        float saidWidth = std::round(BendGUI::GetTextWidth(said, smallScale) + Theme::TextInset * 2.0f);
        glm::vec4 chip = Theme::Background;
        chip.a *= 0.85f;
        BendGUI::DrawPanel(rect.x + inset, buttonY, saidWidth, chipHeight, chip, Theme::RadiusButtonSmall);
        BendGUI::DrawText(said, rect.x + inset + Theme::TextInset,
                          BendGUI::GetCenteredTextBaseline(buttonY + chipHeight * 0.5f, smallScale), smallScale,
                          saidColor);
    }
    if (isPressed)
    {
        Contexts::Get<CommandRegistry>()->Execute("show_modelling_panel",
                                                  {{"stage", modelling.isStageLaidOver ? "card" : "map"}}, "click");
    }
}

void EditorUIProjectScene::DrawModellingCard(const glm::vec4& card, const glm::vec4& stage, const std::string& title,
                                             const std::string& condition)
{
    // The step's card (project-flow.md M6 c), over the map as the project
    // map's node card is (DrawFlowNodeCard): a layer of its own, so the
    // nodes under it take no pointer; its head the step's dot and name, the
    // object's title and Esc; the model stage at its top for a step with a
    // model (M5 c); then the step's detail, scrolling inside.
    BendGUI::BeginLayer("editor.modelling-card");
    BendGUI::OccupyRect(card.x, card.y, card.z, card.w);
    BendGUI::DrawDropShadow(card.x, card.y, card.z, card.w, Theme::MenuShadow, 18.0f, 6.0f, Theme::RadiusPanel);
    BendGUI::DrawPanel(card.x, card.y, card.z, card.w, Theme::Background, Theme::RadiusPanel, Theme::StrokeRegular,
                       Theme::BorderLight);

    float inset = Theme::CardPadding();
    float smallScale = Theme::LabelScale * 0.85f;
    float titleScale = Theme::LabelScale * 1.1f;
    float headY = card.y + ModellingCardHead * 0.5f + 2.0f;
    const std::string escape = "Esc";
    float escapeWidth = std::round(BendGUI::GetTextWidth(escape, smallScale) + Theme::TextInset * 2.0f);
    float escapeX = card.x + card.z - inset - escapeWidth;
    float escapeY = std::round(headY - Theme::HeightButtonSmall * 0.5f);
    bool isShut = BendGUI::DrawButton(escapeX, escapeY, escapeWidth, Theme::HeightButtonSmall, Theme::Button,
                                      Theme::ButtonHover, Theme::RadiusButtonSmall, 0.0f, Theme::Border);
    BendGUI::DrawText(escape, escapeX + Theme::TextInset,
                      BendGUI::GetCenteredTextBaseline(escapeY + Theme::HeightButtonSmall * 0.5f, smallScale), smallScale,
                      Theme::TextGray);
    modelling.cardHeadRect = glm::vec4(card.x, card.y, card.z, ModellingCardHead);
    modelling.cardEscapeRect = glm::vec4(escapeX, escapeY, escapeWidth, Theme::HeightButtonSmall);

    float textX = card.x + inset + Theme::TextInset;
    float room = escapeX - Theme::PanelGap - textX;
    if (!condition.empty())
    {
        DrawConditionDot(textX, headY - 4.0f, 8.0f, condition);
        textX += 14.0f;
        room -= 14.0f;
    }
    float titleWidth = std::min(BendGUI::GetTextWidth(title, titleScale), std::max(room, 0.0f));
    std::vector<std::string> shownTitle = BendGUI::WrapText(title, std::max(room, 20.0f), titleScale,
                                                            BendGUI::TextWrapMode::Ellipsis);
    BendGUI::DrawText(shownTitle.empty() ? std::string() : shownTitle.front(), textX,
                      BendGUI::GetCenteredTextBaseline(headY, titleScale), titleScale, Theme::TextLightGray);
    // The object's title after it, dim: the set's for a new part.
    std::string objectName = modelling.form == ModellingPanel::Form::Part ? modelling.formSet : modelling.chosenObject;
    std::string objectTitle = objectName;
    for (const nlohmann::json& object : modelling.objects)
    {
        if (StringOf(object, "name") == objectName && !StringOf(object, "title").empty())
        {
            objectTitle = StringOf(object, "title");
        }
    }
    if (modelling.form == ModellingPanel::Form::Part)
    {
        objectTitle = "of " + objectTitle;
    }
    float objectRoom = room - titleWidth - 10.0f;
    if (!objectTitle.empty() && modelling.form != ModellingPanel::Form::Object && objectRoom > 30.0f)
    {
        std::vector<std::string> shown = BendGUI::WrapText(objectTitle, objectRoom, smallScale,
                                                           BendGUI::TextWrapMode::Ellipsis);
        glm::vec4 dim = Theme::TextGray;
        dim.a *= 0.7f;
        BendGUI::DrawText(shown.empty() ? std::string() : shown.front(), textX + titleWidth + 10.0f,
                          BendGUI::GetCenteredTextBaseline(headY, smallScale), smallScale, dim);
    }

    if (stage.z > 0.0f)
    {
        DrawModellingStage(stage);
    }
    // The detail goes under the stage when it stands at the card's top; laid over the map, the stage is beside
    // the card and the detail fills the card under its head.
    bool isStageInCard = stage.z > 0.0f && stage.x >= card.x && stage.x < card.x + card.z;
    float detailTop = isStageInCard ? stage.y + stage.w + 4.0f : card.y + ModellingCardHead;
    modelling.cardDetailRect = glm::vec4(card.x, detailTop, card.z, card.y + card.w - detailTop);
    DrawModellingDetail(card.x, card.z, detailTop, card.y + card.w, false);
    BendGUI::EndLayer();
    if (isShut && modelling.form != ModellingPanel::Form::None)
    {
        PressModelling({{"kind", "cancel"}});
    }
    else if (isShut)
    {
        Contexts::Get<CommandRegistry>()->Execute("show_modelling_panel", {{"step", ""}}, "click");
    }
}

nlohmann::json EditorUIProjectScene::ModellingPanelState() const
{
    nlohmann::json state = {{"open", modelling.isOpen},
                            {"node", modelling.node},
                            {"width", modelling.width},
                            {"chosenObject", modelling.chosenObject},
                            {"chosenStep", modelling.chosenStep},
                            {"drawnRows", modelling.drawnRows}};
    // The models drawn for the nodes (M6): how many this session, how long
    // the last took, and what stopped the last that could not be drawn.
    int rendersMade = 0;
    int rendersFailed = 0;
    for (const std::pair<const std::string, ModellingPanel::Render>& render : modelling.renders)
    {
        rendersMade += render.second.isMade ? 1 : 0;
        rendersFailed += render.second.hasFailed ? 1 : 0;
    }
    state["renders"] = {{"made", rendersMade},
                        {"failed", rendersFailed},
                        {"drawn", modelling.rendersDrawn},
                        {"lastMilliseconds", modelling.lastRenderMilliseconds},
                        {"lastProblem", modelling.lastRenderProblem}};
    // The workspace as last drawn (M5 a, M6 a): which map it shows, the
    // objects' map's nodes, the step map's nodes and links, the step's card
    // (M6 c), and the texts cut short.
    auto rect = [](const glm::vec4& value) { return nlohmann::json::array({value.x, value.y, value.z, value.w}); };
    nlohmann::json objectsMap = modelling.objectsExtras;
    objectsMap["rect"] = rect(modelling.objectsMapRect);
    objectsMap["nodes"] = modelling.objectsNodes;
    objectsMap["shortened"] = modelling.objectsShortened;
    std::string level = modelling.chosenObject.empty() ? "objects" : (modelling.isGraphShown ? "graph" : "object");
    state["layout"] = {{"level", level},
                       {"objects", objectsMap},
                       {"map", rect(modelling.mapRect)},
                       {"card", rect(modelling.stepCardRect)},
                       {"cardOpen", modelling.isStepCardOpen},
                       {"cardOf", modelling.cardAnchor},
                       {"cardHead", rect(modelling.cardHeadRect)},
                       {"cardEscape", rect(modelling.cardEscapeRect)},
                       {"cardDetail", rect(modelling.cardDetailRect)},
                       {"logShown", modelling.isLogShown},
                       {"cardScroll", modelling.detailScroll},
                       {"cardContent", modelling.detailContentHeight},
                       {"picture", rect(modelling.pictureAreaRect)},
                       {"cards", modelling.mapCards},
                       {"edges", modelling.mapEdges},
                       {"shortened", modelling.mapShortened},
                       {"partOf", modelling.mapPartOf},
                       {"cardShown", modelling.cardShown},
                       {"stage", rect(modelling.stageRect)},
                       {"stageButton", rect(modelling.stageButtonRect)},
                       {"laidOver", modelling.isStageLaidOver},
                       {"graph", ModellingGraphState()}};
    std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
    nlohmann::json rows = nlohmann::json::array();
    for (const nlohmann::json& object : modelling.objects)
    {
        std::string conditions;
        for (const nlohmann::json& step : object.value("steps", nlohmann::json::array()))
        {
            conditions += (conditions.empty() ? "" : " ") + StringOf(step, "condition");
        }
        rows.push_back({{"name", StringOf(object, "name")},
                        {"title", StringOf(object, "title")},
                        {"parent", StringOf(object, "parent")},
                        {"parts", object.value("parts", nlohmann::json::array())},
                        {"next", object.contains("next") ? object["next"] : nlohmann::json()},
                        {"conditions", conditions}});
    }
    state["list"] = {{"read", modelling.hasList},
                     {"objects", rows},
                     {"problem", modelling.listProblem},
                     {"seconds", modelling.listSeconds}};
    if (modelling.hasList)
    {
        state["list"]["ageSeconds"] = std::chrono::duration<double>(now - modelling.listReadAt).count();
    }
    nlohmann::json detail = {{"read", modelling.hasDetail},
                             {"problem", modelling.detailProblem},
                             {"seconds", modelling.detailSeconds}};
    if (modelling.hasDetail)
    {
        detail["ageSeconds"] = std::chrono::duration<double>(now - modelling.detailReadAt).count();
        detail["name"] = StringOf(modelling.detail, "name");
        detail["next"] = modelling.detail.contains("next") ? modelling.detail["next"] : nlohmann::json();
        detail["logEntries"] = modelling.detail.value("log", nlohmann::json::array()).size();
        detail["contentHeight"] = modelling.detailContentHeight;
        detail["layouts"] = modelling.detailLayouts;
    }
    state["detail"] = detail;
    state["pictures"] = ModellingPicturesState();
    // The user's presses (M4 c): each one's state and answer, the form open
    // and what is typed.
    nlohmann::json presses = nlohmann::json::array();
    for (const ModellingPanel::Press& press : modelling.presses)
    {
        bool isDone = press.reply.IsDone();
        double seconds = isDone ? press.seconds : std::chrono::duration<double>(now - press.started).count();
        presses.push_back({{"object", press.object},
                           {"step", press.step},
                           {"kind", press.kind},
                           {"state", !isDone ? "running" : (press.reply.Succeeded() ? "done" : "refused")},
                           {"message", isDone ? press.reply.Message() : ""},
                           {"seconds", seconds}});
    }
    const char* forms[] = {"none", "object", "part"};
    state["presses"] = {{"list", presses},
                        {"problem", modelling.pressProblem},
                        {"form", forms[(int)modelling.form]},
                        {"formSet", modelling.formSet},
                        {"formCut", {modelling.formCut.x, modelling.formCut.y, modelling.formCut.z, modelling.formCut.w}},
                        {"fields", {{"words", modelling.wordsField},
                                    {"note", modelling.noteField},
                                    {"name", modelling.formName},
                                    {"title", modelling.formTitle},
                                    {"size", {modelling.formLong, modelling.formDeep, modelling.formHigh}},
                                    {"budget", modelling.formBudget}}}};
    // The model the chosen step shows in the Scene view (M4 d): its file,
    // the scene's objects showing it now, and why it is not shown.
    std::string viewedModel = modelling.viewedKey.substr(0, modelling.viewedKey.rfind('|'));
    state["view"] = {{"model", viewedModel},
                     {"object", modelling.viewedKey.empty() ? "" : modelling.viewedObject},
                     {"shown", shownModels},
                     {"asking", modelling.isViewAsked},
                     {"problem", modelling.viewProblem}};
    if (!modelling.drawMilliseconds.empty())
    {
        double total = 0.0;
        double most = 0.0;
        for (double milliseconds : modelling.drawMilliseconds)
        {
            total += milliseconds;
            most = std::max(most, milliseconds);
        }
        state["cpuMs"] = {{"mean", total / (double)modelling.drawMilliseconds.size()},
                          {"max", most},
                          {"samples", modelling.drawMilliseconds.size()}};
    }
    return state;
}

// THE USER'S PRESSES (modelling-pipeline M4 c). A button of the panel is the
// user's own press: it runs the function its command runs (ApproveModelStep
// and the rest, above), on the object as the panel reads it, with via "panel" for an approval, whose words are the
// user's to add or not. A drawing step is never run from here: it costs, and
// is Claude's to run with the user's leave (D6).

std::string& EditorUIProjectScene::ModellingField(const std::string& field)
{
    if (field == "note")
    {
        return modelling.noteField;
    }
    if (field == "name")
    {
        return modelling.formName;
    }
    if (field == "title")
    {
        return modelling.formTitle;
    }
    if (field == "long")
    {
        return modelling.formLong;
    }
    if (field == "deep")
    {
        return modelling.formDeep;
    }
    if (field == "high")
    {
        return modelling.formHigh;
    }
    if (field == "budget")
    {
        return modelling.formBudget;
    }
    return modelling.wordsField;
}

bool EditorUIProjectScene::IsModellingObjectBusy(const std::string& object) const
{
    for (const ModellingPanel::Press& press : modelling.presses)
    {
        if (press.object == object && !press.reply.IsDone())
        {
            return true;
        }
    }
    return false;
}

namespace
{
    // A number typed into a form, or NaN when it is not one.
    double TypedNumber(const std::string& typed)
    {
        std::string text = Trimmed(typed);
        std::replace(text.begin(), text.end(), ',', '.');
        if (text.empty())
        {
            return std::nan("");
        }
        char* end = nullptr;
        double value = std::strtod(text.c_str(), &end);
        return end != nullptr && *end == '\0' ? value : std::nan("");
    }
}

void EditorUIProjectScene::PressModelling(const nlohmann::json& action)
{
    // A press acts in the node the workspace shows (D18).
    PipelineNodeScope scope(modelling.node);
    std::string kind = StringOf(action, "kind");
    std::string object = modelling.chosenObject;
    std::string step = StringOf(action, "step").empty() ? modelling.chosenStep : StringOf(action, "step");
    auto refuse = [this](const std::string& why)
    {
        modelling.pressProblem = why;
        modelling.pressVersion++;
    };

    if (kind == "new")
    {
        modelling.form = ModellingPanel::Form::Object;
        modelling.formSet.clear();
        modelling.formPicture.clear();
        modelling.formName.clear();
        modelling.formTitle.clear();
        modelling.formLong.clear();
        modelling.formDeep.clear();
        modelling.formHigh.clear();
        modelling.formBudget = "3000";
        modelling.pressProblem.clear();
        modelling.hasOpenPicture = false;
        modelling.pressVersion++;
        BendGUI::FocusInput(modelling.formName);
        return;
    }
    if (kind == "log")
    {
        // The card's log unfolded or folded again (M6 c).
        modelling.isLogShown = !modelling.isLogShown;
        modelling.pressVersion++;
        return;
    }
    if (kind == "cancel")
    {
        modelling.form = ModellingPanel::Form::None;
        modelling.pressProblem.clear();
        modelling.pressVersion++;
        BendGUI::ClearInputFocus();
        return;
    }

    CommandReply reply;
    std::string command;
    if (kind == "make" || kind == "make_part")
    {
        bool isPart = kind == "make_part";
        std::vector<double> size = {TypedNumber(modelling.formLong), TypedNumber(modelling.formDeep),
                                    TypedNumber(modelling.formHigh)};
        double budget = TypedNumber(modelling.formBudget);
        if (std::isnan(size[0]) || std::isnan(size[1]) || std::isnan(size[2]))
        {
            refuse("Its real size is three numbers in metres: long, deep, high.");
            return;
        }
        if (std::isnan(budget))
        {
            refuse("Its triangle budget is a number.");
            return;
        }
        object = Trimmed(modelling.formName);
        step = "brief";
        if (isPart)
        {
            command = "new_model_part";
            step = "look";
            std::vector<double> cut = {modelling.formCut.x, modelling.formCut.y, modelling.formCut.z, modelling.formCut.w};
            MakeModelPart(reply, modelling.formSet, object, Trimmed(modelling.formTitle), cut, size, (int)budget);
        }
        else
        {
            command = "new_model";
            MakeModel(reply, object, Trimmed(modelling.formTitle), size, (int)budget);
        }
    }
    else
    {
        if (object.empty() || IsModellingObjectBusy(object))
        {
            return;
        }
        if (kind == "run")
        {
            command = "run_model_step";
            RunModelStep(reply, object, step, false);
        }
        else if (kind == "approve" || kind == "pick" || kind == "split")
        {
            command = "approve_model_step";
            if (kind == "pick")
            {
                step = "ideas";
            }
            if (kind == "split")
            {
                step = "split";
            }
            ApproveModelStep(reply, object, step, Trimmed(modelling.wordsField), StringOf(action, "choice"), "panel");
        }
        else if (kind == "note")
        {
            std::string note = Trimmed(modelling.noteField);
            if (note.empty())
            {
                refuse("Say what to mend first: the note is empty.");
                return;
            }
            command = "note_model_step";
            NoteModelStep(reply, object, step, note);
        }
        else if (kind == "place")
        {
            // place_model, as an agent runs it, into the game's scene: the
            // model stage is taken away first (D8), the game and its Scene
            // camera shown again, and the model put where that camera looks.
            // The stage stays away for this step: what is placed is seen in
            // the game, where the user passes it.
            command = "place_model";
            nlohmann::json arguments = {{"object", object}};
            glm::vec3 placedAt(0.0f);
            bool hasPlace = false;
            GameHost* host = Contexts::Get<GameHost>();
            if (host != nullptr)
            {
                Contexts::Get<CommandRegistry>()->Execute("view_model", {{"shown", false}}, "panel");
                placedAt = host->SceneViewCamera().FocusPoint();
                hasPlace = true;
                arguments["position"] = nlohmann::json::array({placedAt.x, placedAt.y, placedAt.z});
            }
            CommandRegistry::Run run = Contexts::Get<CommandRegistry>()->Execute(command, arguments, "panel");
            if (run.outcome != CommandRegistry::Run::Outcome::Ran)
            {
                refuse(run.problem);
                return;
            }
            // Logged by the registry; kept as a press with where it goes.
            ModellingPanel::Press press;
            press.object = object;
            press.step = step;
            press.kind = kind;
            press.reply = run.reply;
            press.started = std::chrono::steady_clock::now();
            press.hasPlace = hasPlace;
            press.placedAt = placedAt;
            modelling.presses.push_back(press);
            if (modelling.presses.size() > 12)
            {
                modelling.presses.erase(modelling.presses.begin());
            }
            modelling.pressProblem.clear();
            modelling.pressVersion++;
            return;
        }
        else
        {
            return;
        }
    }

    // Logged as a command run by a press is, when it is answered; the panel
    // takes the answer in on the main thread (UpdateModellingPresses).
    reply.SetOnDone([command, object](bool succeeded, const std::string& message)
    {
        LogService::Log("[Command] " + command + " (panel)" + (succeeded ? ": " : " did nothing: ") + message);
        WindowService::WakeMainLoop();
    });
    ModellingPanel::Press press;
    press.object = object;
    press.step = step;
    press.kind = kind;
    press.reply = reply;
    press.started = std::chrono::steady_clock::now();
    modelling.presses.push_back(press);
    if (modelling.presses.size() > 12)
    {
        modelling.presses.erase(modelling.presses.begin());
    }
    modelling.pressProblem.clear();
    modelling.pressVersion++;
}

void EditorUIProjectScene::UpdateModellingPresses()
{
    for (ModellingPanel::Press& press : modelling.presses)
    {
        if (press.isSeen || !press.reply.IsDone())
        {
            continue;
        }
        press.isSeen = true;
        press.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - press.started).count();
        modelling.pressVersion++;
        if (!press.reply.Succeeded())
        {
            modelling.pressProblem = press.reply.Message();
            continue;
        }
        modelling.pressProblem.clear();
        if (press.kind == "approve" || press.kind == "pick" || press.kind == "split")
        {
            modelling.wordsField.clear();
        }
        else if (press.kind == "note")
        {
            modelling.noteField.clear();
        }
        else if (press.kind == "place" && press.hasPlace)
        {
            // The placed model in view, in the game's world, from the
            // camera's turn, far enough back to see it whole.
            GameHost* host = Contexts::Get<GameHost>();
            if (host != nullptr && !host->IsModelStageShown())
            {
                double largest = 1.0;
                const nlohmann::json size = modelling.detail.value("size", nlohmann::json::array());
                for (const nlohmann::json& side : size)
                {
                    if (side.is_number())
                    {
                        largest = std::max(largest, side.get<double>());
                    }
                }
                float distance = std::max(host->SceneViewCamera().Distance(), static_cast<float>(largest * 2.2));
                FrameModellingCamera(press.placedAt, distance);
            }
        }
        else if (press.kind == "make" || press.kind == "make_part")
        {
            // The new object chosen, at its first step, and the list read
            // again for it.
            modelling.form = ModellingPanel::Form::None;
            ChooseModellingObject(press.object);
            modelling.chosenStep = press.step;
            modelling.isStepCardOpen = true;
        }
        // What it changed is read at once, not in five seconds.
        modelling.detailStarted = std::chrono::steady_clock::time_point();
        modelling.listStarted = std::chrono::steady_clock::time_point();
    }
}

void EditorUIProjectScene::LayOutModellingForm(float textX, float textWidth)
{
    using Line = ModellingPanel::Line;
    float labelScale = Theme::LabelScale;
    float smallScale = Theme::LabelScale * 0.85f;
    const float lineHeight = 17.0f;
    const float fieldHeight = Theme::HeightButtonSmall + 4.0f;
    std::vector<Line>& lines = modelling.detailLines;
    lines.clear();
    float y = 0.0f;
    glm::vec4 dim = Theme::TextGray;
    dim.a *= 0.7f;
    auto wrapped = [&](const std::string& text, float scale, glm::vec4 color)
    {
        for (const std::string& piece : BendGUI::WrapText(text, std::max(textWidth, 40.0f), scale))
        {
            Line laid;
            laid.text = piece;
            laid.x = textX;
            laid.y = y;
            laid.height = lineHeight;
            laid.scale = scale;
            laid.color = color;
            lines.push_back(laid);
            y += lineHeight;
        }
    };
    auto field = [&](const std::string& name, const std::string& placeholder, float at, float width)
    {
        Line laid;
        laid.kind = Line::Kind::Input;
        laid.text = placeholder;
        laid.x = at;
        laid.y = y;
        laid.width = width;
        laid.height = fieldHeight;
        laid.scale = smallScale;
        laid.action = {{"field", name}};
        lines.push_back(laid);
    };
    auto button = [&](const std::string& label, const nlohmann::json& action, float at)
    {
        Line laid;
        laid.kind = Line::Kind::Button;
        laid.text = label;
        laid.x = at;
        laid.y = y;
        laid.width = BendGUI::GetTextWidth(label, smallScale) + Theme::TextInset * 2.0f;
        laid.height = Theme::HeightButtonSmall;
        laid.scale = smallScale;
        laid.action = action;
        lines.push_back(laid);
        return laid.width;
    };

    bool isPart = modelling.form == ModellingPanel::Form::Part;
    std::string set = modelling.formSet;
    wrapped(isPart ? "A new part of " + set : "A new object", labelScale * 1.15f, Theme::TextLightGray);
    char cut[128];
    std::snprintf(cut, sizeof(cut), "%.0f, %.0f, %.0f, %.0f", modelling.formCut.x, modelling.formCut.y,
                  modelling.formCut.z, modelling.formCut.w);
    wrapped(isPart ? "Its look is the box you drew, " + std::string(cut) +
                         " in the look's pixels (left, top, right, bottom). Its brief and ideas are the set's; from "
                         "its sheet on it is a model of its own."
                   : "It starts at its brief: tell Claude in chat what it is for, and its design is written there with "
                     "you before anything is drawn.",
            smallScale, Theme::TextGray);
    y += 8.0f;
    wrapped("name (its folder)", smallScale, dim);
    field("name", isPart ? set + "_roof" : "survey_cone", textX, textWidth);
    y += fieldHeight + 6.0f;
    wrapped("what it is", smallScale, dim);
    field("title", isPart ? "the roof" : "the survey cone", textX, textWidth);
    y += fieldHeight + 6.0f;
    wrapped("real size, metres", smallScale, dim);
    float third = (textWidth - 8.0f) / 3.0f;
    field("long", "long", textX, third);
    field("deep", "deep", textX + third + 4.0f, third);
    field("high", "high", textX + (third + 4.0f) * 2.0f, third);
    y += fieldHeight + 6.0f;
    wrapped("triangle budget", smallScale, dim);
    field("budget", "3000", textX, third);
    y += fieldHeight + 10.0f;
    float at = textX;
    at += button(isPart ? "Make the part" : "Make it", {{"kind", isPart ? "make_part" : "make"}, {"primary", true}}, at) +
          6.0f;
    button("Cancel", {{"kind", "cancel"}}, at);
    y += Theme::HeightButtonSmall + 8.0f;
    if (!modelling.pressProblem.empty())
    {
        wrapped(modelling.pressProblem, smallScale, Theme::StatusDown);
    }
    modelling.detailContentHeight = y;
}

void EditorUIProjectScene::UpdateModellingView()
{
    // One view_model at a time: its answer taken in before the next is asked.
    if (modelling.isViewAsked)
    {
        if (!modelling.viewReply.IsDone())
        {
            return;
        }
        modelling.isViewAsked = false;
        std::string problem = modelling.viewReply.Succeeded() ? "" : modelling.viewReply.Message();
        if (problem != modelling.viewProblem)
        {
            modelling.viewProblem = problem;
            modelling.pressVersion++;
        }
    }

    // What should stand on the model stage now (D8): the chosen object's
    // build, bake, review or place model, while the panel is open on it with no form
    // and a game is open. The stage is a world of its own, so a run of the
    // game does not take it away; it is drawn in the Scene view only.
    GameHost* host = Contexts::Get<GameHost>();
    bool canShow = modelling.isOpen && modelling.isStepCardOpen && modelling.form == ModellingPanel::Form::None &&
                   host != nullptr && host->ActiveGame() != nullptr;
    std::string wanted;
    std::string model;
    nlohmann::json size = nlohmann::json::array();
    const std::string& step = modelling.chosenStep;
    if (canShow && modelling.hasDetail && StringOf(modelling.detail, "name") == modelling.chosenObject &&
        (step == "build" || step == "bake" || step == "review" || step == "place"))
    {
        std::string root = StringOf(modelling.detail.value("where", nlohmann::json::object()), "root");
        // The place step's own model once placed, else the bake it places.
        std::vector<std::string> keys;
        if (step == "build")
        {
            keys = {"check_model"};
        }
        else if (step == "bake" || step == "review")
        {
            // The review is of the bake (M5 c).
            keys = {"bake_model"};
        }
        else
        {
            keys = {"asset", "bake_model"};
        }
        for (const nlohmann::json& shown : modelling.detail.value("steps", nlohmann::json::array()))
        {
            if (StringOf(shown, "step") != step)
            {
                continue;
            }
            for (const std::string& key : keys)
            {
                for (const nlohmann::json& file : shown.value("files", nlohmann::json::array()))
                {
                    if (model.empty() && StringOf(file, "key") == key && file.value("exists", false))
                    {
                        model = root + "/" + StringOf(file, "path");
                        wanted = model + "|" + file.value("version", nlohmann::json(0)).dump();
                    }
                }
            }
        }
        size = modelling.detail.value("size", nlohmann::json::array());
    }
    // A set's place is its parts' (the user, 2026-12-06: "tek parça olması
    // yerine, diğer parçaların birleşimi olsun"): its parts' bakes shown
    // where its assembly puts them, not a model of one piece.
    bool isSetsPlace = step == "place" && canShow && modelling.hasDetail &&
                       StringOf(modelling.detail, "name") == modelling.chosenObject &&
                       !modelling.detail.value("parent", nlohmann::json()).is_string() &&
                       !modelling.detail.value("part_rows", nlohmann::json::array()).empty();
    if (isSetsPlace)
    {
        wanted = "parts|" + modelling.chosenObject;
    }
    if (wanted == modelling.viewedKey)
    {
        return;
    }
    if (wanted.empty())
    {
        // Taken away, the stage with it.
        modelling.viewedKey.clear();
        if (!modelling.viewProblem.empty())
        {
            modelling.viewProblem.clear();
            modelling.pressVersion++;
        }
        if (!shownModels.empty() || (host != nullptr && host->IsModelStageShown()))
        {
            modelling.viewReply =
                Contexts::Get<CommandRegistry>()->Execute("view_model", {{"shown", false}}, "panel").reply;
            modelling.isViewAsked = true;
        }
        return;
    }
    // The camera put on it when it is a new object's; a step of the same
    // object, or its model made again, keeps where the user turned it.
    nlohmann::json arguments = {{"object", modelling.chosenObject},
                                {"frame", modelling.viewedObject != modelling.chosenObject}};
    if (isSetsPlace)
    {
        arguments["parts"] = true;
    }
    else
    {
        arguments["model"] = model;
    }
    if (!isSetsPlace && size.is_array() && size.size() == 3 && size[0].is_number() && size[1].is_number() && size[2].is_number())
    {
        arguments["size"] = size;
    }
    CommandRegistry::Run run = Contexts::Get<CommandRegistry>()->Execute("view_model", arguments, "panel");
    modelling.viewedKey = wanted;
    modelling.viewedObject = modelling.chosenObject;
    if (run.outcome != CommandRegistry::Run::Outcome::Ran)
    {
        modelling.viewProblem = run.problem;
        modelling.pressVersion++;
        return;
    }
    modelling.viewReply = run.reply;
    modelling.isViewAsked = true;
}

void EditorUIProjectScene::FrameModellingCamera(const glm::vec3& focus, float distance)
{
    GameHost* host = Contexts::Get<GameHost>();
    if (host == nullptr)
    {
        return;
    }
    const EditorCamera& camera = host->SceneViewCamera();
    host->PlaceSceneCamera(focus, camera.YawDegrees(), camera.PitchDegrees(), distance);
}
