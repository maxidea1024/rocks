#include "MeshSkeletonTools.h"

#include "../EditorMeshLog.h"
#include "../MeshNotice.h"
#include "SkeletonTree.h"
#include "SkeletonTreePanel.h"
#include "SkinnedBoneNames.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorMesh/MeshEditorIds.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Application/Application.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

namespace rocks::editor {

namespace mesh_skeleton_tools_file {

namespace {

constexpr TextLiteral OpenTabFailedText =
    Loc("SkeletonTree.OpenTabFailed", "The Skeleton Tree tab could not be opened.");

} // namespace

} // namespace mesh_skeleton_tools_file

using namespace mesh_skeleton_tools_file;

MeshSkeletonTools::~MeshSkeletonTools() noexcept {
    Release();
}

Result<void> MeshSkeletonTools::Start(StartArgs&& args) noexcept {
    if (args.document == nullptr || !args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (state_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    NamePool* const names = args.document->History().Registry().Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto state = SharedPtr<SkeletonState>::TryMake(allocator_, allocator_);
    auto options =
        SharedPtr<SkeletonViewOptions>::TryMake(allocator_, allocator_, args.config, args.services);
    auto bones = SharedPtr<SkeletonBonePose>::TryMake(allocator_, allocator_);
    auto editing = SharedPtr<SkeletonEditing>::TryMake(allocator_, allocator_);
    auto commands = SharedPtr<SkeletonCommands>::TryMake(allocator_, allocator_);
    auto reduction = SharedPtr<SkeletonBoneReduction>::TryMake(allocator_, allocator_);
    auto tab = SharedPtr<SkeletonTreeTab>::TryMake(allocator_, allocator_);
    auto detailsTab = SharedPtr<SkeletonDetailsTab>::TryMake(allocator_, allocator_);
    if (!state || !options || !bones || !editing || !commands || !reduction || !tab ||
        !detailsTab) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto writer = UniquePtr<PreviewBonePoseWriter>::TryMake(allocator_, allocator_, bones.Value(),
                                                            *names, Move(args.posePaused));
    if (!writer) {
        return Result<void>::Failure(writer.Error());
    }

    if (auto started = state.Value()->Start({.document = args.document, .mesh = args.mesh});
        !started) {
        return started;
    }

    auto started = bones.Value()->Start({.document = args.document, .window = args.window});
    if (started) {
        started = editing.Value()->Start({.document = args.document,
                                          .packages = args.packages,
                                          .mesh = args.mesh,
                                          .state = state.Value(),
                                          .window = args.window,
                                          .platform = args.platform});
    }

    if (started) {
        started = commands.Value()->Start(
            {.editing = editing.Value(),
             .shell = args.commands,
             .bones = bones.Value(),
             .state = state.Value(),
             .beginRename = Delegate<void(const SkeletonItemRef&)>::CreateRaw(
                 this, &MeshSkeletonTools::BeginRename)});
    }

    if (started) {
        started = reduction.Value()->Start({.document = args.document,
                                            .commands = args.editCommands,
                                            .mesh = args.mesh,
                                            .state = state.Value(),
                                            .window = args.window});
    }

    if (started) {
        started = tab.Value()->Start({.state = state.Value(),
                                      .options = options.Value(),
                                      .editing = editing.Value(),
                                      .commands = commands.Value(),
                                      .reduction = reduction.Value(),
                                      .shaper = args.shaper,
                                      .platform = args.platform});
    }

    if (started) {
        started = detailsTab.Value()->Start({.state = state.Value(),
                                             .editing = editing.Value(),
                                             .bones = bones.Value(),
                                             .poseSource = Move(args.poseSource),
                                             .curves = args.curves,
                                             .curveEdits = args.curveEdits,
                                             .shaper = args.shaper,
                                             .platform = args.platform});
    }

    if (!started) {
        tab.Value()->Release();
        reduction.Value()->Release();
        commands.Value()->Release();
        editing.Value()->Release();
        bones.Value()->Release();
        state.Value()->Release();
        return started;
    }

    names_ = names;
    state_ = Move(state.Value());
    options_ = Move(options.Value());
    bones_ = Move(bones.Value());
    writer_ = Move(writer.Value());
    editing_ = Move(editing.Value());
    commands_ = Move(commands.Value());
    reduction_ = Move(reduction.Value());
    tab_ = Move(tab.Value());
    detailsTab_ = Move(detailsTab.Value());
    window_ = args.window;
    return Result<void>::Success();
}

void MeshSkeletonTools::SetDocks(const SharedPtr<ui::DockManager>& docks) noexcept {
    docks_ = WeakPtr<ui::DockManager>(docks);
}

void MeshSkeletonTools::Release() noexcept {
    if (const SharedPtr<SkeletonDetailsTab> detailsTab = Move(detailsTab_)) {
        detailsTab->Release();
    }

    if (const SharedPtr<SkeletonTreeTab> tab = Move(tab_)) {
        tab->Release();
    }

    if (const SharedPtr<SkeletonBoneReduction> reduction = Move(reduction_)) {
        reduction->Release();
    }

    if (const SharedPtr<SkeletonCommands> commands = Move(commands_)) {
        commands->Release();
    }

    if (const SharedPtr<SkeletonEditing> editing = Move(editing_)) {
        editing->Release();
    }

    writer_.Reset();
    if (const SharedPtr<SkeletonBonePose> bones = Move(bones_)) {
        bones->Release();
    }

    if (const SharedPtr<SkeletonViewOptions> options = Move(options_)) {
        options->Release();
    }

    if (const SharedPtr<SkeletonState> state = Move(state_)) {
        state->Release();
    }

    names_ = nullptr;
    docks_ = {};
    window_ = nullptr;
}

// ---- 이름 바꾸기 ----

void MeshSkeletonTools::BeginRename(const SkeletonItemRef& item) noexcept {
    if (auto shown = ShowTab(); !shown) {
        Log::Warning(LogEditorMesh,
                     "Could not open the Skeleton Tree tab to rename an item: {Error}",
                     ErrorCodeName(shown.Error()));
        ShowMeshNotice(allocator_, window_, Text(OpenTabFailedText));
        return;
    }

    SkeletonTree& tree = *tab_->Panel()->Tree();
    const ui::Application* const application = ui::Application::Find(tree);
    tree.BeginRename(item, application != nullptr ? application->LastInputUser() : 0);
}

Result<void> MeshSkeletonTools::ShowTab() noexcept {
    // 독 영역이 없으면 이미 놓인 내용을 쓴다.
    if (const SharedPtr<ui::DockManager> docks = docks_.Lock()) {
        if (auto shown = docks->InvokeTab(SkeletalMeshEditorSkeletonTreeTab); !shown) {
            return shown;
        }
    }

    return tab_ && tab_->Panel() != nullptr ? Result<void>::Success()
                                            : Result<void>::Failure(ErrorCode::NotReady);
}

void MeshSkeletonTools::ShowLod(const SkinnedMeshShared& mesh, uint32 lod) noexcept {
    if (!state_ || lod >= mesh.lods.Size()) {
        return;
    }

    reduction_->SetShownLod(lod);
    Array<Name> required(allocator_);
    Array<Name> weighted(allocator_);
    auto shown = AppendBoneNames(mesh, mesh.lods[lod].requiredBones.View(), required);
    if (shown) {
        shown = AppendBoneNames(mesh, mesh.lods[lod].boneMap.View(), weighted);
    }

    if (shown) {
        const Array<Name>& requiredNames = required;
        const Array<Name>& weightedNames = weighted;
        shown = state_->SetLodBones(requiredNames.View(), weightedNames.View());
    }

    if (!shown) {
        Log::Warning(LogEditorMesh, "The bones of LOD {Lod} could not be shown: {Error}", lod,
                     ErrorCodeName(shown.Error()));
    }
}

Result<bool> MeshSkeletonTools::WritePose(SkeletalMeshComponent& component) noexcept {
    return writer_ ? writer_->Write(component) : Result<bool>::Success(false);
}

void MeshSkeletonTools::ShowPose() noexcept {
    if (detailsTab_) {
        detailsTab_->ShowPose();
    }
}

Result<void> MeshSkeletonTools::AppendBoneNames(const SkinnedMeshShared& mesh,
                                                Span<const uint16> bones,
                                                Array<Name>& out) const noexcept {
    if (bones.IsEmpty()) {
        return Result<void>::Success();
    }

    if (names_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto reserved = out.TryReserve(out.Size() + bones.Size()); !reserved) {
        return reserved;
    }

    for (const uint16 bone : bones) {
        const auto name = FindSkinnedBoneName(mesh, bone, *names_);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (!name.Value().IsNone()) {
            (void)out.TryPushBack(name.Value());
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
