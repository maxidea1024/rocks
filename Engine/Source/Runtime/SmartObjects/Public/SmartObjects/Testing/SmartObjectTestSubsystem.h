#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/TypeKey.h>
#include <Object/ObjectHandle.h>
#include <World/World.h>

namespace rocks {

class LineBatcher;
class SmartObjectSubsystem;

namespace detail {
class SmartObjectDrawSource;
struct SmartObjectTestRun;
} // namespace detail

// World의 시험용 Actor(SmartObjectTestActor)를 돌린다(Docs/Design/SmartObject 8.7절). 편집
// World에서는 Actor가 Tick하지 않으므로 이 Subsystem이 대신 시험을 돌리고 다시 돌린다. Actor가
// 스스로 들고 나므로 게임 코드는 부를 것이 없다.
//
// SmartObjects 모듈이 World Subsystem 목록에 올린다. 모듈의 목록을 쓰지 않는 호스트는
// SmartObjectSubsystem과 함께 직접 넣는다:
//   (void)config.worldSubsystems.TryPushBack(SmartObjectTestSubsystem::Type());
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_SMARTOBJECTS_API SmartObjectTestSubsystem final : public WorldSubsystem {
public:
    explicit SmartObjectTestSubsystem(Allocator& allocator) noexcept;
    ~SmartObjectTestSubsystem() noexcept override;

    // World Subsystem 목록에 넣을 생성 정보다(이름 "SmartObjectTest").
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

    // actor(SmartObjectTestActor)를 다음 Tick부터 돌린다. 이미 있으면 그대로다.
    void Register(ObjectHandle actor) noexcept;
    // actor를 그만 돌리고 결과를 그리지 않는다. 없으면 아무 일도 하지 않는다.
    void Unregister(ObjectHandle actor) noexcept;

private:
    static void Draw(World& world, ObjectHandle, LineBatcher& out) noexcept;

    detail::SmartObjectTestRun* FindRun(ObjectHandle actor) const noexcept;
    // 편집 World의 Smart Object를 시험용 Actor의 뜻대로 돌리거나 멈춘다.
    void DriveEditor(SmartObjectSubsystem& objects, bool wanted) noexcept;
    // 그만둔 것을 뺀다.
    void RemoveClosedRuns() noexcept;

    Allocator& allocator_;
    // Initialize부터 PreDeinitialize까지다.
    World* world_ = nullptr;
    Array<UniquePtr<detail::SmartObjectTestRun>> runs_;
    UniquePtr<detail::SmartObjectDrawSource> drawSource_;
    // 시험이 Actor를 없앨 수 있다. Tick하는 동안에는 목록에서 빼지 않는다.
    bool ticking_ = false;
    // 이 Subsystem이 편집 World의 Smart Object를 돌리기 시작했다. 남이 돌린 것은 멈추지 않는다.
    bool startedObjects_ = false;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::SmartObjectTestSubsystem, ROCKS_SMARTOBJECTS_API)
