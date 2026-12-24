#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Core/TypeKey.h>
#include <World/Debug/DebugText.h>
#include <World/World.h>

namespace rocks {

// World 하나에 남는 글자의 상한이다(넘으면 넣지 않고 Warning 한 번).
inline constexpr usize DebugTextMaxEntries = 4096;
// 묶음(같은 Actor, 또는 Actor 없음) 하나의 기본 상한이다(UE
// r.DebugSafeZone.MaxDebugTextStringsPerActor). CVar world.debug_text.max_per_actor로 바꾼다.
inline constexpr int32 DebugTextDefaultMaxPerActor = 128;
// 아무도 보여 주지 않은 글자의 시간이 줄기 시작할 때까지의 프레임 수다(그리는 쪽이 없는 World).
inline constexpr uint64 DebugTextUnshownKeepFrames = 1;

// World의 디버그 글자 목록이다(Docs/Design/EngineRuntime 45장 — UE AHUD의 DebugTextList). 게임
// 코드는 보통 DebugDraw.h의 DrawDebugString을 쓴다. 엔진 없이 만든 World는 목록에 직접 넣는다:
//   subsystems[0] = DebugTextSubsystem::Type();
//
// 그리는 쪽은 World Tick 뒤에 읽고 보였다고 알린다:
//   auto* texts = world.GetSubsystem<DebugTextSubsystem>();
//   for (const DebugTextEntry& entry : texts->Texts()) { ... }
//   texts->NoteShown();
//
// - 차례는 넣은 차례다. 다만 같은 묶음의 글자는 이어져 있다.
// - 시간은 한 번 보인 뒤부터 게임 시간으로 준다. World가 멈추면 줄지 않는다. 아무도 보여 주지
//   않으면 DebugTextUnshownKeepFrames 프레임 뒤부터 준다.
// - Actor가 사라지거나 파괴 대기가 되면 다음 Tick에 그 묶음을 뺀다.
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

    // 멈춘 World에서도 한 번만 보일 글자와 사라진 Actor의 글자를 뺀다.
    bool TickWhenPaused() const noexcept override {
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

    // 지금 글자다. 다음 Add·Remove·Clear·World Tick까지 유효하다.
    Span<const DebugTextEntry> Texts() const noexcept {
        return entries_.View();
    }

    // 지금 글자를 모두 보여 주었다. 다음 Tick부터 시간이 준다. 한 프레임에 여러 번 불러도 같다.
    void NoteShown() noexcept;

private:
    // 묶음의 자리다(없으면 count가 0).
    struct Group {
        usize first = 0;
        usize count = 0;
    };

    Group FindGroup(ObjectHandle baseActor) const noexcept;
    int32 MaxPerActor() const noexcept;

    Allocator& allocator_;
    World* world_ = nullptr;
    Array<DebugTextEntry> entries_;
    uint64 nextId_ = 1;
    // 상한마다 한 번만 알린다.
    bool warnedActorLimit_ = false;
    bool warnedWorldLimit_ = false;
};

} // namespace rocks

// UiWorld의 글자 Element와 다른 모듈의 디버그 표시가 찾으므로 모듈 사이에 같은 키를 export한다.
ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::DebugTextSubsystem, ROCKS_WORLD_API)
