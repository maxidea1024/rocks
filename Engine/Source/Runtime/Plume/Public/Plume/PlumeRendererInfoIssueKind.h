#pragma once

#include <Base/Types.h>

namespace rocks {

// 렌더러 정보 포트의 편집기 문제 종류다(Docs/Design/Plume/09-DataPorts/
// 09.14-Pu8f3RendererInfoPorts.ko.md 9.14.7절 — UE GetFeedback 셋 + Plume 둘). 판정 차례가 이
// 값 차례다(첫 해당 하나만).
enum class PlumeRendererInfoIssueKind : uint8 {
    // 렌더러를 고르지 않았다(UE "No Sprite Renderer selected").
    NoRenderer = 0,
    // 참조를 빌리지 못한다(NotFound·StaleHandle·Destroyed — 실행이 실패하는 경우를 먼저 알린다).
    BrokenReference = 1,
    // 고른 렌더러가 꺼졌다(UE "Renderer is disabled" — 고침은 켜기).
    RendererDisabled = 2,
    // 고른 렌더러가 Outer 판의 renderers에 없다(UE 고아 — 고침은 참조 지우기).
    RendererOrphaned = 3,
    // 고른 렌더러가 이 시스템 활성 slot 고른 판의 렌더러가 아니다(쿠킹 오류를 먼저 알린다).
    RendererOutsideSystem = 4,
};

} // namespace rocks
