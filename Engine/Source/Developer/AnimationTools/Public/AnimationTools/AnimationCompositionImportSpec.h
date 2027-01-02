#pragma once

#include <AnimationTools/ClipImportCurve.h>
#include <AnimationTools/ClipImportEvent.h>
#include <AnimationTools/CompositionImportBlend.h>
#include <AnimationTools/CompositionImportSection.h>
#include <AnimationTools/CompositionImportSubstitution.h>
#include <AnimationTools/CompositionImportTrack.h>
#include <Core/Containers/Span.h>
#include <Object/AssetId.h>

// 애니메이션 컴포지션 임포트 명세다(Docs/Design/UnrealExchange 21.5절). 기본값은
// AnimationComposition 기본값과 같다. span은 ImportAnimationComposition이 끝날 때까지 산다.
//
// 사용 예(임포터 Import 안):
//   const CompositionImportSegment segments[] = {{swingId, 0.0f, 0.75f}};
//   const CompositionImportTrack tracks[] = {{"DefaultSlot", segments}};
//   const CompositionImportSection sections[] = {{"Default"}};
//   AnimationCompositionImportSpec spec;
//   spec.skeleton = skeletonId;
//   spec.tracks = tracks;
//   spec.sections = sections;
//   auto output = context.Output({}, TypeIdOf<AnimationComposition>());
//   return ImportAnimationComposition(context, output.Value(), spec);
namespace rocks {

struct AnimationCompositionImportSpec {
    // 참조할 스켈레톤이다(필수).
    AssetId skeleton{};
    // 구성을 가져올 컴포지션이다(21.9절). 비어 있지 않으면 출력은 파생 컴포지션이 되고, 아래에서는
    // substitutions만 쓴다. 나머지는 모두 부모의 것이라 출력에 적지 않는다.
    AssetId parent{};
    // 부모의 클립 대신 쓸 클립이다. parent가 비어 있으면 쓰지 않는다.
    Span<const CompositionImportSubstitution> substitutions{};
    // 슬롯 트랙과 섹션이다(독립 컴포지션이면 하나 이상). 섹션은 서비스가 시작 시간 순으로 정렬한다.
    Span<const CompositionImportTrack> tracks{};
    Span<const CompositionImportSection> sections{};
    Span<const ClipImportCurve> curves{};
    // 이벤트(서비스가 (시간, 트랙) 순으로 정렬한다)와 이벤트 트랙 이름이다.
    Span<const ClipImportEvent> events{};
    Span<const StringView> eventTracks{};
    // 재생 설정이다.
    CompositionImportBlend blendIn;
    CompositionImportBlend blendOut;
    float blendOutTriggerTime = -1.0f;
    bool autoBlendOut = true;
    float rateScale = 1.0f;
    // 시간 늘이기에 쓸 자체 커브의 이름이다. 비어 있으면 쓰지 않는다.
    StringView timeStretchCurve{};
    // 이끌 동기 그룹과, 마커를 뽑을 트랙의 슬롯이다. 비어 있으면 이끌지 않는다. 슬롯만 비어 있으면
    // 첫 트랙이다.
    StringView syncGroup{};
    StringView syncSlot{};
    // 재임포트에서도 이벤트·이벤트 트랙·재생 설정을 명세 값으로 바꾼다. 거짓이면 보존한다.
    bool replaceSettingsOnReimport = false;
};

} // namespace rocks
