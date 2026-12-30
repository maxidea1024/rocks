#pragma once

#include <Ai/Eqs/Script/EnvQueryScriptCall.h>
#include <Base/Types.h>
#include <Core/Text/StringView.h>

namespace rocks {

// EQS 스크립트 객체가 가진 native 상태다(Docs/Design/AiRuntime 14.15절). 이름은 실행 객체가 쥐고,
// 객체를 끝내기 전에 비운다.
//
// 스레드: World 게임 스레드 전용이다.
struct EnvQueryScriptCallState {
    // 객체마다 한 번 남기는 진단의 표지다.
    static constexpr uint32 WarnedNotReady = 1u << 0;
    static constexpr uint32 WarnedNotImplemented = 1u << 1;
    static constexpr uint32 WarnedCallFailed = 1u << 2;
    static constexpr uint32 WarnedAddActor = 1u << 3;
    static constexpr uint32 WarnedAddLocation = 1u << 4;
    static constexpr uint32 WarnedContextLocations = 1u << 5;
    static constexpr uint32 WarnedAddVector = 1u << 6;
    static constexpr uint32 ReportedItemType = 1u << 7;
    // ProvideSingleLocation의 실패다(다음 성공이 지운다).
    static constexpr uint32 ReportedLocationError = 1u << 8;
    static constexpr uint32 WarnedContextActors = 1u << 9;

    // 처음이면 표지를 켜고 참이다.
    bool Once(uint32 bit) noexcept {
        const bool first = (reported & bit) == 0;
        reported |= bit;
        return first;
    }

    EnvQueryScriptCall call;
    // 로그에 쓰는 이름이다(context는 클래스 이름, 생성기는 노드 이름).
    StringView label;
    uint32 reported = 0;
};

} // namespace rocks
