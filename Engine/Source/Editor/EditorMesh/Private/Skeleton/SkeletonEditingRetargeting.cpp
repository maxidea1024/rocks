#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkeletonEditing.h"
#include "SkeletonSheet.h"
#include "SkeletonState.h"

// SkeletonEditing의 translation retargeting 방식 편집이다(Docs/Design/MeshEditor 17.9절 MX9e2).
namespace rocks::editor {

Result<void> SkeletonEditing::SetRetargetMode(Name bone, BoneTranslationRetarget mode) noexcept {
    if (!args_.state || !CanHold(SkeletonItemKind::SkeletonSocket,
                                 SkeletonItemRef{.kind = SkeletonItemKind::Bone, .name = bone})) {
        // 칸의 메뉴를 연 뒤 스켈레톤이 바뀌었다.
        return NotifyFailed("Set Bone Translation Retargeting Mode", ErrorCode::InvalidArgument,
                            Subject::RetargetModes);
    }

    return Edit("Set Bone Translation Retargeting Mode",
                SheetEdit::CreateLambda(
                    [&bone, mode](SkeletonSheet& sheet, Array<SkeletonItemRef>&) noexcept {
                        return sheet.Retargeting().Set(Span<const Name>(&bone, 1), mode, false);
                    }),
                Subject::RetargetModes);
}

bool SkeletonEditing::CanSetRetargetModeRecursive() const noexcept {
    if (!args_.state || !CanEdit(SkeletonItemKind::Bone)) {
        return false;
    }

    const SkeletonModel& model = args_.state->Model();
    bool any = false;
    for (const SkeletonItemRef& ref : args_.state->Selection().Items()) {
        if (ref.kind == SkeletonItemKind::Bone) {
            any = true;
            // 스켈레톤에 없는 본이거나, 방식의 수가 본의 수와 다른 에셋이면 방식이 없다.
            const uint32 index = model.Find(ref);
            if (index == NoSkeletonItem || !model.Items()[index].retargetMode.HasValue()) {
                return false;
            }
        }
    }

    return any;
}

Result<void> SkeletonEditing::SetRetargetModeRecursive(BoneTranslationRetarget mode) noexcept {
    if (!CanSetRetargetModeRecursive()) {
        return NotifyFailed("Set Bone Translation Retargeting Mode Recursive",
                            ErrorCode::InvalidArgument, Subject::RetargetModes);
    }

    return Edit("Set Bone Translation Retargeting Mode Recursive",
                SheetEdit::CreateLambda(
                    [this, mode](SkeletonSheet& sheet, Array<SkeletonItemRef>&) noexcept {
                        Array<Name> bones(allocator_);
                        for (const SkeletonItemRef& ref : args_.state->Selection().Items()) {
                            if (ref.kind != SkeletonItemKind::Bone) {
                                continue;
                            }

                            if (auto added = bones.TryPushBack(ref.name); !added) {
                                return added;
                            }
                        }

                        return sheet.Retargeting().Set(bones.View(), mode, true);
                    }),
                Subject::RetargetModes);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
