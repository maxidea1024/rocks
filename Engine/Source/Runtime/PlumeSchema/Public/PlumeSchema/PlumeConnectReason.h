#pragma once

#include <Base/Types.h>

namespace rocks {

// 스크립트 그래프 연결 판정의 사유 코드다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md
// 6.11.2절). ConnectVerdict::reasonCode 값이고 영어 문구는
// PlumeGraphSchema::ConnectReasonMessage다. 거부 사유와 경고
// 사유(LossyConversion·ConversionInserted — 연결은 한다)가 있다.
enum class PlumeConnectReason : uint32 {
    None = 0,
    TypeMismatch = 1,
    Cycle = 2,
    UnknownType = 3,
    LossyConversion = 4,
    ConversionInserted = 5,
    NotConnectable = 6,
    // 순환 검사가 실패했다(할당 등 — 순환 여부를 모른다).
    CycleCheckFailed = 7
};

} // namespace rocks
