#pragma once

#include "PlumeFrontNone.h"

#include <Core/Text/Name.h>
#include <Plume/PlumeTypeId.h>

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 자료다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// 핀 값 하나다. type이 무효면 오류 값이다(이미 메시지를 남겼다).
struct FrontValue {
    PlumeTypeId type;
    // 성분 IR 값 [first, first + count) — components_ 자리.
    uint32 first = 0;
    uint32 count = 0;
    // 매개변수 맵이면 맵 사슬 머리(entries_ 자리, 빈 맵은 FrontNone).
    bool isMap = false;
    uint32 map = FrontNone;
    // static 값이면 컴파일 때 정해진 int32다(성분은 쓸 때 상수 하나로 만든다).
    bool isStatic = false;
    int32 staticValue = 0;
    // 핀 저장 값으로 만든 값이면 그 byte다(storedBytes_ 자리 — 갱신만 읽는 속성의 기본값,
    // 6.12.13절 PU4f1b). 연결 값·계산 값은 거짓이다.
    bool stored = false;
    uint32 storedOffset = 0;
    uint32 storedSize = 0;
    // 포트 마커면 메시지 subject 이름이다. 성분이 없고 오류 값이 아니다. 넘기는 자리는 넘기고
    // 소비 자리가 메시지 하나를 낸다(9.8.2절): portMissing이 거짓이면 일반 dataPort 값(Blocked —
    // UnsupportedFeature, 06.12.19절 PUD112), 참이면 값을 찾지 못한 포트 맵 읽기(Missing —
    // PortValueMissing, PUD252)다.
    Name blockedPort;
    bool portMissing = false;
    // 포트 값이면 스크립트 포트 테이블 원소 번호다(성분 없음 — 9.8.2절). 아니면 FrontNone이다.
    uint32 port = FrontNone;

    bool IsError() const noexcept {
        return !type.IsValid();
    }

    bool IsBlockedPort() const noexcept {
        return !blockedPort.IsNone();
    }

    bool IsPort() const noexcept {
        return port != FrontNone;
    }
};

} // namespace rocks::plume_compiler_detail
