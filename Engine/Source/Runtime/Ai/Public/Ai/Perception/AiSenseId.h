#pragma once

#include <Base/Types.h>

namespace rocks {

// perception 감각 종류 번호다(UE FAISenseID — Docs/Design/AiRuntime 9.8절). perception 시스템의
// 감각 종류 표 자리이고 World마다 등록 순서로 정해진다(내장 감각은 고정 — 9.9절).
using AiSenseId = uint8;

// 감각 없음이다(UE FAISenseID::InvalidID).
inline constexpr AiSenseId InvalidAiSenseId = 255;

// 시스템 하나에 둘 수 있는 감각 종류 수다(UE FPerceptionChannelAllowList의 int32 bit).
inline constexpr usize MaxAiSenses = 32;

} // namespace rocks
