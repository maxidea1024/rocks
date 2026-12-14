#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 회피 그룹 bit 집합이다(Docs/Design/AiRuntime 10.8절 — UE FNavAvoidanceMask의 bGroup0..31).
// Inspector는 Flags enum 체크 목록으로 보인다(EditorMetadata 2장 — UE bool 32개 대신). 캐릭터
// 이동의 자기 그룹·피할 그룹·무시할 그룹이 쓴다.
//
// 사용 예:
//   NavAvoidanceMask avoid = NavAvoidanceMask::Group0 | NavAvoidanceMask::Group3;
ROCKS_ENUM(Flags)
enum class NavAvoidanceMask : uint32 {
    None = 0,
    Group0 = 1u << 0,
    Group1 = 1u << 1,
    Group2 = 1u << 2,
    Group3 = 1u << 3,
    Group4 = 1u << 4,
    Group5 = 1u << 5,
    Group6 = 1u << 6,
    Group7 = 1u << 7,
    Group8 = 1u << 8,
    Group9 = 1u << 9,
    Group10 = 1u << 10,
    Group11 = 1u << 11,
    Group12 = 1u << 12,
    Group13 = 1u << 13,
    Group14 = 1u << 14,
    Group15 = 1u << 15,
    Group16 = 1u << 16,
    Group17 = 1u << 17,
    Group18 = 1u << 18,
    Group19 = 1u << 19,
    Group20 = 1u << 20,
    Group21 = 1u << 21,
    Group22 = 1u << 22,
    Group23 = 1u << 23,
    Group24 = 1u << 24,
    Group25 = 1u << 25,
    Group26 = 1u << 26,
    Group27 = 1u << 27,
    Group28 = 1u << 28,
    Group29 = 1u << 29,
    Group30 = 1u << 30,
    Group31 = 1u << 31,
};

// 모든 그룹이다(UE GroupsToAvoid 기본 0xFFFFFFFF).
inline constexpr NavAvoidanceMask NavAvoidanceAllGroups =
    static_cast<NavAvoidanceMask>(NumericLimits<uint32>::Max());

constexpr NavAvoidanceMask operator|(NavAvoidanceMask a, NavAvoidanceMask b) noexcept {
    return static_cast<NavAvoidanceMask>(static_cast<uint32>(a) | static_cast<uint32>(b));
}

// bit 값이다(회피 자료의 그룹 칸).
constexpr uint32 NavAvoidanceBits(NavAvoidanceMask mask) noexcept {
    return static_cast<uint32>(mask);
}

} // namespace rocks
