#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "BoneDrawSize.h"

#include "../EditorMeshLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/RecordedEdit.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>

namespace rocks::editor {

BoneDrawSize::~BoneDrawSize() noexcept {
    Release();
}

Result<void> BoneDrawSize::Start(StartArgs&& args) noexcept {
    if (args_.document != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (args.document == nullptr || args.commands == nullptr || args.mesh.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto heard = args.document->AddListener(*this); !heard) {
        return heard;
    }

    args_ = Move(args);
    target_.Set(MeshEditorKind::Skeletal, *args_.document, *args_.commands, args_.mesh);
    Read();
    return Result<void>::Success();
}

void BoneDrawSize::Release() noexcept {
    if (args_.document == nullptr) {
        return;
    }

    args_.document->RemoveListener(*this);
    target_.Reset();
    preview_ = {};
    args_ = {};
}

bool BoneDrawSize::CanEdit() const noexcept {
    return args_.packages != nullptr && target_.CanEdit();
}

void BoneDrawSize::Preview(double size) noexcept {
    const double before = Value();
    preview_ = math::Max(size, MinBoneDrawSize);
    if (Value() != before) {
        (void)args_.onChanged.ExecuteIfBound();
    }
}

void BoneDrawSize::CancelPreview() noexcept {
    const double before = Value();
    preview_ = {};
    if (Value() != before) {
        (void)args_.onChanged.ExecuteIfBound();
    }
}

void BoneDrawSize::Commit(double size) noexcept {
    const auto next = static_cast<float>(math::Max(size, MinBoneDrawSize));
    if (CanEdit() && static_cast<double>(next) != saved_) {
        if (auto written = Write(next); !written) {
            Log::Warning(LogEditorMesh, "The bone draw size could not be set ({Error})",
                         ErrorCodeName(written.Error()));
        }
    }

    // 쓴 값은 문서의 알림으로 이미 읽었다.
    CancelPreview();
}

Result<void> BoneDrawSize::Write(float size) noexcept {
    const auto set = [this, size]() noexcept {
        const auto visited =
            target_.Visit(true, MeshVisitor::CreateLambda([size](const MeshView& view) noexcept {
                              view.skeletalMesh->boneDrawSize = size;
                              return Result<bool>::Success(true);
                          }));
        return visited ? Result<void>::Success() : Result<void>::Failure(visited.Error());
    };
    return EditRecorded(args_.document->History(), *args_.packages, "Set Bone Draw Size",
                        Span<const ObjectHandle>(&args_.mesh, 1), RecordedWrite::CreateLambda(set));
}

void BoneDrawSize::OnRevisionChanged(const EditDocument& document, uint64 revision) noexcept {
    (void)document;
    (void)revision;
    const double before = Value();
    Read();
    if (Value() != before) {
        (void)args_.onChanged.ExecuteIfBound();
    }
}

void BoneDrawSize::Read() noexcept {
    const auto visited =
        target_.Visit(false, MeshVisitor::CreateLambda([this](const MeshView& view) noexcept {
                          saved_ = math::Max(static_cast<double>(view.skeletalMesh->boneDrawSize),
                                             MinBoneDrawSize);
                          return Result<bool>::Success(false);
                      }));
    if (!visited) {
        Log::Warning(LogEditorMesh, "The bone draw size of the mesh could not be read ({Error})",
                     ErrorCodeName(visited.Error()));
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
