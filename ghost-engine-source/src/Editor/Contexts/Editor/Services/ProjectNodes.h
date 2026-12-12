#pragma once

#include <string>
#include <vector>

// A project's own nodes on its map (project-flow.md M4 d, D12), as its
// manifest names them:
//
//     "nodes": [
//         {"id": "tests", "name": "Tests", "run": ["python", "tests/run.py"]},
//         {"id": "notes", "name": "Release notes", "open": "https://..."}
//     ]
//
// A `run` node's argv is run in the project's folder through Process, with no
// shell; an `open` node's path in the project, or its http(s) address, is
// handed to the system. A run node's command is the project's code: the
// builder's SourceTreeHash takes it in, so it is trusted as code is.
namespace ProjectNodes
{
    struct Node
    {
        std::string id;
        std::string name;
        // Exactly one of the two.
        std::vector<std::string> run;
        std::string open;
    };

    // At most this many are read; the rest are said to be left out.
    constexpr size_t MostNodes = 6;

    // The manifest's nodes in its order. A node with no id or name, an id
    // one of the map's own six or another node's, or neither or both of run
    // and open, is left out, and outProblems says why, one line each. A
    // manifest with no "nodes" has none, and no problem.
    std::vector<Node> Read(const std::string& projectDirectory, std::vector<std::string>& outProblems);

    // What an open node opens: an http(s) address as it is, else the path
    // inside the project. Empty, with outReason, for a path that leaves the
    // project's folder.
    std::string OpenTarget(const std::string& projectDirectory, const Node& node, std::string& outReason);
}
