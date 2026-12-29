#pragma once

#include <Animation/AnimationClip.h>
#include <Core/Optional.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

// 목록에 남길 클립의 조건이다.
struct AnimationClipNeeds {
    // 열린 스켈레톤이다. null이면 남는 클립이 없다.
    ObjectHandle skeleton{};
    // 비어 있으면 가산 종류를 가리지 않는다.
    Optional<AdditiveType> additiveType{};
};

// clip을 놓을 수 있어 보이는지다. 목록을 거를 때 쓰는 것이라 패키지를 열지 않는다. 열려 있는 클립은
// 저장하지 않은 값까지 보고, 닫힌 클립은 색인을 본다. 색인만으로 알 수 없으면(가산 종류 태그가 없는
// 옛 클립) 참이다. 놓을 때는 FindAnimationClipProblem으로 다시 본다.
//
// 사용 예:
//   .filter = AssetPickerFilter::CreateLambda([&](AssetId clip) noexcept {
//       return CouldUseAnimationClip(packages, clip, {.skeleton = skeleton});
//   })
bool CouldUseAnimationClip(EditorPackageSet& packages, AssetId clip,
                           const AnimationClipNeeds& needs) noexcept;

} // namespace rocks::editor
