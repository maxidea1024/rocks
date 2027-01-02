#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigState.h"

#include "../AssetObject.h"
#include "../EditorAnimationLog.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <IkRig/IkRig.generated.h>
#include <IkRig/IkRig.h>
#include <IkRig/IkRigBinding.h>
#include <IkRig/IkRigTemplate.h>

namespace rocks::editor {

IkRigState::IkRigState(Allocator& allocator, const TextContextSnapshot& context) noexcept
    : allocator_(allocator), snapshot_(allocator), selection_(allocator),
      messages_(allocator, context,
                IkRigMessages::RevealHandler::CreateRaw(this, &IkRigState::Reveal)),
      issues_(allocator), bindIssues_(allocator) {
}

Result<void> IkRigState::Start(const IkRigRecordArgs& args) noexcept {
    if (args.document == nullptr || args.commands == nullptr || args.packages == nullptr ||
        args.rig.IsNull() || args.packages->Registry().Names() == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    args_ = args;
    seen_ = args.document->Revision();
    auto read = Read();
    if (!read) {
        args_ = {};
    }

    return read;
}

void IkRigState::Release() noexcept {
    args_ = {};
}

bool IkRigState::CanEdit() const noexcept {
    return args_.packages != nullptr && IsWritableObject(*args_.packages, args_.rig);
}

bool IkRigState::Update() noexcept {
    if (args_.document == nullptr ||
        (!wantsReload_ && args_.document->Revision() == seen_ && StampOfMesh() == meshStamp_)) {
        return false;
    }

    isMeshRead_ = isMeshRead_ && !wantsReload_;
    wantsReload_ = false;
    seen_ = args_.document->Revision();
    const auto read = Read();
    const ErrorCode problem = read ? ErrorCode::None : read.Error();
    if (problem != problem_) {
        problem_ = problem;
        if (!read) {
            Log::Warning(LogEditorAnimation, "The IK rig could not be read: {Error}",
                         ErrorCodeName(problem));
        }
    }

    return read.IsOk();
}

IkRigState::MeshStamp IkRigState::StampOfMesh() const noexcept {
    const EditorPackageSet& packages = *args_.packages;
    const auto generation = [&packages](AssetId asset) noexcept -> uint64 {
        const EditorPackageInfo* const open = asset.IsNull() ? nullptr : packages.Find(asset);
        return open != nullptr ? open->generation : 0;
    };
    if (mesh_.IsNull()) {
        return {};
    }

    const AssetIndex* const index = packages.Index();
    return {.index = index != nullptr ? index->Revision() : 0,
            .mesh = generation(mesh_),
            .skeleton = meshBones_ ? generation(meshBones_->SkeletonAsset()) : 0};
}

Result<void> IkRigState::Read() noexcept {
    EditorPackageSet& packages = *args_.packages;
    if (auto read = snapshot_.Read(packages, args_.rig); !read) {
        return read;
    }

    ++revision_;

    AssetId mesh{};
    auto found = ReadObject<IkRig>(packages.Registry(), packages.Access(), args_.rig,
                                   [&](const IkRig& rig) noexcept {
                                       mesh = rig.previewMesh.asset;
                                       return Result<void>::Success();
                                   });
    if (!found) {
        return found;
    }

    if (!isMeshRead_ || mesh != mesh_ || !(StampOfMesh() == meshStamp_)) {
        ReadMesh(mesh);
        // 읽느라 연 패키지까지 본 값이다.
        meshStamp_ = StampOfMesh();
    }

    selection_.Follow(snapshot_);
    Array<IkRigIssue> issues(allocator_);
    Array<IkRigBindIssue> bindIssues(allocator_);
    if (auto checked = Check(issues, bindIssues); !checked) {
        return checked;
    }

    issues_ = Move(issues);
    bindIssues_ = Move(bindIssues);
    return messages_.ShowIssues(issues_.View(), bindIssues_.View(), snapshot_,
                                *packages.Registry().Names());
}

void IkRigState::ReadMesh(AssetId mesh) noexcept {
    isMeshRead_ = true;
    if (mesh != mesh_) {
        // 앞의 메시에서 만든 글이다.
        messages_.ClearNotes();
    }

    mesh_ = mesh;
    meshBones_ = {};
    if (mesh.IsNull()) {
        return;
    }

    auto read = IkRigMesh::Read(*args_.packages, mesh, allocator_);
    if (!read) {
        Log::Warning(LogEditorAnimation, "The preview mesh {Mesh} could not be read: {Error}", mesh,
                     ErrorCodeName(read.Error()));
        return;
    }

    meshBones_ = Move(read.Value());
}

Result<void> IkRigState::Check(Array<IkRigIssue>& issues,
                               Array<IkRigBindIssue>& bindIssues) noexcept {
    ObjectRegistry& registry = args_.packages->Registry();
    const ObjectAccessContext access = args_.packages->Access();
    auto checked = ValidateIkRig(registry, access, args_.rig, issues);
    if (!checked) {
        return checked;
    }

    auto made = BuildIkRigTemplate(registry, access, args_.rig, allocator_, IkRigIssueReport::None);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    template_ = Move(made.Value());
    if (!meshBones_) {
        return Result<void>::Success();
    }

    auto bound = BindIkRig(template_, meshBones_->Input(), allocator_);
    return bound ? bindIssues.TryAppend(bound.Value()->Issues())
                 : Result<void>::Failure(bound.Error());
}

void IkRigState::Reveal(const IkRigMessageTarget& target) noexcept {
    Result<void> shown = Result<void>::Success();
    if (!target.solver.IsNull()) {
        shown = selection_.SetSolvers(Span<const ObjectHandle>(&target.solver, 1));
    } else if (!target.chain.IsNone()) {
        shown = selection_.SetChains(Span<const Name>(&target.chain, 1));
    } else if (!target.goal.IsNone()) {
        const IkRigItem goal{.kind = IkRigItemKind::Goal, .name = target.goal};
        shown = selection_.SetItems(Span<const IkRigItem>(&goal, 1));
    }

    if (!shown) {
        Log::Warning(LogEditorAnimation, "The item of a message could not be selected: {Error}",
                     ErrorCodeName(shown.Error()));
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
