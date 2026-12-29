#pragma once

#include <Animation/AnimationClip.h>
#include <Core/Text/StringView.h>

// 클립의 가산 종류를 에셋 색인에 남기는 태그다(Docs/Design/AnimationBlend 10.6.2절). 클립을 열지
// 않고 블렌드에 놓을 수 있는 것만 고를 때 쓴다. 클립을 저장할 때 늘 하나를 쓴다. 이 태그보다 먼저
// 저장한 클립에는 없다.
//
// 사용 예:
//   for (const PackageTag& tag : entry.tags.View()) {
//       if (tag.key.View() == AnimationAdditiveTagKey) {
//           fits = tag.value.View() == AnimationAdditiveTagValue(AdditiveType::LocalSpace);
//       }
//   }
namespace rocks {

inline constexpr StringView AnimationAdditiveTagKey = "Animation.Additive";

constexpr StringView AnimationAdditiveTagValue(AdditiveType type) noexcept {
    switch (type) {
    case AdditiveType::LocalSpace:
        return "LocalSpace";
    case AdditiveType::MeshSpaceRotation:
        return "MeshSpaceRotation";
    default:
        return "None";
    }
}

} // namespace rocks
