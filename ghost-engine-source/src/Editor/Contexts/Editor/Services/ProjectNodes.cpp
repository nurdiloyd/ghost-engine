// A project's own nodes, read from its manifest (ProjectNodes.h).

#include "Contexts/Editor/Services/ProjectNodes.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>

namespace ProjectNodes
{
    std::vector<Node> Read(const std::string& projectDirectory, std::vector<std::string>& outProblems)
    {
        static const std::vector<std::string> builtIn = {"modelling", "assets", "codes", "build",
                                                         "game",      "scene",  "export"};
        std::vector<Node> nodes;
        std::ifstream file(std::filesystem::u8path(projectDirectory) / "project.json");
        nlohmann::json manifest = nlohmann::json::parse(file, nullptr, false);
        if (!manifest.is_object() || !manifest.contains("nodes"))
        {
            return nodes;
        }
        const nlohmann::json& listed = manifest["nodes"];
        if (!listed.is_array())
        {
            outProblems.push_back("\"nodes\" is not a list");
            return nodes;
        }
        for (size_t index = 0; index < listed.size(); index++)
        {
            const nlohmann::json& entry = listed[index];
            std::string where = "node " + std::to_string(index + 1);
            if (!entry.is_object())
            {
                outProblems.push_back(where + " is not an object");
                continue;
            }
            Node node;
            node.id = entry.value("id", std::string());
            node.name = entry.value("name", std::string());
            if (node.id.empty() || node.name.empty())
            {
                outProblems.push_back(where + " has no id or no name");
                continue;
            }
            bool isTaken = std::find(builtIn.begin(), builtIn.end(), node.id) != builtIn.end() ||
                           std::any_of(nodes.begin(), nodes.end(), [&](const Node& other) { return other.id == node.id; });
            if (isTaken)
            {
                outProblems.push_back(where + "'s id \"" + node.id + "\" is taken");
                continue;
            }
            bool hasRun = entry.contains("run");
            bool hasOpen = entry.contains("open");
            if (hasRun == hasOpen)
            {
                outProblems.push_back("\"" + node.id + "\" needs one of run and open");
                continue;
            }
            if (hasRun)
            {
                const nlohmann::json& run = entry["run"];
                bool isArgv = run.is_array() && !run.empty() &&
                              std::all_of(run.begin(), run.end(), [](const nlohmann::json& part) { return part.is_string(); });
                if (!isArgv)
                {
                    outProblems.push_back("\"" + node.id + "\"'s run is not a list of words");
                    continue;
                }
                for (const nlohmann::json& part : run)
                {
                    node.run.push_back(part.get<std::string>());
                }
            }
            else
            {
                if (!entry["open"].is_string() || entry["open"].get<std::string>().empty())
                {
                    outProblems.push_back("\"" + node.id + "\"'s open is not a path");
                    continue;
                }
                node.open = entry["open"].get<std::string>();
            }
            if (nodes.size() == MostNodes)
            {
                outProblems.push_back("only the first " + std::to_string(MostNodes) + " nodes are shown");
                break;
            }
            nodes.push_back(node);
        }
        return nodes;
    }

    std::string OpenTarget(const std::string& projectDirectory, const Node& node, std::string& outReason)
    {
        if (node.open.rfind("https://", 0) == 0 || node.open.rfind("http://", 0) == 0)
        {
            return node.open;
        }
        std::filesystem::path root = std::filesystem::u8path(projectDirectory).lexically_normal();
        std::filesystem::path relative = std::filesystem::u8path(node.open);
        std::filesystem::path target = (root / relative).lexically_normal();
        std::filesystem::path inside = target.lexically_relative(root);
        if (relative.is_absolute() || inside.empty() || *inside.begin() == "..")
        {
            outReason = "\"" + node.open + "\" is not inside the project";
            return std::string();
        }
        return target.string();
    }
}
