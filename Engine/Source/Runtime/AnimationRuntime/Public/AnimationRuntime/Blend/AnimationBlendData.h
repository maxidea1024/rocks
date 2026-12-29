#pragma once

#include <Animation/Blend/AnimationBlend.h>
#include <Animation/Blend/AnimationBlendDiagonal.h>
#include <Animation/Blend/AnimationBlendValidation.h>
#include <AnimationRuntime/Blend/AnimationBlendLayout.h>
#include <AnimationRuntime/Blend/AnimationBlendMarkers.h>
#include <AnimationRuntime/SharedAnimationClip.h>
#include <Core/Containers/Array.h>
#include <Object/AssetId.h>

namespace rocks {

// 애니메이션 블렌드 에셋 하나의 재생 자료다(Docs/Design/AnimationBlend 3.3절). 에셋 객체를 쥐지
// 않으므로 재생이 어느 스레드에서나 읽을 수 있다. ReadAnimationBlendData로 만들고 그 뒤 바꾸지
// 않는다.
//
// 수명: 할당기는 이 값보다 오래 살아야 한다. 스레드: 만든 뒤에는 여러 스레드가 동시에 읽어도 된다.
struct AnimationBlendData {
    explicit AnimationBlendData(Allocator& allocator) noexcept
        : clips(allocator), axes(allocator), samples(allocator), layout(allocator),
          boneSpeeds(allocator), markers(allocator) {
    }

    // 스켈레톤의 대표 에셋 id다. 메시의 스켈레톤과 같아야 재생할 수 있다.
    AssetId skeleton;
    // 에셋의 clips가 같은 순서로 있고, 거기에 없는 가산 기준 클립이 뒤에 붙는다.
    Array<SharedAnimationClip> clips;
    Array<AnimationBlendAxis> axes;
    // 에셋의 samples와 같은 순서다. singleFrameTime은 클립의 재생 길이를 넘지 않는다.
    // useSingleFrame이 거짓이면 0이다.
    Array<AnimationBlendSample> samples;
    // samples의 배치에서 미리 계산한 보간 자료다(4장). 그것을 만들 때 쓴 에셋의 설정도 남긴다. 같은
    // 삼각형을 다시 만들어 보일 때 쓴다(Docs/Design/AnimationGraph 26.4절).
    AnimationBlendLayout layout;
    bool usesGrid = false;
    AnimationBlendDiagonal diagonal = AnimationBlendDiagonal::Tangential;
    // 본과 그 자손의 가중 속도다. 에셋의 boneWeightSpeeds이거나, boneProfile이 있으면 프로필에
    // 적힌 본마다 푼 속도다(5.2절). 비어 있으면 본별 완화를 쓰지 않는다.
    Array<AnimationBlendBoneSpeed> boneSpeeds;
    // 표본을 동기 마커로 맞추는 자료다(6.2절). 에셋이 마커를 쓰지 않으면 비어 있다.
    AnimationBlendMarkers markers;
    // 모든 표본의 가산 종류다. None이 아니면 조준 블렌드다.
    AdditiveType additiveType = AdditiveType::None;
    AnimationBlendRateAxis rateAxis = AnimationBlendRateAxis::None;
    AnimationBlendEventMode eventMode = AnimationBlendEventMode::HighestWeight;
    float weightSpeed = 0.0f;
    bool weightEaseInOut = true;
    bool meshSpaceBoneBlend = false;
    bool loop = true;
    // markers로 맞출 때 처음부터 지난 마커의 수까지 맞출지다.
    bool matchMarkerPhases = false;
    // 표본이 쓰는 클립 가운데 root motion을 켠 것이 있는지다.
    bool hasRootMotion = false;
};

// blend와 그것이 가리키는 스켈레톤, 클립, 가산 기준 클립에서 out을 만든다. 먼저
// ValidateAnimationBlend로 검사한다.
//
// 사용 예(로드가 끝났을 때, 에셋 범위 안):
//   AnimationBlendData data(allocator);
//   AnimationBlendDiagnostic failure;
//   if (auto read = ReadAnimationBlendData(registry, access, blend, data, &failure); !read) {
//       Log::Error(..., AnimationBlendIssueName(failure.issue), failure.index);
//   }
//
// 오류: ValidateAnimationBlend의 오류, 쿠킹 재생 데이터를 읽지 못하면 그 오류(issue
// ClipPlayback — 에디터 패키지의 클립도 여기에 걸린다), 할당 실패다. 실패하면 out은 그대로다.
// 스레드: registry의 소유 스레드.
ROCKS_ANIMATIONRUNTIME_API Result<void>
ReadAnimationBlendData(ObjectRegistry& registry, const ObjectAccessContext& access,
                       const AnimationBlend& blend, AnimationBlendData& out,
                       AnimationBlendDiagnostic* failure = nullptr) noexcept;

} // namespace rocks
