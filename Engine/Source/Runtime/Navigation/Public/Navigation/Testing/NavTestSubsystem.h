#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/TypeKey.h>
#include <Object/ObjectHandle.h>
#include <World/Debug/DebugDrawSource.h>
#include <World/Debug/DebugTextSource.h>
#include <World/World.h>

namespace rocks {

namespace navigation {
struct NavTestRun;
} // namespace navigation

// World의 시험용 Actor(NavTestActor)를 돌리고 그린다(Docs/Design/Navigation 10.4절). 편집
// World에서는 Actor가 Tick하지 않으므로 이 Subsystem이 대신 질의한다. Actor가 스스로 들고 나므로
// 게임 코드는 부를 것이 없다.
//
// Navigation 모듈이 World Subsystem 목록에 올린다. 모듈의 목록을 쓰지 않는 호스트는
// NavigationWorldSubsystem과 함께 직접 넣는다:
//   (void)config.worldSubsystems.TryPushBack(NavTestSubsystem::Type());
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_NAVIGATION_API NavTestSubsystem final : public WorldSubsystem,
                                                    private DebugDrawSource,
                                                    private DebugTextSource {
public:
    explicit NavTestSubsystem(Allocator& allocator) noexcept;
    ~NavTestSubsystem() noexcept override;

    // World Subsystem 목록에 넣을 생성 정보다(이름 "NavTest"). 내비게이션이 없는 종류의 World에는
    // 생기지 않는다.
    static WorldSubsystemType Type() noexcept;

    Result<void> Initialize(World& world) noexcept override;
    void PostInitialize(World& world) noexcept override;
    void PreDeinitialize(World& world) noexcept override;

    bool IsTickable() const noexcept override {
        return true;
    }

    bool TickInEditor() const noexcept override {
        return true;
    }

    void OnTick(World& world, const TickContext& context) noexcept override;

    // actor(NavTestActor)를 다음 Tick부터 돌린다. 이미 있으면 그대로다.
    void Register(ObjectHandle actor) noexcept;
    // actor를 그만 돌리고 결과를 그리지 않는다. 없으면 아무 일도 하지 않는다.
    void Unregister(ObjectHandle actor) noexcept;

private:
    void DrawDebug(const DebugDrawView& view, LineBatcher& out) noexcept override;
    void DrawDebugText(const DebugDrawView& view, DebugTextBatch& out) noexcept override;

    usize IndexOf(ObjectHandle actor) const noexcept;
    // runs_[index]의 짝이다(10.4절의 세 규칙). 없으면 null이다.
    const navigation::NavTestRun* PartnerOf(usize index) const noexcept;
    // 편집기에서 숨기지 않았고 돌고 있는 것만 그린다.
    bool IsShown(const navigation::NavTestRun& run) const noexcept;

    Allocator& allocator_;
    // Initialize부터 PreDeinitialize까지다.
    World* world_ = nullptr;
    // 들어온 차례다.
    Array<UniquePtr<navigation::NavTestRun>> runs_;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::NavTestSubsystem, ROCKS_NAVIGATION_API)
