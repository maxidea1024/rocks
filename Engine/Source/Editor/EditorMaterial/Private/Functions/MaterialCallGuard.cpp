#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialCallGuard.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <NodeGraphTools/GraphText.h>

namespace rocks::editor {

namespace {

// 적용한 판이 아니라 열린 판을 읽는 재료다.
MaterialNodeAssets::Sources OpenedSources(const MaterialNodeAssets::Sources& sources) noexcept {
    return {.packages = sources.packages, .index = sources.index, .catalog = sources.catalog};
}

} // namespace

MaterialCallGuard::MaterialCallGuard(Allocator& allocator,
                                     const MaterialNodeAssets::Sources& sources,
                                     const nodegraph::NodeTypeRegistry& registry) noexcept
    : allocator_(allocator), edited_(sources.edited), assets_(allocator, OpenedSources(sources)),
      functions_(allocator, MaterialGraphSources{.assets = assets_,
                                                 .packages = sources.packages,
                                                 .index = sources.index,
                                                 .catalog = sources.catalog,
                                                 .registry = registry}) {
}

Result<bool> MaterialCallGuard::CallsBack(AssetId candidate) noexcept {
    using Out = Result<bool>;
    if (candidate.IsNull()) {
        return Out::Success(false);
    }

    functions_.Begin();
    Array<AssetId> seen(allocator_);
    Array<AssetId> chain(allocator_);
    if (auto added = seen.TryPushBack(candidate); !added) {
        return Out::Failure(added.Error());
    }

    // 부르는 함수를 뒤에 더하며 앞에서부터 본다.
    for (usize at = 0; at < seen.Size(); ++at) {
        const AssetId function = seen[at];
        if (function == edited_) {
            return Out::Success(true);
        }

        // 인스턴스는 부모의 그래프를 쓴다.
        if (auto read = assets_.ReadFunctionChain(function, chain); !read) {
            return Out::Failure(read.Error());
        }

        if (chain.Contains(edited_)) {
            return Out::Success(true);
        }

        Array<AssetId> calls(allocator_);
        const auto collect = [&](const nodegraph::GraphReadView& view) noexcept {
            return functions_.AppendCalls(view, calls);
        };
        if (auto read =
                functions_.Read(function, MaterialCalledFunctions::Reader::CreateLambda(collect));
            !read) {
            return Out::Failure(read.Error());
        }

        for (const AssetId call : calls) {
            if (seen.Contains(call)) {
                continue;
            }

            if (auto added = seen.TryPushBack(call); !added) {
                return Out::Failure(added.Error());
            }
        }
    }

    return Out::Success(false);
}

Result<void> MaterialCallGuard::Check(AssetId candidate) noexcept {
    const auto back = CallsBack(candidate);
    if (!back) {
        return Result<void>::Failure(back.Error());
    }

    if (!back.Value()) {
        return Result<void>::Success();
    }

    refused_ = true;
    return Result<void>::Failure(ErrorCode::DependencyFailed);
}

bool MaterialCallGuard::TakeRefusal() noexcept {
    const bool refused = refused_;
    refused_ = false;
    return refused;
}

Result<AssetId> MaterialCallGuard::FindCycle(const nodegraph::GraphReadView& view) noexcept {
    using Out = Result<AssetId>;
    Array<AssetId> calls(allocator_);
    if (auto collected = functions_.AppendCalls(view, calls); !collected) {
        return Out::Failure(collected.Error());
    }

    for (const AssetId call : calls) {
        const auto back = CallsBack(call);
        if (!back) {
            return Out::Failure(back.Error());
        }

        if (back.Value()) {
            return Out::Success(call);
        }
    }

    return Out::Success(AssetId{});
}

Result<usize> MaterialCallGuard::RemoveCycles(nodegraph::GraphFragment& fragment) noexcept {
    using Out = Result<usize>;
    usize removed = 0;
    for (usize index = fragment.nodes.Size(); index-- > 0;) {
        Array<AssetId> calls(allocator_);
        if (auto collected = functions_.AppendNodeCalls(fragment.nodes[index].node, calls);
            !collected) {
            if (collected.Error() == ErrorCode::OutOfMemory) {
                return Out::Failure(collected.Error());
            }

            // 속성을 읽지 못하는 노드는 붙이기가 다룬다.
            continue;
        }

        bool isCycle = false;
        for (const AssetId call : calls) {
            const auto back = CallsBack(call);
            if (!back) {
                return Out::Failure(back.Error());
            }

            isCycle = isCycle || back.Value();
        }

        if (!isCycle) {
            continue;
        }

        const Guid gone = fragment.nodes[index].node.id;
        for (Array<nodegraph::GraphEdge>* edges : {&fragment.edges, &fragment.externalEdges}) {
            for (usize edge = edges->Size(); edge-- > 0;) {
                const nodegraph::GraphEdge& link = (*edges)[edge];
                if (!(link.fromNode == gone) && !(link.toNode == gone)) {
                    continue;
                }

                if (auto dropped = edges->TryRemoveAt(edge); !dropped) {
                    return Out::Failure(dropped.Error());
                }
            }
        }

        if (auto dropped = fragment.nodes.TryRemoveAt(index); !dropped) {
            return Out::Failure(dropped.Error());
        }

        refused_ = true;
        ++removed;
    }

    return Out::Success(removed);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
