#pragma once

#include <Animation/Composition/AnimationCompositionSection.h>
#include <Animation/Composition/AnimationCompositionValidation.h>
#include <AnimationRuntime/Composition/AnimationCompositionBlendData.h>
#include <AnimationRuntime/SharedAnimationClip.h>
#include <AnimationRuntime/Composition/AnimationCompositionStretchMarker.h>
#include <AnimationRuntime/Composition/AnimationCompositionTrack.h>

namespace rocks {

// 컴포지션 에셋 하나의 재생 자료다(Docs/Design/AnimationComposition 4.5절). 에셋 객체를 쥐지
// 않으므로 재생과 네트워크 예측이 어느 스레드에서나 읽을 수 있다. ReadAnimationCompositionData로
// 만들고 그 뒤 바꾸지 않는다.
//
// 재생의 타임라인은 sections와 length로 만든다:
//   BuildAnimationCompositionTimeline(data.sections.View(), data.length, links, timeline);
//
// 수명: 할당기는 이 값보다 오래 살아야 한다. 스레드: 만든 뒤에는 여러 스레드가 동시에 읽어도 된다.
// 이벤트의 설정은 자기 타입의 등록을 붙잡으므로 이 값은 그 TypeRegistry보다 먼저 사라져야 한다.
struct AnimationCompositionData {
    explicit AnimationCompositionData(Allocator& allocator) noexcept
        : clips(allocator), tracks(allocator), sections(allocator), events(allocator),
          curves(allocator), stretchMarkers(allocator), syncMarkers(allocator), blendIn(allocator),
          blendOut(allocator) {
    }

    // 스켈레톤의 대표 에셋 id다. 메시의 스켈레톤과 같아야 재생할 수 있다.
    AssetId skeleton;
    // 모든 트랙의 슬롯이 속한 슬롯 그룹이다.
    Name slotGroup;
    // 에셋의 clips가 같은 순서로 있고, 거기에 없는 가산 기준 클립이 뒤에 붙는다.
    Array<SharedAnimationClip> clips;
    // 첫 트랙이 root motion을 낸다.
    Array<AnimationCompositionTrack> tracks;
    Array<AnimationCompositionSection> sections;
    // 자체 이벤트다. 시간은 타임라인 기준이고 time과 time + duration이 컴포지션 길이를 넘지 않는다.
    Array<ClipEvent> events;
    // events에 설정이 있는 것이 있는지다(8.8절). 클립의 이벤트는 클립의 자료가 따로 안다.
    bool hasEventSettings = false;
    Array<ClipCurve> curves;
    // 시간 늘이기 커브를 구운 것이다(5.5절). 쓰지 않으면 비어 있다.
    Array<AnimationCompositionStretchMarker> stretchMarkers;
    // 블렌드 아웃하는 동안 이끌 동기 그룹과, 맞출 트랙의 클립에서 뽑은 마커다(AnimationGraph
    // 18.9절). 마커의 시간은 타임라인 기준이고 시간 순서다. syncGroup이 비었으면 마커도 없다.
    Name syncGroup;
    Array<ClipSyncMarker> syncMarkers;
    AnimationCompositionBlendData blendIn;
    AnimationCompositionBlendData blendOut;
    float blendOutTriggerTime = -1.0f;
    bool autoBlendOut = true;
    // 어느 트랙에든 root motion을 켠 클립이 있는지다(6.3절 — UE UAnimMontage::HasRootMotion).
    // 움직임은 첫 트랙에서만 뽑는다.
    bool hasRootMotion = false;
    float rateScale = 1.0f;
    // 컴포지션 길이(초)다. 가장 긴 트랙의 길이다.
    float length = 0.0f;
};

// composition과 그것이 가리키는 스켈레톤, 클립, 가산 기준 클립, 블렌드 커브에서 out을 만든다. 먼저
// ValidateAnimationComposition으로 검사한다.
//
// 사용 예(로드가 끝났을 때, 에셋 범위 안):
//   AnimationCompositionData data(allocator);
//   AnimationCompositionDiagnostic failure;
//   if (auto read = ReadAnimationCompositionData(registry, access, composition, data, &failure);
//       !read) {
//       Log::Error(..., AnimationCompositionIssueName(failure.issue), failure.index);
//   }
//
// 오류: ValidateAnimationComposition의 오류, 쿠킹 재생 데이터를 읽지 못하면 그 오류(issue
// ClipPlayback — 에디터 패키지의 클립도 여기에 걸린다), 할당 실패다. 실패하면 out은 그대로다.
// 스레드: registry의 소유 스레드.
ROCKS_ANIMATIONRUNTIME_API Result<void>
ReadAnimationCompositionData(ObjectRegistry& registry, const ObjectAccessContext& access,
                             const AnimationComposition& composition, AnimationCompositionData& out,
                             AnimationCompositionDiagnostic* failure = nullptr) noexcept;

} // namespace rocks
