#pragma once

#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <PoseRetarget/RetargetGameValue.h>
#include <PoseRetarget/RetargetGameValueKind.h>

namespace rocks::commandlet_host {

// 명령행에 적은 게임 값을 읽는다: 숫자 "0.5", 참거짓 "true"·"false"·"on"·"off", 벡터 "x,y,z", 회전
// "pitch,yaw,roll"(도). 모양이 틀리거나 유한하지 않으면 거짓이고 out은 그대로다.
ROCKS_POSERETARGETCOMMANDLETS_API bool ReadGameValue(Name name, RetargetGameValueKind kind,
                                                     StringView text,
                                                     RetargetGameValue& out) noexcept;

// 종류마다의 모양이다(예: Vector → "x,y,z"). 오류 줄이 쓴다.
ROCKS_POSERETARGETCOMMANDLETS_API StringView GameValueForm(RetargetGameValueKind kind) noexcept;

} // namespace rocks::commandlet_host
