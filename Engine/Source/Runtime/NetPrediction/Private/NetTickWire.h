#pragma once

#include <NetBase/NetBitReader.h>
#include <NetBase/NetBitWriter.h>
#include <NetBase/NetTick.h>

// Input과 Clock frame의 문법이다(Docs/Design/GameNetworking 9.17절).
//
//   Input := worldEpoch(4) newestTick(32) count-1(4)
//   Clock := worldEpoch(4) serverTick(32) paused(1) hasScale(1) [timeScale(32)]
//            hasMargin(1) [margin(부호 있는 12, 1/16 tick) marginTick(32)]
namespace rocks::net {

// Input 하나의 NetPacketItem::kind다. NetRecordKind·NetTokenItemKind·NetRpcItemKind와 겹치지
// 않는다. first가 newestTick, second가 count다.
inline constexpr uint32 NetInputItemKind = 6;
// Input 하나가 싣는 tick의 상한이다.
inline constexpr uint32 NetMaxInputTicks = 16;

// 배율이 scale일 때 tick 하나의 실제 길이다. scale은 0보다 크다. 거의 멈춘 배율도 한 시간으로
// 자른다.
uint64 ScaleTickNs(uint64 tickNs, float scale) noexcept;

struct NetInputFrame {
    uint8 worldEpoch = 0; // 하위 4 bit만 싣는다
    NetTick newest;
    uint32 count = 0; // 1–NetMaxInputTicks. newest까지 번호가 이어진다
};

struct NetClockFrame {
    uint8 worldEpoch = 0; // 하위 4 bit만 싣는다
    NetTick serverTick;
    bool paused = false;
    float timeScale = 1.0F;
    // false면 잰 것이 없다.
    bool hasMargin = false;
    double margin = 0.0;
    NetTick marginTick{};
};

void WriteInputFrame(NetBitWriter& writer, const NetInputFrame& frame) noexcept;
void WriteClockFrame(NetBitWriter& writer, const NetClockFrame& frame) noexcept;
// 읽는다. frame이 거기서 끝나지 않거나 값이 범위 밖이면 거짓이다.
bool ReadInputFrame(NetBitReader& reader, NetInputFrame& frame) noexcept;
bool ReadClockFrame(NetBitReader& reader, NetClockFrame& frame) noexcept;

} // namespace rocks::net
