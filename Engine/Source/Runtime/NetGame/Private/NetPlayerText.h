#pragma once

#include "NetRosterText.h"

// 플레이어의 PlayerController·PlayerState·Pawn과 GameState가 이어진 상태를 글로 쓴다
// (net.player — Docs/Design/GameNetworking 6.65절). 읽기만 하고 게임 코드를 부르지 않는다. 계정은
// 적지 않는다.
namespace rocks::net {

// controller와 그 PlayerState·Pawn을 한 줄씩 쓴다. 클라이언트면 게임에 알린 것도 적는다. 오류:
// out의 것.
Result<void> DescribeNetPlayer(World& world, ObjectHandle controller,
                               const NetRosterNumbers& numbers, StringBuilderBase& out) noexcept;

// 이 World의 GameState를 한 줄로 쓴다. 오류: out의 것.
Result<void> DescribeNetGameState(World& world, const NetRosterNumbers& numbers,
                                  StringBuilderBase& out) noexcept;

} // namespace rocks::net
