#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../NoneName.h"
#include "SkeletonEditing.h"
#include "SkeletonSheet.h"
#include "SkeletonState.h"

#include <Core/Text/NamePool.h>
#include <Core/Text/NameText.h>
#include <Localization/Loc.h>

// SkeletonEditing의 블렌드 프로필 편집이다(Docs/Design/MeshEditor 17.9절 MX9e3).
namespace rocks::editor {

namespace skeleton_editing_blend_profiles_file {

namespace {

constexpr StringView CreateTitle = "Create new blend profile.";
constexpr StringView RenameTitle = "Rename Blend Profile";
constexpr StringView RemoveTitle = "Remove Blend Profile";
constexpr StringView DragTitle = "Modify Blend Profile Value";
constexpr StringView SetTitle = "Set Blend Profile Value";
constexpr StringView RecursiveTitle = "Recursively Set Blend Profile Scales";

constexpr TextLiteral NameEmptyText =
    Loc("SkeletonTree.BlendProfile.NameEmpty", "Blend profiles must have a name!");
constexpr TextLiteral NameUsedText = Loc("SkeletonTree.BlendProfile.NameUsed", "Name in use!");

} // namespace

} // namespace skeleton_editing_blend_profiles_file

using namespace skeleton_editing_blend_profiles_file;

// ---- 이름 ----

bool SkeletonEditing::ValidateBlendProfileName(Name current, StringView text,
                                               Text& error) const noexcept {
    const StringView name = text.TrimAscii();
    if (name.IsEmpty()) {
        error = Text(NameEmptyText);
        return false;
    }

    if (IsNoneName(name)) {
        error = NoneNameText(name);
        return false;
    }

    if (!IsStorableName(allocator_, name)) {
        error = UnstorableNameText();
        return false;
    }

    // 풀에 없는 글이면 쓰는 프로필도 없다. 새로 만들 때 있는 이름은 그 프로필을 고르는 것이다.
    const Result<Name> known =
        Names() != nullptr ? Names()->TryFind(name) : Result<Name>::Failure(ErrorCode::NotReady);
    if (!known || current.IsNone() || known.Value() == current ||
        FindBlendProfile(args_.state->Model().BlendProfiles(), known.Value()) == nullptr) {
        return true;
    }

    error = Text(NameUsedText);
    return false;
}

Result<Name> SkeletonEditing::CreateBlendProfile(StringView text,
                                                 BoneBlendProfileMode mode) noexcept {
    const auto failed = [this](ErrorCode code) noexcept {
        return Result<Name>::Failure(
            NotifyFailed(CreateTitle, code, Subject::BlendProfiles).Error());
    };
    Text error;
    if (Names() == nullptr || !ValidateBlendProfileName({}, text, error)) {
        return failed(ErrorCode::InvalidArgument);
    }

    const auto name = Names()->TryIntern(text.TrimAscii());
    if (!name) {
        return failed(name.Error());
    }

    if (const BoneBlendProfile* const known =
            FindBlendProfile(args_.state->Model().BlendProfiles(), name.Value())) {
        return Result<Name>::Success(known->name);
    }

    auto created =
        Edit(CreateTitle,
             SheetEdit::CreateLambda([made = name.Value(), mode](SkeletonSheet& sheet,
                                                                 Array<SkeletonItemRef>&) noexcept {
                 return sheet.BlendProfiles().Create(made, mode);
             }),
             Subject::BlendProfiles);
    return created ? Result<Name>::Success(name.Value()) : Result<Name>::Failure(created.Error());
}

Result<Name> SkeletonEditing::RenameBlendProfile(Name profile, StringView text) noexcept {
    const auto failed = [this](ErrorCode code) noexcept {
        return Result<Name>::Failure(
            NotifyFailed(RenameTitle, code, Subject::BlendProfiles).Error());
    };
    Text error;
    // 빈 profile은 새 프로필의 검사라 먼저 거른다.
    if (profile.IsNone() || Names() == nullptr ||
        FindBlendProfile(args_.state->Model().BlendProfiles(), profile) == nullptr ||
        !ValidateBlendProfileName(profile, text, error)) {
        return failed(ErrorCode::InvalidArgument);
    }

    const auto name = Names()->TryIntern(text.TrimAscii());
    if (!name) {
        return failed(name.Error());
    }

    auto renamed =
        Edit(RenameTitle,
             SheetEdit::CreateLambda([&profile, &next = name.Value()](
                                         SkeletonSheet& sheet, Array<SkeletonItemRef>&) noexcept {
                 return sheet.BlendProfiles().Rename(profile, next);
             }),
             Subject::BlendProfiles);
    return renamed ? Result<Name>::Success(name.Value()) : Result<Name>::Failure(renamed.Error());
}

Result<void> SkeletonEditing::RemoveBlendProfile(Name profile) noexcept {
    if (!args_.state ||
        FindBlendProfile(args_.state->Model().BlendProfiles(), profile) == nullptr) {
        return NotifyFailed(RemoveTitle, ErrorCode::InvalidArgument, Subject::BlendProfiles);
    }

    return Edit(
        RemoveTitle,
        SheetEdit::CreateLambda([profile](SkeletonSheet& sheet, Array<SkeletonItemRef>&) noexcept {
            return sheet.BlendProfiles().Remove(profile);
        }),
        Subject::BlendProfiles);
}

// ---- 값 ----

Result<void> SkeletonEditing::SetBlendScale(Name profile, const SkeletonItemRef& joint, float scale,
                                            bool dragged) noexcept {
    const StringView title = dragged ? DragTitle : SetTitle;
    if (!args_.state || !CanHold(SkeletonItemKind::SkeletonSocket, joint) ||
        FindBlendProfile(args_.state->Model().BlendProfiles(), profile) == nullptr) {
        // 칸을 고치는 동안 스켈레톤이 바뀌었다.
        return NotifyFailed(title, ErrorCode::InvalidArgument, Subject::BlendProfiles);
    }

    return Edit(
        title,
        SheetEdit::CreateLambda(
            [&profile, &joint, scale](SkeletonSheet& sheet, Array<SkeletonItemRef>&) noexcept {
                return sheet.BlendProfiles().SetScale(profile, joint.name, scale, false);
            }),
        Subject::BlendProfiles);
}

Optional<Name> SkeletonEditing::SingleBlendBone() const noexcept {
    Optional<Name> bone;
    if (!args_.state) {
        return bone;
    }

    for (const SkeletonItemRef& ref : args_.state->Selection().Items()) {
        if (ref.kind != SkeletonItemKind::Bone) {
            continue;
        }

        if (bone.HasValue()) {
            return {};
        }

        bone = ref.name;
    }

    return bone;
}

bool SkeletonEditing::CanSetBlendScaleRecursive(Name profile) const noexcept {
    const Optional<Name> bone = SingleBlendBone();
    return bone.HasValue() && CanEdit(SkeletonItemKind::Bone) &&
           CanHold(SkeletonItemKind::SkeletonSocket,
                   SkeletonItemRef{.kind = SkeletonItemKind::Bone, .name = bone.Value()}) &&
           FindBlendProfile(args_.state->Model().BlendProfiles(), profile) != nullptr;
}

Result<void> SkeletonEditing::SetBlendScaleRecursive(Name profile) noexcept {
    if (!CanSetBlendScaleRecursive(profile)) {
        return NotifyFailed(RecursiveTitle, ErrorCode::InvalidArgument, Subject::BlendProfiles);
    }

    const Name bone = SingleBlendBone().Value();
    return Edit(RecursiveTitle,
                SheetEdit::CreateLambda([&profile, &bone](SkeletonSheet& sheet,
                                                          Array<SkeletonItemRef>&) noexcept {
                    SkeletonBlendProfiles& profiles = sheet.BlendProfiles();
                    const BoneBlendProfile* const found = FindBlendProfile(profiles.All(), profile);
                    return found != nullptr
                               ? profiles.SetScale(profile, bone, BlendScaleOf(*found, bone), true)
                               : Result<void>::Failure(ErrorCode::NotFound);
                }),
                Subject::BlendProfiles);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
