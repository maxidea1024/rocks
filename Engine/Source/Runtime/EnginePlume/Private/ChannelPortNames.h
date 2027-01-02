#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

// 효과 채널 포트의 이름·판·성분 수다(Docs/Design/Plume/12-GameplayIntegration/
// 12.15-Pu11c1ChannelPorts.ko.md 12.15.5·12.15.6절 — UE NiagaraDataInterfaceDataChannelWrite.cpp·
// NiagaraDataInterfaceDataChannelRead.cpp의 이름 그대로). 서술 테이블과 실행 객체가 같이 쓴다.
namespace rocks::channel_port {

inline constexpr StringView WriteType = "ChannelWritePort";
inline constexpr StringView WriteMemberPin = "DataChannelWrite";
inline constexpr StringView ReadType = "ChannelReadPort";
inline constexpr StringView ReadMemberPin = "DataChannelRead";

// 함수 판이다(UE 쓰기 DI는 판이 없다, 읽기 DI는 SpawnConditional만 판 1 — c1b).
inline constexpr uint32 FunctionVersion = 0;

// 쓰기 함수
inline constexpr StringView Num = "Num";
inline constexpr StringView Write = "Write";
inline constexpr StringView Append = "Append";
// 읽기 함수
inline constexpr StringView Read = "Read";
inline constexpr StringView Consume = "Consume";

// 고정 인자 성분 수다(bool·int 한 성분).
inline constexpr uint32 NumOutputs = 1;
inline constexpr uint32 WriteFixedInputs = 2;    // Emit, Index
inline constexpr uint32 AppendFixedInputs = 1;   // Emit
inline constexpr uint32 WriteFixedOutputs = 1;   // Success
inline constexpr uint32 ReadFixedInputs = 1;     // Index
inline constexpr uint32 ReadFixedOutputs = 1;    // Success
inline constexpr uint32 ConsumeFixedInputs = 1;  // Consume
inline constexpr uint32 ConsumeFixedOutputs = 2; // Success, Index

// 가변 핀이 받는 타입이다(채널에 둘 수 있는 내장 값 타입 — half·matrix 빼고, UE IsAllowedType,
// 12.14.5절 표).
inline constexpr StringView VariadicTypes[] = {
    "float", "vec2", "vec3", "vec4", "color", "quat", "position", "int", "bool", "id", "randInfo",
};

} // namespace rocks::channel_port
