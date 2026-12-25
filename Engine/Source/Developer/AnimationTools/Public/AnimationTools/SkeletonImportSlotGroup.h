#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 스켈레톤 임포트 명세의 애니메이션 슬롯 그룹 하나다(AnimationSlotGroup 필드 — 이름은 문자열,
// Docs/Design/UnrealExchange 21.2절). slots는 ImportSkeleton이 끝날 때까지 산다.
struct SkeletonImportSlotGroup {
    StringView name{};
    Span<const StringView> slots{};
};

} // namespace rocks
