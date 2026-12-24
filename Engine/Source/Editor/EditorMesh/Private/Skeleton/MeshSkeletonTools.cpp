#include "MeshSkeletonTools.h"

#include "../EditorMeshLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <Object/ObjectRegistry.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

namespace rocks::editor {

MeshSkeletonTools::~MeshSkeletonTools() noexcept {
    Release();
}

Result<void> MeshSkeletonTools::Start(const StartArgs& args) noexcept {
    if (args.document == nullptr || !args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (state_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto state = SharedPtr<SkeletonState>::TryMake(allocator_, allocator_);
    auto options =
        SharedPtr<SkeletonViewOptions>::TryMake(allocator_, allocator_, args.config, args.services);
    auto tab = SharedPtr<SkeletonTreeTab>::TryMake(allocator_, allocator_);
    if (!state || !options || !tab) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto started = state.Value()->Start({.document = args.document, .mesh = args.mesh});
        !started) {
        return started;
    }

    if (auto started = tab.Value()->Start(
            {.state = state.Value(), .options = options.Value(), .shaper = args.shaper});
        !started) {
        state.Value()->Release();
        return started;
    }

    names_ = args.document->History().Registry().Names();
    state_ = Move(state.Value());
    options_ = Move(options.Value());
    tab_ = Move(tab.Value());
    return Result<void>::Success();
}

void MeshSkeletonTools::Release() noexcept {
    if (const SharedPtr<SkeletonTreeTab> tab = Move(tab_)) {
        tab->Release();
    }

    if (const SharedPtr<SkeletonViewOptions> options = Move(options_)) {
        options->Release();
    }

    if (const SharedPtr<SkeletonState> state = Move(state_)) {
        state->Release();
    }

    names_ = nullptr;
}

void MeshSkeletonTools::ShowLod(const SkinnedMeshShared& mesh, uint32 lod) noexcept {
    if (!state_ || lod >= mesh.lods.Size()) {
        return;
    }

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

Result<void> MeshSkeletonTools::AppendBoneNames(const SkinnedMeshShared& mesh,
                                                Span<const uint16> bones,
                                                Array<Name>& out) const noexcept {
    if (bones.IsEmpty()) {
        return Result<void>::Success();
    }

    if (mesh.names == nullptr || names_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto reserved = out.TryReserve(out.Size() + bones.Size()); !reserved) {
        return reserved;
    }

    for (const uint16 bone : bones) {
        if (bone >= mesh.bones.RawBoneCount()) {
            continue;
        }

        Name name = mesh.bones.BoneName(bone);
        if (mesh.names != names_) {
            const auto text = mesh.names->Acquire(name);
            if (!text) {
                return Result<void>::Failure(text.Error());
            }

            const auto known = names_->TryFind(text.Value().View());
            if (!known) {
                if (known.Error() == ErrorCode::NotFound) {
                    continue;
                }

                return Result<void>::Failure(known.Error());
            }

            name = known.Value();
        }

        (void)out.TryPushBack(name);
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
