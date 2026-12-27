#pragma once

#include <Animation/Composition/AnimationCompositionValidation.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>
#include <PoseRetarget/RetargetResult.h>
#include <PoseRetargetTools/ClipRetargetIssue.h>
#include <PoseRetargetTools/ClipRetargetKind.h>
#include <PoseRetargetTools/ClipRetargetState.h>

namespace rocks {

// 옮길 에셋 하나다(ClipRetargetPlan의 줄). 실행하면 state 아래가 채워진다.
struct ClipRetargetItem {
    explicit ClipRetargetItem(Allocator& allocator) noexcept
        : sourcePath(allocator), targetPath(allocator), clips(allocator),
          compositionIssues(allocator) {
    }

    AssetId source;
    // 원본을 찾지 못했으면 Clip이다.
    ClipRetargetKind kind = ClipRetargetKind::Clip;
    // 원본을 찾지 못하면 비어 있다.
    String sourcePath;
    // 새 에셋의 경로다. 원본을 읽지 못하면 비어 있다.
    String targetPath;
    // 덮어쓰거나 그대로 쓸(Reused) 에셋이다. 새로 만들 것이면 쓴 뒤에 그 id가 된다.
    AssetId target;
    // target을 고쳐 쓴다.
    bool overwrites = false;
    // 고른 것이 아니라 다른 에셋이 필요해서 더한 것이다.
    bool isAdded = false;
    // 가산 클립의 기준 클립이다. 그것도 같은 계획에 있다. 없으면 null이다.
    AssetId baseClip;
    // 컴포지션이 쓰는 클립이다(AnimationComposition::clips의 차례). 모두 같은 계획에 있다.
    Array<AssetId> clips;

    ClipRetargetIssue issue = ClipRetargetIssue::None;
    // issue의 자세한 까닭이다. error만 있을 수도 있다.
    AssetDiagnostic diagnostic;

    ClipRetargetState state = ClipRetargetState::Planned;
    // 프레임마다의 결과에서 까닭마다 처음 생긴 것이다. 클립은 만들었다.
    RetargetResult motion;
    // 옮긴 이동이 틀 때 사라지는 첫 본이다(RetargetedClip::lostTranslation). 클립은 만들었다.
    Name lostTranslation;
    // 옮기지 않은 변환 커브 가운데 켜져 있던 것의 수다.
    uint32 droppedTransformCurves = 0;
    // 만든 컴포지션이 어기는 규칙이다. 있으면 재생할 수 없지만 에셋은 만들었다. 보지 못했으면 비어
    // 있고 diagnostic.error에 까닭이 있다.
    Array<AnimationCompositionDiagnostic> compositionIssues;
};

} // namespace rocks
