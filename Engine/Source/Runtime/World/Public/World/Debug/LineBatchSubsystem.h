#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/TypeKey.h>
#include <World/Debug/DebugDrawSource.h>
#include <World/Debug/DebugDrawView.h>
#include <World/Debug/DebugSourceList.h>
#include <World/Debug/LineBatcher.h>
#include <World/World.h>

namespace rocks {

// World line batcher 종류다(UE UWorld::ELineBatcherType). 일시(World·Foreground)는 그린 프레임에만
// 그려지고, 지속(WorldPersistent·ForegroundPersistent)은 수명 동안 또는 FlushPersistent까지 남는다.
enum class LineBatcherType : uint8 {
    World,
    WorldPersistent,
    Foreground,
    ForegroundPersistent
};

inline constexpr uint32 LineBatcherTypeCount = 4;
// 렌더 장면이 가져가지 않은 일시 항목을 남기는 프레임 수다(그린 프레임 + 이만큼 — 소비자가 없을 때
// 쌓이지 않게).
inline constexpr uint64 LineBatcherTransientKeepFrames = 1;

// World의 디버그 line batcher 넷이다(Docs/Design/Renderer 39.5d절 RS13d1 — UE
// UWorld::LineBatchers). 호스트가 World Subsystem 목록에 넣는다(없으면 DrawDebug*가 무동작):
//   config.worldSubsystems.TryPushBack(LineBatchSubsystem::Type());
//
// - 일시 batcher는 렌더 장면이 packet에 복사한 뒤 비운다(FlushTransient — UE는 view를 그린 뒤
//   비운다). 그래서 World tick 밖(호스트가 tick 뒤)에 그린 선도 다음 packet에 한 번 실린다. 렌더
//   장면이 가져가지 않으면(연결 없음·준비 전) OnTick(LateUpdate 시작, pause 중에도)이 그린 프레임
//   + LineBatcherTransientKeepFrames보다 앞 항목을 뺀다(쌓이지 않는다).
// - 지속 batcher는 pause가 아닐 때만 게임 delta로 수명을 줄인다(UE line batch 컴포넌트 tick).
// - 렌더 장면(WorldIntegration RenderSceneSubsystem)이 packet을 만들 때 네 batcher를 읽는다.
// - 공급자(DebugDrawSource)는 packet마다 view를 받아 별도 batcher에 그린다(Docs/Design/Navigation
//   9.3절). World가 멈춰 있어도 불린다.
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_WORLD_API LineBatchSubsystem final : public WorldSubsystem {
public:
    explicit LineBatchSubsystem(Allocator& allocator) noexcept;
    ~LineBatchSubsystem() noexcept override;

    // World Subsystem 목록에 넣을 생성 정보다(이름 "LineBatch", 의존 없음).
    static WorldSubsystemType Type() noexcept;

    Result<void> Initialize(World& world) noexcept override;

    bool IsTickable() const noexcept override {
        return true;
    }

    bool TickWhenPaused() const noexcept override {
        return true;
    }

    // 편집 World에서도 시간이 다 된 선을 뺀다.
    bool TickInEditor() const noexcept override {
        return true;
    }

    void OnTick(World& world, const TickContext& context) noexcept override;

    LineBatcher& Batcher(LineBatcherType type) noexcept {
        return *batchers_[static_cast<uint32>(type)];
    }

    const LineBatcher& Batcher(LineBatcherType type) const noexcept {
        return *batchers_[static_cast<uint32>(type)];
    }

    // 지속 batcher 둘을 비운다(UE FlushPersistentDebugLines).
    void FlushPersistent() noexcept;
    // 일시 batcher 둘을 비운다(렌더 장면이 packet에 복사한 뒤 — UE GameViewportClient의 Flush).
    void FlushTransient() noexcept;

    // 네 batcher가 모두 비었는가다.
    bool IsEmpty() const noexcept;

    // source를 packet마다 부른다. 부르는 차례는 더한 차례다. source는 RemoveSource까지 살아 있어야
    // 한다. 오류: 이미 있음(AlreadyExists), 공급자를 부르는 중(WrongContext), 할당
    // 실패(OutOfMemory).
    Result<void> AddSource(DebugDrawSource& source) noexcept;
    // 오류: 없음(NotFound), 공급자를 부르는 중(WrongContext).
    Result<void> RemoveSource(DebugDrawSource& source) noexcept;

    // 공급자 batcher를 비우고 모든 공급자를 view로 부른다. 렌더 장면이 packet마다 batcher를 읽기
    // 직전에 부른다. view가 null이면 비우기만 한다. ROCKS_DEBUG_DRAWING이 0이면 부르지 않는다.
    void DrawSources(const DebugDrawView* view) noexcept;

    // 마지막 DrawSources가 채운 항목이다.
    const LineBatcher& SourceBatcher() const noexcept {
        return sourceBatcher_;
    }

private:
    LineBatcher world_;
    LineBatcher worldPersistent_;
    LineBatcher foreground_;
    LineBatcher foregroundPersistent_;
    LineBatcher* batchers_[LineBatcherTypeCount];
    LineBatcher sourceBatcher_;
    DebugSourceList<DebugDrawSource> sources_;
};

} // namespace rocks

// WorldIntegration의 장면 그리기가 GetSubsystem<LineBatchSubsystem>()로 찾으므로 모듈 사이에 같은
// 키를 export한다(World/Subsystem.h SubsystemKeyOf).
ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::LineBatchSubsystem, ROCKS_WORLD_API)
