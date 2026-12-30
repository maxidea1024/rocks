#pragma once

#include <ControlRigTools/Tests/ControlRigToolsTestEnv.h>

#include <Core/Optional.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphMutator.h>
#include <NodeGraph/GraphPatch.h>
#include <NodeGraph/GraphSemantic.h>
#include <NodeGraph/GraphValidation.h>
#include <Platform/Memory.h>
#include <stdio.h>

namespace rocks::rig_tools_test {

inline constexpr uint64 TestIdSeed = 0x5249474544495431ull;
inline constexpr uint64 TestSource = 1;
inline constexpr Guid TestAssetId{0x5249474153534554ull, 1};

// 문서를 고치는 편집기다. 배치는 모두 원점이다.
struct EditScene {
    explicit EditScene(GraphScene& source) noexcept
        : scene(source), layout(source.env.allocator), ids(TestIdSeed, TestAssetId),
          mutator(source.document, layout, source.env.documentNodes.Registry(), ids) {
        source.Canonicalize();
        ready = true;
        for (const nodegraph::Graph& graph : source.document.graphs) {
            nodegraph::GraphLayout placed(source.env.allocator);
            placed.graph = graph.id;
            for (const nodegraph::GraphNode& node : graph.nodes) {
                nodegraph::NodeLayout at(source.env.allocator);
                at.node = node.id;
                ready = ready && placed.nodes.TryPushBack(Move(at)).IsOk();
            }

            ready = ready && layout.graphs.TryPushBack(Move(placed)).IsOk();
        }

        ready = ready && mutator.Initialize().IsOk();
        if (!ready) {
            PrintViolations();
        }
    }

    bool Execute(const nodegraph::GraphCommandList& list) noexcept {
        nodegraph::GraphCommandFailure failure;
        auto executed = mutator.Execute(TestSource, mutator.Revision(), list, &failure);
        if (!executed) {
            PrintFailure(failure);
            return false;
        }

        patch = Move(executed.Value());
        return true;
    }

    // list가 reason으로 거절되고 문서가 그대로인지다.
    bool Rejects(const nodegraph::GraphCommandList& list,
                 nodegraph::GraphCommandReason reason) noexcept {
        const Array<uint8> before = Bytes();
        nodegraph::GraphCommandFailure failure;
        const auto executed = mutator.Execute(TestSource, mutator.Revision(), list, &failure);
        if (executed || failure.reason != reason) {
            PrintFailure(failure);
            return false;
        }

        return IsSame(Bytes(), before);
    }

    // 마지막 Execute를 되돌린다.
    bool Undo() noexcept {
        return patch.HasValue() && mutator.Undo(TestSource, *patch).IsOk();
    }

    Array<uint8> Bytes() noexcept {
        Array<uint8> bytes(scene.env.allocator);
        CHECK(nodegraph::WriteSemanticBytes(scene.document, scene.env.documentNodes.Registry(),
                                            scene.env.allocator, bytes));
        return bytes;
    }

    static bool IsSame(const Array<uint8>& left, const Array<uint8>& right) noexcept {
        return left.Size() == right.Size() &&
               platform::MemoryCompare(left.Data(), right.Data(), left.Size()) == 0;
    }

    static void PrintFailure(const nodegraph::GraphCommandFailure& failure) noexcept {
        printf("  command %u: %s\n", failure.command,
               nodegraph::GraphCommandReasonName(failure.reason));
    }

    void PrintViolations() noexcept {
        nodegraph::GraphViolationList violations(scene.env.allocator);
        (void)nodegraph::ValidateGraphDocument(scene.document, &layout,
                                               scene.env.documentNodes.Registry(),
                                               scene.env.allocator, violations);
        for (const nodegraph::GraphViolation& each : violations.items) {
            printf("  rule %u: node %llu\n", static_cast<uint32>(each.rule),
                   static_cast<unsigned long long>(each.node.low));
        }
    }

    GraphScene& scene;
    nodegraph::GraphDocumentLayout layout;
    nodegraph::SeededGraphIdSource ids;
    nodegraph::GraphMutator mutator;
    Optional<nodegraph::GraphPatch> patch;
    bool ready = false;
};

} // namespace rocks::rig_tools_test
