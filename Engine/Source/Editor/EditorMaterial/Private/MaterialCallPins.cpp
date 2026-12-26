#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialCallPins.h"

#include "GraphTools/MaterialGraphEdit.h"
#include "MaterialNodeAssets.h"

#include <Core/Move.h>
#include <GraphView/GraphViewModel.h>
#include <Localization/Text.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphReadView.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral MaterialCallPinsTitle =
    Loc("MaterialEditor.CallPins.Title", "Update Function Calls");

} // namespace

bool MaterialCallPins::IsHeld(const WatchedFunction& watched) const noexcept {
    if (!isUnapplied_.IsBound()) {
        return false;
    }

    for (const EditorPackageStamp& seen : watched.chain) {
        if (isUnapplied_.Execute(seen.id)) {
            return true;
        }
    }

    return false;
}

bool MaterialCallPins::HasChanges(const WatchedFunction& watched) const noexcept {
    for (const EditorPackageStamp& seen : watched.chain) {
        if (!SameEditorPackageContent(seen, StampEditorPackage(sources_.packages, seen.id))) {
            return true;
        }
    }

    return false;
}

bool MaterialCallPins::IsReady(const WatchedFunction& watched) const noexcept {
    return (watched.isDue || HasChanges(watched)) && !IsHeld(watched);
}

bool MaterialCallPins::HasWork(uint64 revision) const noexcept {
    if (revision != seenRevision_) {
        return true;
    }

    for (const WatchedFunction& watched : watched_) {
        if (IsReady(watched)) {
            return true;
        }
    }

    return false;
}

Result<void> MaterialCallPins::ReadChain(WatchedFunction& watched) noexcept {
    Array<AssetId> chain(allocator_);
    if (auto read = sources_.assets.ReadFunctionChain(watched.function, chain); !read) {
        return read;
    }

    watched.chain.Clear();
    for (const AssetId asset : chain) {
        if (auto added = watched.chain.TryPushBack(StampEditorPackage(sources_.packages, asset));
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> MaterialCallPins::Collect(GraphViewModel& model) noexcept {
    Array<AssetId> calls(allocator_);
    {
        auto read = model.Read();
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        if (auto found = sources_.assets.CollectCalls(read.Value().View(), calls); !found) {
            return found;
        }
    }

    for (usize index = watched_.Size(); index > 0; --index) {
        if (!calls.Contains(watched_[index - 1].function)) {
            if (auto removed = watched_.TryRemoveAt(index - 1); !removed) {
                return removed;
            }
        }
    }

    for (const AssetId function : calls) {
        bool isKnown = false;
        for (const WatchedFunction& watched : watched_) {
            isKnown = isKnown || watched.function == function;
        }

        if (isKnown) {
            continue;
        }

        WatchedFunction added(allocator_);
        added.function = function;
        if (auto read = ReadChain(added); !read) {
            return read;
        }

        if (auto stored = watched_.TryPushBack(Move(added)); !stored) {
            return stored;
        }
    }

    return Result<void>::Success();
}

Result<usize> MaterialCallPins::Update(GraphViewModel& model, uint64 revision) noexcept {
    if (revision != seenRevision_) {
        seenRevision_ = revision;
        if (auto collected = Collect(model); !collected) {
            return Result<usize>::Failure(collected.Error());
        }
    }

    Array<AssetId> due(allocator_);
    for (WatchedFunction& watched : watched_) {
        if (!IsReady(watched)) {
            continue;
        }

        // 부모가 바뀌었을 수 있다. 새 부모가 적용을 기다리면 이 함수도 기다린다.
        watched.isDue = true;
        if (auto read = ReadChain(watched); !read) {
            return Result<usize>::Failure(read.Error());
        }

        if (IsHeld(watched)) {
            continue;
        }

        watched.isDue = false;
        if (auto added = due.TryPushBack(watched.function); !added) {
            return Result<usize>::Failure(added.Error());
        }
    }

    if (due.IsEmpty()) {
        return Result<usize>::Success(0);
    }

    nodegraph::GraphCommandList list(allocator_);
    usize count = 0;
    {
        auto read = model.Read();
        if (!read) {
            return Result<usize>::Failure(read.Error());
        }

        Array<MaterialNodeAssets::PropertyFix> fixes(allocator_);
        if (auto found = sources_.assets.CollectCallPinFixes(read.Value().View(), due, fixes);
            !found) {
            return Result<usize>::Failure(found.Error());
        }

        for (const MaterialNodeAssets::PropertyFix& fix : fixes) {
            if (auto added = list.SetNodeProperties(fix.graph, fix.node, fix.properties.View());
                !added) {
                return Result<usize>::Failure(added.Error());
            }
        }

        count = fixes.Size();
    }

    if (count != 0 &&
        !RunMaterialGraphEdit(model, list, Text(MaterialCallPinsTitle), "update function calls")) {
        return Result<usize>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<usize>::Success(count);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
