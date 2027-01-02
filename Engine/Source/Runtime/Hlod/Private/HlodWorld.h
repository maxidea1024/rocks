#pragma once

#include "HlodDebugMode.h"
#include "HlodTransition.h"
#include "IHlodTransitionHost.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Hlod/HlodStats.h>
#include <Object/ObjectHandle.h>
#include <World/World.h>
#include <WorldStreaming/IStreamingCellHold.h>

namespace rocks {
class Actor;
class RenderSceneSubsystem;
class StringBuilderBase;
class WorldStreamingSubsystem;
} // namespace rocks

namespace rocks::detail {

// 게임 World 하나에서 전환 판정(HlodTransition)을 월드 스트리밍과 렌더 장면에 잇는다
// (Docs/Design/Hlod 6.2절). 편입한 셀의 Level과 대신의 Actor를 기억한다. 스레드: 게임 스레드
// 전용이다.
class HlodWorld final : public IStreamingCellHold, public IHlodTransitionHost {
public:
    // 셋 모두 이것보다 오래 산다.
    HlodWorld(Allocator& allocator, World& world, WorldStreamingSubsystem& streaming,
              const RenderSceneSubsystem& scene) noexcept;
    ~HlodWorld() override;

    HlodWorld(const HlodWorld&) = delete;
    HlodWorld& operator=(const HlodWorld&) = delete;

    // World와 스트리밍에 단다. 실패하면 단 것을 모두 뗀다.
    Result<void> Attach() noexcept;
    void Detach() noexcept;

    void SetClock(uint64 (*clock)(void* context) noexcept, void* context) noexcept;
    HlodStats Stats() const noexcept;

    void OnStreamingStarted(World& world) noexcept override;
    void OnStreamingStopped(World& world) noexcept override;
    bool ShouldHold(World& world, uint32 cell) noexcept override;
    void OnStreamingAdvanced(World& world) noexcept override;

    bool IsCellAllowed(uint32 cell) const noexcept override;
    bool IsCellWanted(uint32 cell) const noexcept override;
    bool HasCellFailed(uint32 cell) const noexcept override;
    bool IsStandInReady(uint32 standIn) const noexcept override;
    bool IsComponentReady(ObjectHandle component) const noexcept override;
    void ApplyStandIn(uint32 standIn, HlodStandInState state) noexcept override;

private:
    // 값을 바꿔 둔 Component와 그것이 든 셀이다.
    struct CellComponent {
        uint32 cell = 0;
        ObjectHandle component;
    };

    static void OnLevelChanged(void* owner, World& world, ObjectHandle level,
                               LevelChange change) noexcept;
    static bool IsLoadSettled(void* owner, World& world, StringBuilderBase* waiting) noexcept;

    uint64 Now() const noexcept;
    void RefreshConfig() noexcept;
    void AdoptCell(uint32 cell, ObjectHandle level) noexcept;
    void RemoveCell(uint32 cell) noexcept;
    // HLOD 셀의 Actor를 모두 AttachActor에 준다.
    void AttachActors(uint32 cell, ObjectHandle level) noexcept;
    // HLOD 셀에 든 Actor를 대신의 표에 잇는다. 표에 없으면 숨긴다.
    void AttachActor(uint32 cell, ObjectHandle actor) noexcept;
    Result<void> AppendActors(ObjectHandle level, Array<ObjectHandle>& out) const noexcept;
    Result<void> AppendPrimitives(ObjectHandle actor, Array<ObjectHandle>& out) const noexcept;
    static void RemoveComponentsOf(uint32 cell, Array<CellComponent>& components) noexcept;
    void TurnShadowsOff(uint32 cell, ObjectHandle actor) noexcept;
    void TurnShadowsOn() noexcept;
    // 편입된 HLOD 셀의 대신 모두의 그림자를 끈다.
    void TurnAllShadowsOff() noexcept;
    // 대신이 있는 보통 셀의 물체를 그리지 않게 하거나 되돌린다(HlodDebugMode::StandInsOnly).
    void HideSources(uint32 cell) noexcept;
    void ShowSources() noexcept;
    void SetDebugMode(HlodDebugMode mode) noexcept;
    void DrawDebug() const noexcept;
    void Clear() noexcept;
    void ReportStats() noexcept;

    Allocator* allocator_;
    World& world_;
    WorldStreamingSubsystem& streaming_;
    const RenderSceneSubsystem& scene_;
    HlodTransition transition_;
    // 셀마다 편입한 Level이다. 내려간다는 알림 때는 스트리밍이 이미 지웠으므로 따로 적는다.
    Array<ObjectHandle> levels_;
    // 대신마다 편입한 Actor와 그것이 든 셀이다. 편입하지 않았으면 null이다.
    Array<ObjectHandle> actors_;
    Array<uint32> actorCells_;
    // 그림자를 끈 대신의 Component다. 다시 켤 때 본디 드리우던 것만 되돌린다.
    Array<CellComponent> shadowless_;
    // 디버그로 그리지 않게 한 보통 셀의 Component다.
    Array<CellComponent> hiddenSources_;
    HlodDebugMode debug_ = HlodDebugMode::Off;
    HlodStats reported_;
    uint64 unknownActors_ = 0;
    uint64 (*clock_)(void* context) noexcept = nullptr;
    void* clockContext_ = nullptr;
    bool shadows_ = true;
    // 앞의 보고 뒤로 통계가 바뀌었을 수 있다.
    bool statsDirty_ = false;
    // 이 맵에서 표에 없는 대신을 알렸다.
    bool unknownReported_ = false;
    // 대신의 표를 만들었다.
    bool running_ = false;
    // 이 맵에서 대신의 표를 만들지 못했다.
    bool failed_ = false;
};

} // namespace rocks::detail
