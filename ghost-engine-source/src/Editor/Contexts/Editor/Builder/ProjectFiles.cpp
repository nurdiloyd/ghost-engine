#include "Contexts/Editor/Builder/ProjectFiles.h"

#include "Contexts/Editor/Builder/ProjectBuilder.h"
#include "Contexts/Editor/Services/ProjectService.h"
#include "Infrastructure/Constants.h"

#include <filesystem>

namespace fs = std::filesystem;

namespace
{
    // The template's files, copied where the project has none by that path.
    // Never over one that is there: a project's own Game.cpp is its own.
    bool WriteTemplate(const fs::path& projectDirectory, std::string& outProblem)
    {
        std::error_code error;
        fs::path templateDirectory = fs::absolute(Constants::ProjectTemplateDir, error);
        if (!fs::is_directory(templateDirectory, error))
        {
            outProblem = "this build of the editor carries no project template at " + templateDirectory.string();
            return false;
        }

        fs::recursive_directory_iterator iterator(templateDirectory, error);
        for (; !error && iterator != fs::recursive_directory_iterator(); iterator.increment(error))
        {
            if (!iterator->is_regular_file(error))
            {
                continue;
            }
            fs::path target = projectDirectory / iterator->path().lexically_relative(templateDirectory);
            if (fs::exists(target, error))
            {
                continue;
            }
            fs::create_directories(target.parent_path(), error);
            fs::copy_file(iterator->path(), target, error);
            if (error)
            {
                outProblem = "could not write " + target.string() + ": " + error.message();
                return false;
            }
        }
        return true;
    }
}

ProjectFiles::Outcome ProjectFiles::MakeGame(const std::string& projectDirectory, const std::string& module)
{
    Outcome outcome;
    fs::path directory(projectDirectory);
    ProjectBuilder::Project project{projectDirectory, module, {}};

    // What the result may be trusted on: the code as it stood (none at all is
    // nothing to distrust).
    std::error_code error;
    bool hadCode = fs::is_directory(directory / "src", error);
    bool codeWasTrusted =
        !hadCode || ProjectService::IsCodeTrusted(projectDirectory, {ProjectBuilder::SourceTreeHash(project)});

    if (!WriteTemplate(directory, outcome.problem))
    {
        return outcome;
    }

    if (codeWasTrusted)
    {
        ProjectService::TrustCode(projectDirectory, {ProjectBuilder::SourceTreeHash(project)});
        outcome.isTrusted = true;
    }
    return outcome;
}
