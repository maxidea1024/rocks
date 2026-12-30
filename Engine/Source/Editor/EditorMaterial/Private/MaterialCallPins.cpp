#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialCallPins.h"

#include "EditorMaterialLog.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Move.h>
#include <EditorFramework/Shell/AppliedAssetReader.h>
#include <GraphView/GraphViewModel.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphReadView.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral MaterialCallPinsTitle =
    Loc("MaterialEditor.CallPins.Title", "Update Function Pins");

// 쓰는 함수들을 가리는 값이다. 차례가 다르면 다르다.
uint64 HashFunctions(const MaterialNodeAssets::FunctionCall& call) noexcept {
    uint64 hash = 1;
    for (const AssetId function : call.functions) {
        hash = HashCombine(hash, HashCombine(function.value.high, function.value.low));
    }

    return hash;
}

} // namespace

EditorPackageStamp MaterialCallPins::Stamp(AssetId asset) const noexcept {
    return sources_.applied != nullptr ? sources_.applied->StampApplied(asset)
                                       : StampEditorPackage(sources_.packages, asset);
}

bool MaterialCallPins::HasChanges(const WatchedFunction& watched) const noexcept {
    for (const EditorPackageStamp& seen : watched.chain) {
        if (!SameEditorPackageContent(seen, Stamp(seen.id))) {
            return true;
        }
    }

    return false;
}

bool MaterialCallPins::HasWork(uint64 revision) const noexcept {
    if (revision == failedRevision_) {
        for (const EditorPackageStamp& seen : failedStamps_) {
            if (!SameEditorPackageContent(seen, Stamp(seen.id))) {
                return true;
            }
        }

        return false;
    }

    if (revision != seenRevision_) {
        return true;
    }

    for (const WatchedFunction& watched : watched_) {
        if (watched.isDue || HasChanges(watched)) {
            return true;
        }
    }

    return hasNewCalls_;
}

void MaterialCallPins::RememberFailure(uint64 revision) noexcept {
    failedRevision_ = revision;
    failedStamps_.Clear();
    for (const WatchedFunction& watched : watched_) {
        bool isKept = failedStamps_.TryPushBack(Stamp(watched.function)).IsOk();
        for (const EditorPackageStamp& seen : watched.chain) {
            isKept = isKept && failedStamps_.TryPushBack(Stamp(seen.id)).IsOk();
        }

        // 적지 못한 함수는 문서가 바뀔 때 다시 본다.
        if (!isKept) {
            return;
        }
    }
}

Result<void> MaterialCallPins::ReadChain(WatchedFunction& watched) noexcept {
    Array<AssetId> chain(allocator_);
    if (auto read = sources_.assets.ReadFunctionChain(watched.function, chain); !read) {
        return read;
    }

    watched.chain.Clear();
    for (const AssetId asset : chain) {
        if (auto added = watched.chain.TryPushBack(Stamp(asset)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

MaterialCallPins::HandledCall*
MaterialCallPins::FindHandled(const MaterialNodeAssets::FunctionCall& call) noexcept {
    for (HandledCall& handled : handled_) {
        if (handled.graph == call.graph && handled.node == call.node) {
            return &handled;
        }
    }

    return nullptr;
}

Result<void> MaterialCallPins::Remember(const MaterialNodeAssets::CallPins& pins) noexcept {
    const HandledCall now{.graph = pins.call.graph,
                          .node = pins.call.node,
                          .functions = HashFunctions(pins.call),
                          .signature = pins.signature};
    if (HandledCall* handled = FindHandled(pins.call)) {
        *handled = now;
        return Result<void>::Success();
    }

    return handled_.TryPushBack(now);
}

Result<void> MaterialCallPins::Collect(GraphViewModel& model) noexcept {
    Array<MaterialNodeAssets::FunctionCall> calls(allocator_);
    {
        auto read = model.Read();
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        if (auto found = sources_.assets.CollectCalls(read.Value().View(), calls); !found) {
            return found;
        }
    }

    const auto isCalled = [&calls](AssetId function) noexcept {
        for (const MaterialNodeAssets::FunctionCall& call : calls) {
            if (call.functions.Contains(function)) {
                return true;
            }
        }

        return false;
    };
    for (usize index = watched_.Size(); index > 0; --index) {
        if (!isCalled(watched_[index - 1].function)) {
            if (auto removed = watched_.TryRemoveAt(index - 1); !removed) {
                return removed;
            }
        }
    }

    for (const MaterialNodeAssets::FunctionCall& call : calls) {
        const HandledCall* handled = FindHandled(call);
        const bool isNew = handled == nullptr || handled->functions != HashFunctions(call);
        hasNewCalls_ = hasNewCalls_ || isNew;
        for (const AssetId function : call.functions) {
            WatchedFunction* known = nullptr;
            for (WatchedFunction& watched : watched_) {
                known = watched.function == function ? &watched : known;
            }

            if (known != nullptr) {
                known->isDue = known->isDue || isNew;
                continue;
            }

            WatchedFunction added(allocator_);
            added.function = function;
            if (auto stored = watched_.TryPushBack(Move(added)); !stored) {
                return stored;
            }
        }
    }

    return Result<void>::Success();
}

Result<usize> MaterialCallPins::Update(GraphViewModel& model, uint64 revision) noexcept {
    if (revision != seenRevision_) {
        if (auto collected = Collect(model); !collected) {
            RememberFailure(revision);
            return Result<usize>::Failure(collected.Error());
        }

        seenRevision_ = revision;
    }

    auto updated = UpdateDue(model);
    if (updated) {
        failedRevision_ = 0;
    } else {
        RememberFailure(revision);
    }

    return updated;
}

Result<usize> MaterialCallPins::UpdateDue(GraphViewModel& model) noexcept {
    using Outcome = Result<usize>;
    Array<AssetId> due(allocator_);
    for (WatchedFunction& watched : watched_) {
        if (!watched.isDue && !HasChanges(watched)) {
            continue;
        }

        // 끝까지 맞춘 뒤에야 끈다. 도중에 실패하면 다음에 다시 본다.
        watched.isDue = true;
        if (auto read = ReadChain(watched); !read) {
            return Outcome::Failure(read.Error());
        }

        if (auto added = due.TryPushBack(watched.function); !added) {
            return Outcome::Failure(added.Error());
        }
    }

    if (due.IsEmpty() && !hasNewCalls_) {
        return Outcome::Success(0);
    }

    Array<MaterialNodeAssets::CallPins> fixes(allocator_);
    {
        auto read = model.Read();
        if (!read) {
            return Outcome::Failure(read.Error());
        }

        Array<MaterialNodeAssets::CallPins> compared(allocator_);
        if (auto found = sources_.assets.CompareCallPins(read.Value().View(), due, compared);
            !found) {
            return Outcome::Failure(found.Error());
        }

        for (MaterialNodeAssets::CallPins& pins : compared) {
            const HandledCall* handled = FindHandled(pins.call);
            // 이미 이 입출력에 맞춘 노드가 다르면 사용자가 되돌린 것이다.
            const bool isHandled = handled != nullptr &&
                                   handled->functions == HashFunctions(pins.call) &&
                                   handled->signature == pins.signature;
            if (isHandled || pins.properties.IsEmpty()) {
                if (auto kept = Remember(pins); !kept) {
                    return Outcome::Failure(kept.Error());
                }
            } else if (auto added = fixes.TryPushBack(Move(pins)); !added) {
                return Outcome::Failure(added.Error());
            }
        }
    }

    usize count = 0;
    if (!fixes.IsEmpty()) {
        const Span<const MaterialNodeAssets::CallPins> all = fixes.View();
        auto rewritten = Rewrite(model, all);
        if (!rewritten) {
            return Outcome::Failure(rewritten.Error());
        }

        if (rewritten.Value() == RewriteOutcome::Busy) {
            return Outcome::Success(0);
        }

        // 하나라도 거절되면 아무것도 바뀌지 않았다. 고칠 수 있는 노드만 하나씩 고친다.
        const bool isRefused = rewritten.Value() == RewriteOutcome::Refused;
        count = isRefused ? 0 : all.Size();
        for (usize index = 0; index < all.Size(); ++index) {
            if (isRefused && all.Size() > 1) {
                auto single = Rewrite(model, all.Slice(index, 1));
                if (!single) {
                    return Outcome::Failure(single.Error());
                }

                if (single.Value() == RewriteOutcome::Busy) {
                    return Outcome::Success(count);
                }

                count += single.Value() == RewriteOutcome::Done ? 1 : 0;
            }

            // 고치지 못한 노드도 함수가 바뀔 때까지 되풀이하지 않는다.
            if (auto kept = Remember(all[index]); !kept) {
                return Outcome::Failure(kept.Error());
            }
        }
    }

    for (WatchedFunction& watched : watched_) {
        watched.isDue = false;
    }

    hasNewCalls_ = false;
    return Outcome::Success(count);
}

Result<MaterialCallPins::RewriteOutcome>
MaterialCallPins::Rewrite(GraphViewModel& model,
                          Span<const MaterialNodeAssets::CallPins> fixes) noexcept {
    using Outcome = Result<RewriteOutcome>;
    nodegraph::GraphCommandList list(allocator_);
    for (const MaterialNodeAssets::CallPins& fix : fixes) {
        for (const nodegraph::GraphEdge& edge : fix.lostEdges) {
            if (auto cut = list.Disconnect(fix.call.graph, edge); !cut) {
                return Outcome::Failure(cut.Error());
            }
        }

        if (auto added =
                list.SetNodeProperties(fix.call.graph, fix.call.node, fix.properties.View());
            !added) {
            return Outcome::Failure(added.Error());
        }
    }

    const GraphEditResult done = model.Execute(list, Text(MaterialCallPinsTitle));
    if (done.IsSuccess()) {
        return Outcome::Success(RewriteOutcome::Done);
    }

    if (done.error == ErrorCode::OutOfMemory) {
        return Outcome::Failure(done.error);
    }

    if (done.error == ErrorCode::Busy) {
        return Outcome::Success(RewriteOutcome::Busy);
    }

    // 여럿이면 하나씩 다시 하며 고치지 못한 것을 알린다.
    if (fixes.Size() == 1) {
        Log::Error(LogEditorMaterial,
                   "The node {Node} could not be updated to match its material functions "
                   "({Error}, {Reason}); its inputs and outputs are unchanged",
                   fixes[0].call.node, ErrorCodeName(done.error),
                   StringView(nodegraph::GraphCommandReasonName(done.failure.reason)));
    }

    return Outcome::Success(RewriteOutcome::Refused);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
