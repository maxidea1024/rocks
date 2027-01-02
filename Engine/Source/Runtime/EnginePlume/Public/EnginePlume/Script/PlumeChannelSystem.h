#pragma once

#include <Core/Containers/Array.h>
#include <EnginePlume/PlumeChannelAccessContext.h>
#include <EnginePlume/Script/PlumeChannelListener.h>
#include <EnginePlume/Script/PlumeChannelScriptReader.h>
#include <EnginePlume/Script/PlumeChannelScriptWriter.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Object/SoftObjectRef.h>
#include <Plume/PlumeChannel.h>
#include <ScriptWorld/ScriptWorldSystem.h>

namespace rocks {

// Sparks가 효과 채널에 쓰고 읽는 World 객체다(Docs/Design/Plume/12-GameplayIntegration/
// 12.14-Pu11b1ChannelCore.ko.md 12.14.9절 — UE UNiagaraDataChannelLibrary). C++는
// PlumeChannelSubsystem을 바로 쓴다.
//
// Write·Read는 실패해도 아무 일도 하지 않는 객체를 준다(Set 거짓·Get 없음·Num 0). 실패 까닭은 C++과
// 같은 Warning이다(전용 서버 World는 Warning 없이 빈 객체 — PUD574). 참조가 비었거나 objectPath가
// 있으면(대표 객체만) Warning이다. Subscribe 실패는 null이다.
//
// 사용 예(Sparks):
//   let channels = World.System<PlumeChannelSystem>();
//   let writer = channels.Write(impacts, context, 1, true, true, true);
//   _ = writer.SetPosition("Position", 0, hit);
ROCKS_CLASS(ScriptType)
class ROCKS_ENGINEPLUME_API PlumeChannelSystem final : public ScriptWorldSystem {
    ROCKS_GENERATED_BODY()

public:
    explicit PlumeChannelSystem(Allocator& allocator) noexcept;
    ~PlumeChannelSystem() noexcept;

    // count개를 쓸 writer다(0으로 채운 자리). game·cpu·gpu는 쓴 원소가 보일 곳이다.
    ROCKS_FUNCTION(ScriptCallable)
    WeakObjectRef<PlumeChannelScriptWriter> Write(const SoftObjectRef<PlumeChannel>& channel,
                                                  const PlumeChannelAccessContext& context,
                                                  int32 count, bool game, bool cpu,
                                                  bool gpu) const noexcept;

    ROCKS_FUNCTION(ScriptCallable)
    WeakObjectRef<PlumeChannelScriptReader> Read(const SoftObjectRef<PlumeChannel>& channel,
                                                 const PlumeChannelAccessContext& context,
                                                 bool previousFrame) const noexcept;

    // 읽을 원소 수다(실패면 0).
    ROCKS_FUNCTION(ScriptCallable)
    int32 ElementCount(const SoftObjectRef<PlumeChannel>& channel,
                       const PlumeChannelAccessContext& context, bool previousFrame) const noexcept;

    ROCKS_FUNCTION(ScriptCallable)
    WeakObjectRef<PlumeChannelListener>
    Subscribe(const SoftObjectRef<PlumeChannel>& channel,
              const PlumeChannelAccessContext& context) const noexcept;

    // 구독을 푼다(listener는 곧 놓인다). 이미 풀렸거나 이 World의 것이 아니면 거짓이다.
    ROCKS_FUNCTION(ScriptCallable)
    bool Unsubscribe(WeakObjectRef<PlumeChannelListener> listener) const noexcept;

    // --- 이 모듈의 안쪽 ---

    // 알림 사본 reader를 만든다(구독 콜백이 부른다). 오류: 할당 실패.
    Result<WeakObjectRef<PlumeChannelScriptReader>> Keep(PlumeChannelReader reader) const noexcept;

protected:
    void OnReleased() noexcept override;
    void OnFrame() const noexcept override;

private:
    ROCKS_NATIVE() Allocator* allocator_;
    // 이번·지난 스크립트 재개 단계 사이에 만든 writer·reader다(두 번째 재개에서 놓는다).
    ROCKS_NATIVE() mutable Array<RootRef<Object>> made_;
    ROCKS_NATIVE() mutable Array<RootRef<Object>> older_;
    // 살아 있는 구독이다.
    ROCKS_NATIVE() mutable Array<RootRef<Object>> listeners_;
};

} // namespace rocks
