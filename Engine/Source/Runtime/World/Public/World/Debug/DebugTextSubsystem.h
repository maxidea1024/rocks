#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Core/TypeKey.h>
#include <World/Debug/DebugDrawView.h>
#include <World/Debug/DebugSourceList.h>
#include <World/Debug/DebugText.h>
#include <World/Debug/DebugTextBatch.h>
#include <World/Debug/DebugTextSource.h>
#include <World/World.h>

namespace rocks {

// World 하나에 남는 글자의 상한이다(넘으면 넣지 않고 Warning 한 번).
inline constexpr usize DebugTextMaxEntries = 4096;
// 묶음(같은 Actor, 또는 Actor 없음) 하나의 기본 상한이다(UE
// r.DebugSafeZone.MaxDebugTextStringsPerActor). CVar world.debug_text.max_per_actor로 바꾼다.
inline constexpr int32 DebugTextDefaultMaxPerActor = 128;
// 아무도 보여 주지 않은 글자를 남겨 두는 프레임 수다. 이보다 오래되면 넣은 때부터 시간을
// 잰다(그리는 쪽이 없는 World).
inline constexpr uint64 DebugTextUnshownKeepFrames = 1;

// World의 디버그 글자 목록이다(Docs/Design/EngineRuntime 45장 — UE AHUD의 DebugTextList). 게임
// 코드는 보통 DebugDraw.h의 DrawDebugString을 쓴다. 엔진 없이 만든 World는 목록에 직접 넣는다:
//   subsystems[0] = DebugTextSubsystem::Type();
//
// 그리는 쪽은 World Tick 뒤에 읽고, 모든 화면에 보인 다음 한 번 알린다:
//   auto* texts = world.GetSubsystem<DebugTextSubsystem>();
//   for (const DebugTextEntry& entry : texts->Texts()) { ... }
//   texts->NoteShown();
//
// - 차례는 넣은 차례다. 다만 같은 묶음의 글자는 이어져 있다.
// - 시간은 처음 보인 프레임부터(그 프레임도 넣어) 게임 시각으로 잰다. World가 멈추면 흐르지 않는다.
// 시간이 다 된 글자는
//   NoteShown이 바로 빼므로, 매 프레임 다시 넣는 글자(duration 0)가 앞 프레임 것과 겹치지 않는다.
//   편집 World도 같다. 아무도 보여 주지 않으면 DebugTextUnshownKeepFrames 프레임
//   뒤에 넣은 때부터 잰다.
// - Actor가 사라지거나 파괴 대기가 되면 다음 Tick이나 NoteShown에 그 묶음을 뺀다.
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_WORLD_API DebugTextSubsystem final : public WorldSubsystem {
public:
    explicit DebugTextSubsystem(Allocator& allocator) noexcept;
    ~DebugTextSubsystem() noexcept override;

    // World Subsystem 목록에 넣을 생성 정보다(이름 "DebugText", 의존 없음).
    static WorldSubsystemType Type() noexcept;

    Result<void> Initialize(World& world) noexcept override;
    void Deinitialize(World& world) noexcept override;

    bool IsTickable() const noexcept override {
        return true;
    }

    // 멈춘 World에서도 사라진 Actor의 글자를 뺀다.
    bool TickWhenPaused() const noexcept override {
        return true;
    }

    // 편집 World에서도 시간이 다 된 글자를 뺀다.
    bool TickInEditor() const noexcept override {
        return true;
    }

    void OnTick(World& world, const TickContext& context) noexcept override;

    // 글자를 넣는다. text가 비면 그 묶음을 모두 지운다(UE). location은 options.baseActor가 있으면
    // 그 Actor 자리에서의 거리, 없으면 월드 자리다. 오류: Initialize 전 NotReady, 유한하지 않은
    // 자리·시간·배율, 0 이하의 배율, 이 World에 살아 있지 않은 Actor InvalidArgument, 상한을 넘음
    // CapacityExceeded, 할당 실패 OutOfMemory. 실패하면 목록은 그대로다.
    Result<void> Add(const Vec3d& location, StringView text,
                     const DebugTextOptions& options) noexcept;
    // baseActor의 글자를 모두 지운다. null이면 Actor 없이 넣은 글자다.
    void Remove(ObjectHandle baseActor) noexcept;
    // 모두 지운다(UE FlushDebugStrings).
    void Clear() noexcept;

    // 지금 글자다. 다음 Add·Remove·Clear·NoteShown·World Tick까지 유효하다.
    Span<const DebugTextEntry> Texts() const noexcept {
        return entries_.View();
    }

    // 지금 글자를 모든 화면에 보여 주었다. 처음 보인 글자는 지금부터 시간을 재고, 시간이 다 된
    // 글자는 뺀다. 화면이 여럿이면 모두 그린 뒤 한 번 부른다.
    void NoteShown() noexcept;

    // source를 view마다 부른다(Docs/Design/EngineRuntime 45.4절). 부르는 차례는 더한 차례다.
    // source는 RemoveSource까지 살아 있어야 한다. 오류: 이미 있음(AlreadyExists), 공급자를 부르는
    // 중(WrongContext), 할당 실패(OutOfMemory).
    Result<void> AddSource(DebugTextSource& source) noexcept;
    // 오류: 없음(NotFound), 공급자를 부르는 중(WrongContext).
    Result<void> RemoveSource(DebugTextSource& source) noexcept;

    // 앞 view의 글자를 비우고 모든 공급자를 view로 부른다. 그리는 쪽이 view마다 SourceBatch를 읽기
    // 직전에 부른다. view가 null이면 비우기만 한다. World가 멈춰 있어도 부른다.
    // ROCKS_DEBUG_DRAWING이 0이면 부르지 않는다. 상한이나 할당 실패로 빠진 글자는 World마다 한 번
    // Warning이다.
    void DrawSources(const DebugDrawView* view) noexcept;

    // 마지막 DrawSources가 채운 글자다. 다음 DrawSources까지 유효하다.
    const DebugTextBatch& SourceBatch() const noexcept {
        return sourceBatch_;
    }

private:
    // 묶음의 자리다(없으면 count가 0).
    struct Group {
        usize first = 0;
        usize count = 0;
    };

    // 시간이 다 됐거나 Actor가 사라진 글자를 뺀다.
    void RemoveExpired() noexcept;
    bool IsExpired(const DebugTextEntry& entry) const noexcept;
    Group FindGroup(ObjectHandle baseActor) const noexcept;
    int32 MaxPerActor() const noexcept;

    Allocator& allocator_;
    World* world_ = nullptr;
    Array<DebugTextEntry> entries_;
    uint64 nextId_ = 1;
    // 상한마다 한 번만 알린다.
    bool warnedActorLimit_ = false;
    bool warnedWorldLimit_ = false;
    // ROCKS_DEBUG_DRAWING이 0이면 쓰지 않는다.
    [[maybe_unused]] bool warnedSourceBatch_ = false;
    DebugTextBatch sourceBatch_;
    DebugSourceList<DebugTextSource> sources_;
};

} // namespace rocks

// UiWorld의 글자 Element와 다른 모듈의 디버그 표시가 찾으므로 모듈 사이에 같은 키를 export한다.
ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::DebugTextSubsystem, ROCKS_WORLD_API)
