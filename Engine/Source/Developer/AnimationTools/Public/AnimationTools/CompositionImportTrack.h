#pragma once

#include <AnimationTools/CompositionImportSegment.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

// 컴포지션 임포트 명세의 슬롯 트랙 하나다(Docs/Design/UnrealExchange 21.5절 —
// AnimationCompositionSlotTrack). segments는 재생 순서이고 ImportAnimationComposition이 끝날
// 때까지 산다.
namespace rocks {

struct CompositionImportTrack {
    StringView slot{};
    Span<const CompositionImportSegment> segments{};
};

} // namespace rocks
