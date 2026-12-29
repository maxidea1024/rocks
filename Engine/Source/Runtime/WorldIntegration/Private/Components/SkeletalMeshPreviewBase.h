#pragma once

#include <Animation/AnimationClip.h>
#include <AnimationRuntime/Attributes/AnimationAttributeSet.h>
#include <AnimationRuntime/ClipBinding.h>
#include <AnimationRuntime/ClipBindingReport.h>
#include <AnimationRuntime/CurveSet.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/SoftObjectRef.h>
#include <WorldIntegration/Components/AnimationClipShared.h>

namespace rocks {

class AnimationAttributeBlendModeTable;
class PoseSkeleton;
class RequiredBones;

// SkeletalMeshComponent가 가산 블렌드를 더할 미리 보기 바탕이다(Docs/Design/AnimationBlend 10.7절).
// 에디터 데이터가 있는 빌드에서만 만든다.
//
// 수명: 할당기는 이 값보다 오래 살아야 한다. 스레드: World의 게임 스레드에서만 쓴다.
struct SkeletalMeshPreviewBase {
    explicit SkeletalMeshPreviewBase(Allocator& allocator) noexcept;

    // 바탕의 시간을 옮긴다. 늘 반복한다.
    void Advance(double moveSeconds) noexcept;

    // 바탕의 자세를 local의 required 평가 목록 칸에 쓴다. component는 작업 버퍼다.
    // 계약(ROCKS_ASSERT): bones에 연결했다(isBound). AddCurves와 AddAttributes도 같다.
    void EvaluatePose(const PoseSkeleton& bones, const RequiredBones& required,
                      Span<Transform3f> local, Span<Transform3f> component) const noexcept;
    // 바탕의 커브에 inOut을 더해 inOut에 쓴다. 오류: 할당 실패. 그때 inOut의 내용은 정하지 않는다.
    Result<void> AddCurves(CurveSet& inOut) noexcept;
    // 바탕의 애니메이션 속성에 inOut의 차이를 더해 inOut에 쓴다. modes는 바탕의 속성을 섞는
    // 방식이고 nullptr이면 모두 Blend다. 오류는 AddCurves와 같다.
    Result<void> AddAttributes(const RequiredBones& required,
                               const AnimationAttributeBlendModeTable* modes,
                               AnimationAttributeSet& inOut) noexcept;

    // 마지막에 준 참조다.
    SoftObjectRef<AnimationClip> clip;
    // 지금 쓰는 사본과 그 에셋이다. clip을 로드하는 동안에는 전의 것이다.
    SharedPtr<const AnimationClipShared> data;
    AssetId dataAsset;
    ClipBinding binding;
    ClipBindingReport report;
    // clip의 로드가 성공이나 실패로 끝났는지다.
    bool isSettled = false;
    // data를 지금 메시의 본과 연결했는지다.
    bool isBound = false;
    double seconds = 0.0;
    // AddCurves와 AddAttributes의 작업 버퍼다.
    CurveSet curves;
    AnimationAttributeSet attributes;
};

} // namespace rocks
