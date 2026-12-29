#include "AnimationSkeletonPreferences.h"

#include <SkeletonView/SkeletonViewSettings.generated.h>

namespace rocks::editor {

namespace animation_skeleton_preferences {

// 설정 필드의 사용자 층 경로다(SkeletonViewSettings의 Settings 지정자, 필드 이름과 같다).
constexpr StringView BoneDrawModeTarget = "Editor.SkeletonView.boneDrawMode";
constexpr StringView LocalAxesModeTarget = "Editor.SkeletonView.localAxesMode";
constexpr StringView MultiColorBonesTarget = "Editor.SkeletonView.multiColorBones";
constexpr StringView FlattenTarget = "Editor.SkeletonView.flattenWhenFiltering";
constexpr StringView HideParentsTarget = "Editor.SkeletonView.hideParentsWhenFiltering";
constexpr StringView BoneIndexTarget = "Editor.SkeletonView.showBoneIndex";

// 열거형은 이름으로 쓴다.
StringView NameOf(BoneDrawMode mode) noexcept {
    switch (mode) {
    case BoneDrawMode::None:
        return "None";
    case BoneDrawMode::Selected:
        return "Selected";
    case BoneDrawMode::SelectedAndParents:
        return "SelectedAndParents";
    case BoneDrawMode::SelectedAndChildren:
        return "SelectedAndChildren";
    case BoneDrawMode::SelectedAndParentsAndChildren:
        return "SelectedAndParentsAndChildren";
    case BoneDrawMode::All:
        break;
    }

    return "All";
}

StringView NameOf(LocalAxesMode mode) noexcept {
    switch (mode) {
    case LocalAxesMode::None:
        return "None";
    case LocalAxesMode::Selected:
        return "Selected";
    case LocalAxesMode::All:
        break;
    }

    return "All";
}

} // namespace animation_skeleton_preferences

template <class Value>
Result<void> AnimationSkeletonPreferences::Set(Value SkeletonViewSettings::* field, Value value,
                                               StringView target, StringView text) noexcept {
    if (Options().*field == value) {
        return Result<void>::Success();
    }

    if (!writer_.IsAttached()) {
        own_.*field = value;
        return Result<void>::Success();
    }

    return writer_.Write(target, text);
}

Result<void> AnimationSkeletonPreferences::SetBoneDrawMode(BoneDrawMode mode) noexcept {
    return Set(&SkeletonViewSettings::boneDrawMode, mode,
               animation_skeleton_preferences::BoneDrawModeTarget,
               animation_skeleton_preferences::NameOf(mode));
}

Result<void> AnimationSkeletonPreferences::SetLocalAxesMode(LocalAxesMode mode) noexcept {
    return Set(&SkeletonViewSettings::localAxesMode, mode,
               animation_skeleton_preferences::LocalAxesModeTarget,
               animation_skeleton_preferences::NameOf(mode));
}

Result<void> AnimationSkeletonPreferences::SetFlag(SkeletonViewFlag flag, bool isSet) noexcept {
    using namespace animation_skeleton_preferences;
    const StringView text = isSet ? StringView("true") : StringView("false");
    switch (flag) {
    case SkeletonViewFlag::FlattenWhenFiltering:
        return Set(&SkeletonViewSettings::flattenWhenFiltering, isSet, FlattenTarget, text);
    case SkeletonViewFlag::HideParentsWhenFiltering:
        return Set(&SkeletonViewSettings::hideParentsWhenFiltering, isSet, HideParentsTarget, text);
    case SkeletonViewFlag::MultiColorBones:
        return Set(&SkeletonViewSettings::multiColorBones, isSet, MultiColorBonesTarget, text);
    case SkeletonViewFlag::ShowBoneIndex:
        break;
    }

    return Set(&SkeletonViewSettings::showBoneIndex, isSet, BoneIndexTarget, text);
}

Result<void> AnimationSkeletonPreferences::Attach(config::ConfigContext& config,
                                                  platform::FileSystem& files) noexcept {
    auto value = writer_.Attach(config, files, GeneratedType<SkeletonViewSettings>::Id());
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    attached_ = static_cast<const SkeletonViewSettings*>(value.Value());
    return Result<void>::Success();
}

void AnimationSkeletonPreferences::Detach() noexcept {
    if (attached_ != nullptr) {
        own_ = *attached_;
    }

    writer_.Detach();
    attached_ = nullptr;
}

} // namespace rocks::editor
