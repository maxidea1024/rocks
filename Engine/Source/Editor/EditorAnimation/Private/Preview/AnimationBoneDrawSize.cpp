#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationBoneDrawSize.h"

#include "../AssetObject.h"
#include "../EditorAnimationLog.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <EditorBackend/AssetEditing/RecordedEdit.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>

namespace rocks::editor {

namespace animation_bone_draw_size {

// 실행 취소 목록에 보이는 이름이다.
constexpr StringView EditTitle = "Set Bone Draw Size";

} // namespace animation_bone_draw_size

void AnimationBoneDrawSize::Start(StartArgs&& args) noexcept {
    args_ = Move(args);
}

void AnimationBoneDrawSize::Release() noexcept {
    args_ = {};
    mesh_ = {};
    preview_ = {};
}

void AnimationBoneDrawSize::Follow(ObjectHandle mesh, double saved) noexcept {
    if (!(mesh_ == mesh)) {
        mesh_ = mesh;
        preview_ = {};
    }

    saved_ = math::Max(saved, MinBoneDrawSize);
}

bool AnimationBoneDrawSize::CanEdit() const noexcept {
    return !isLocked_ && !mesh_.IsNull() && args_.packages != nullptr && args_.history != nullptr &&
           IsWritableObject(*args_.packages, mesh_);
}

void AnimationBoneDrawSize::ShowPreview(const Optional<double>& size) noexcept {
    const double before = Value();
    preview_ = size;
    if (Value() != before) {
        (void)args_.onChanged.ExecuteIfBound();
    }
}

void AnimationBoneDrawSize::Preview(double size) noexcept {
    ShowPreview(math::Max(size, MinBoneDrawSize));
}

void AnimationBoneDrawSize::CancelPreview() noexcept {
    ShowPreview({});
}

void AnimationBoneDrawSize::Commit(double size) noexcept {
    // 메시의 값은 float다.
    const auto next = static_cast<float>(math::Max(size, MinBoneDrawSize));
    const double before = Value();
    if (CanEdit() && static_cast<double>(next) != saved_) {
        if (auto written = Write(next)) {
            saved_ = static_cast<double>(next);
        } else {
            Log::Warning(LogEditorAnimation, "The bone draw size could not be set ({Error})",
                         ErrorCodeName(written.Error()));
        }
    }

    preview_ = {};
    if (Value() != before) {
        (void)args_.onChanged.ExecuteIfBound();
    }
}

Result<void> AnimationBoneDrawSize::Write(float size) noexcept {
    EditorPackageSet& packages = *args_.packages;
    const auto set = [&packages, mesh = mesh_, size]() noexcept {
        return WriteObject<SkeletalMesh>(packages.Registry(), packages.Access(), mesh,
                                         [size](SkeletalMesh& value) noexcept {
                                             value.boneDrawSize = size;
                                             return Result<void>::Success();
                                         });
    };
    return EditRecorded(*args_.history, packages, animation_bone_draw_size::EditTitle,
                        Span<const ObjectHandle>(&mesh_, 1), RecordedWrite::CreateLambda(set));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
