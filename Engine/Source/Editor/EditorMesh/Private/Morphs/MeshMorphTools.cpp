#include "MeshMorphTools.h"

#include "../EditorMeshLog.h"
#include "../MeshAssetName.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorMesh/MeshEditorIds.h>
#include <ToolElements/Docking/DockManager.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

namespace rocks::editor {

MeshMorphTools::~MeshMorphTools() noexcept {
    Release();
}

Result<void> MeshMorphTools::Start(StartArgs&& args) noexcept {
    if (args.document == nullptr || !args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (state_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    String name(allocator_);
    if (args.assets != nullptr) {
        // 이름이 없어도 탭은 쓸 수 있다.
        if (auto named = MeshAssetName(*args.assets, args.mesh, name); !named) {
            Log::Warning(LogEditorMesh,
                         "The morph target tab could not read the mesh name: {Error}",
                         ErrorCodeName(named.Error()));
            name.Clear();
        }
    }

    auto state = SharedPtr<MorphTargetState>::TryMake(allocator_, allocator_);
    auto tab = SharedPtr<MorphTargetTab>::TryMake(allocator_, allocator_);
    if (!state || !tab) {
        return Result<void>::Failure(!state ? state.Error() : tab.Error());
    }

    if (auto started = state.Value()->Start({.document = args.document, .mesh = args.mesh});
        !started) {
        return started;
    }

    auto started = tab.Value()->Start({.state = state.Value(),
                                       .meshName = Text::FromValue(name.View()),
                                       .shaper = Move(args.shaper),
                                       .platform = args.platform});
    if (started) {
        const auto heard = state.Value()->OnWeightsChanged().TryAddRaw(
            this, &MeshMorphTools::HandleWeightsChanged);
        started = heard ? Result<void>::Success() : Result<void>::Failure(heard.Error());
    }

    if (!started) {
        tab.Value()->Release();
        state.Value()->Release();
        return started;
    }

    state_ = Move(state.Value());
    tab_ = Move(tab.Value());
    requestRedraw_ = Move(args.requestRedraw);
    return Result<void>::Success();
}

void MeshMorphTools::SetDocks(const SharedPtr<ui::DockManager>& docks) noexcept {
    docks_ = WeakPtr<ui::DockManager>(docks);
}

void MeshMorphTools::Release() noexcept {
    requestRedraw_ = {};
    if (const SharedPtr<MorphTargetTab> tab = Move(tab_)) {
        tab->Release();
    }

    if (const SharedPtr<MorphTargetState> state = Move(state_)) {
        (void)state->OnWeightsChanged().RemoveAll(this);
        state->Release();
    }

    docks_ = {};
    tabOpen_ = false;
}

void MeshMorphTools::ShowMesh(const SkinnedMeshShared& mesh) noexcept {
    if (state_) {
        state_->ShowMesh(mesh);
    }
}

Result<void> MeshMorphTools::Write(SkeletalMeshComponent& component) noexcept {
    if (!state_) {
        return Result<void>::Success();
    }

    // 독 영역은 탭이 닫힌 것을 알리지 않는다.
    if (const SharedPtr<ui::DockManager> docks = docks_.Lock()) {
        const bool open = docks->IsOpen(SkeletalMeshEditorMorphTargetsTab);
        if (tabOpen_ && !open) {
            state_->ClearWeights();
        }

        tabOpen_ = open;
    }

    return state_->WriteTo(component);
}

void MeshMorphTools::HandleWeightsChanged() noexcept {
    (void)requestRedraw_.ExecuteIfBound();
}

} // namespace rocks::editor
