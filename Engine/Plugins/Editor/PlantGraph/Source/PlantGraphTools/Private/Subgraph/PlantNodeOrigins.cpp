#include <PlantGraphTools/Subgraph/PlantNodeOrigins.h>

namespace rocks::plant {

const PlantNodeOrigins::Entry* PlantNodeOrigins::Find(const Guid& node) const noexcept {
    for (const Entry& entry : entries_) {
        if (entry.node == node) {
            return &entry;
        }
    }

    return nullptr;
}

void PlantNodeOrigins::Explain(PlantGraphProblem& problem) const noexcept {
    if (problem.kind == PlantGraphProblemKind::UnknownNode) {
        for (const Unopened& unopened : unopened_) {
            if (unopened.node == problem.node) {
                problem.kind = unopened.kind;
                problem.error = unopened.error;
            }
        }
    }

    if (const Entry* const entry = Find(problem.node); entry != nullptr) {
        problem.node = entry->rootNode;
        problem.graph = entry->rootGraph;
        problem.insideAsset = entry->asset;
        problem.insideNode = entry->insideNode;
        problem.insideGraph = entry->insideGraph;
    }
}

} // namespace rocks::plant
