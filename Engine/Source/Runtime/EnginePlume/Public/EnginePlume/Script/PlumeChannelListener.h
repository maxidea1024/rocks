#pragma once

#include <EnginePlume/PlumeChannelAccess.h>
#include <EnginePlume/Script/PlumeChannelScriptUpdate.h>
#include <Meta/Annotations.h>
#include <Object/Event.h>
#include <Object/Object.h>

namespace rocks {

// Sparks 효과 채널 구독이다(Docs/Design/Plume/12-GameplayIntegration/12.14-Pu11b1ChannelCore.ko.md
// 12.14.9절 — UE SubscribeToNiagaraDataChannel의 delegate를 스크립트 이벤트로). 새 game 원소가
// 소비될 때마다 received를 발행한다.
//
// 사용 예(Sparks):
//   let listener = World.System<PlumeChannelSystem>().Subscribe(impacts, context) ?? return;
//   on listener.Received(update) { let hits = update.reader; ... }
//
// 수명: PlumeChannelSystem.Unsubscribe나 World 끝까지 산다. 스레드: World 게임 스레드 전용이다.
ROCKS_CLASS(ScriptType)
class ROCKS_ENGINEPLUME_API PlumeChannelListener final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit PlumeChannelListener(Allocator& allocator) noexcept;
    ~PlumeChannelListener() noexcept;

    ROCKS_PROPERTY(ScriptAssignable, Params = "update")
    Event<const PlumeChannelScriptUpdate&> received;

    // C++ 구독이다(PlumeChannelSystem이 쓴다 — 0이면 풀렸다).
    ROCKS_NATIVE() PlumeChannelSubscription subscription;
};

} // namespace rocks
