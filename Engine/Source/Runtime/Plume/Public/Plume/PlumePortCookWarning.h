#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>

namespace rocks {

// 포트 쿠킹 검사가 찾은 Warning 하나다(Docs/Design/Plume/12-GameplayIntegration/
// 12.15-Pu11c1ChannelPorts.ko.md 12.15.9절 — PUD600). 시스템 쿠킹이 text를 영어 로그 한 줄로,
// kind를 쿠킹 진단 PlumePortCookWarning의 setting으로 남긴다.
// - kind: 포트 class가 정한 검사 종류 번호다(0이 아님 — 채널 포트는 12.15.9절 표).
// - text: 사람이 읽는 영어 글이다(포트·자산 이름 포함).
//
// 수명: 값 타입이다(옮길 수 있다).
struct PlumePortCookWarning {
    explicit PlumePortCookWarning(Allocator& allocator) noexcept : text(allocator) {
    }

    uint32 kind = 0;
    String text;
};

} // namespace rocks
