#include "MeshMorphTools.h"

#include "../EditorMeshLog.h"
#include "../MeshAssetName.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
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
    auto edits = SharedPtr<MorphTargetEdits>::TryMake(allocator_, allocator_);
    auto import = SharedPtr<MorphTargetImport>::TryMake(allocator_, allocator_);
    auto tab = SharedPtr<MorphTargetTab>::TryMake(allocator_, allocator_);
    if (!state || !edits || !import || !tab) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto started = state.Value()->Start({.document = args.document, .mesh = args.mesh});
        !started) {
        return started;
    }

    auto started = edits.Value()->Start(
        {.document = args.document,
         .packages = args.assets != nullptr ? &args.assets->Packages() : nullptr,
         .mesh = args.mesh,
         .state = state.Value(),
         .window = args.window,
         .shaper = args.shaper,
         .platform = args.platform,
         .extensions = args.extensions});
    if (started && args.editCommands != nullptr) {
        started = import.Value()->Start({.document = args.document,
                                         .commands = args.editCommands,
                                         .mesh = args.mesh,
                                         .state = state.Value(),
                                         .assets = args.assets,
                                         .readers = args.readers,
                                         .window = args.window,
                                         .extensions = args.extensions});
    }

    if (started) {
        started = tab.Value()->Start({.state = state.Value(),
                                      .edits = edits.Value(),
                                      .import = import.Value(),
                                      .commands = args.commands,
                                      .meshName = Text::FromValue(name.View()),
                                      .shaper = Move(args.shaper),
                                      .platform = args.platform});
    }

    if (started) {
        const auto heard = state.Value()->OnWeightsChanged().TryAddRaw(
            this, &MeshMorphTools::HandleWeightsChanged);
        started = heard ? Result<void>::Success() : Result<void>::Failure(heard.Error());
    }

    if (!started) {
        tab.Value()->Release();
        import.Value()->Release();
        edits.Value()->Release();
        state.Value()->Release();
        return started;
    }

    state_ = Move(state.Value());
    edits_ = Move(edits.Value());
    import_ = Move(import.Value());
    tab_ = Move(tab.Value());
    requestRedraw_ = Move(args.requestRedraw);
    return Result<void>::Success();
}

void MeshMorphTools::SetDocks(const SharedPtr<ui::DockManager>& docks) noexcept {
    docks_ = WeakPtr<ui::DockManager>(docks);
    if (import_) {
        import_->SetElement(SharedPtr<ui::Element>(docks));
    }
}

void MeshMorphTools::Release() noexcept {
    requestRedraw_ = {};
    if (const SharedPtr<MorphTargetTab> tab = Move(tab_)) {
        tab->Release();
    }

    if (const SharedPtr<MorphTargetImport> import = Move(import_)) {
        import->Release();
    }

    if (const SharedPtr<MorphTargetEdits> edits = Move(edits_)) {
        edits->Release();
    }

    if (const SharedPtr<MorphTargetState> state = Move(state_)) {
        (void)state->OnWeightsChanged().RemoveAll(this);
        state->Release();
    }

    docks_ = {};
    settleFrames_ = 0;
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
        const bool open = docks->IsOpenInGroup(SkeletalMeshEditorMorphTargetsTab);
        if (tabOpen_ && !open) {
            state_->ClearWeights();
        }

        tabOpen_ = open;
    }

    auto written = state_->WriteTo(component);
    if (settleFrames_ > 0 && --settleFrames_ == 0) {
        // Realtime이 꺼진 화면에 바뀌던 순간의 velocity(모션 블러·TSR)가 남지 않게 한 번 더 그린다.
        (void)requestRedraw_.ExecuteIfBound();
    }

    return written;
}

void MeshMorphTools::HandleWeightsChanged() noexcept {
    // 다음 Write가 새 값을 쓰고, 그다음 Write가 한 번 더 그리게 한다.
    settleFrames_ = 2;
    (void)requestRedraw_.ExecuteIfBound();
}

} // namespace rocks::editor
