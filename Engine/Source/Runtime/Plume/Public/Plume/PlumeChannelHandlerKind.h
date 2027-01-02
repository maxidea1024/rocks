#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 효과 채널 처리기 종류다(UE UNiagaraDataChannel 구체 subclass —
// Docs/Design/Plume/12-GameplayIntegration/12.14-Pu11b1ChannelCore.ko.md 12.14.4절, PUD569).
// - Global: World 하나에 자료 하나(UE UNiagaraDataChannel_Global).
// - Islands: 공간을 섬으로 나누고 섬마다 효과를 띄운다(PU11b3 — 그때까지 Unsupported).
// - GameplayBurst: 격자 칸 키로 자료를 나눈다(PU11b2 — 그때까지 Unsupported).
//
// 사용 예:
//   channel.handler = PlumeChannelHandlerKind::Global;
ROCKS_ENUM()
enum class PlumeChannelHandlerKind : uint8 {
    Global = 0,
    Islands = 1,
    GameplayBurst = 2,
};

} // namespace rocks
