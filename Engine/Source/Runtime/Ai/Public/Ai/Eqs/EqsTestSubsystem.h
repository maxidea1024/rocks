#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/TypeKey.h>
#include <Object/ObjectHandle.h>
#include <World/World.h>

namespace rocks {

struct ComponentAssetReady;

namespace detail {
class EqsTestRun;
} // namespace detail

// World의 시험용 EQS Pawn(EqsTestPawn)을 프레임마다 돌린다(Docs/Design/AiRuntime 16.1절). 편집
// World에서는 Actor가 Tick하지 않으므로 이 Subsystem이 대신 질의를 로드하고 돌리고 다시 돌린다.
// Pawn이 스스로 들고 나므로 게임 코드는 부를 것이 없다.
//
// Ai 모듈이 World Subsystem 목록에 올린다. 모듈의 목록을 쓰지 않는 호스트는 EnvQueryManager와
// ComponentAssetLoader와 함께 직접 넣는다:
//   (void)config.worldSubsystems.TryPushBack(EqsTestSubsystem::Type());
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_AI_API EqsTestSubsystem final : public WorldSubsystem {
public:
    explicit EqsTestSubsystem(Allocator& allocator) noexcept;
    ~EqsTestSubsystem() noexcept override;

    // World Subsystem 목록에 넣을 생성 정보다(이름 "EqsTest"). 비활성 World에는 생기지 않는다.
    static WorldSubsystemType Type() noexcept;

    Result<void> Initialize(World& world) noexcept override;
    // 도는 질의와 로드한 에셋을 놓는다. 다른 Subsystem은 아직 살아 있다.
    void PreDeinitialize(World& world) noexcept override;

    bool IsTickable() const noexcept override {
        return true;
    }

    bool TickInEditor() const noexcept override {
        return true;
    }

    // Pawn이 옮기는 중이거나, 질의가 덜 끝났거나, 그린 것이 방금 바뀌었다.
    bool WantsEditorFrame() const noexcept override;

    void OnTick(World& world, const TickContext& context) noexcept override;

    // pawn(EqsTestPawn)을 다음 Tick부터 돌린다. 이미 있으면 그대로다.
    void Register(ObjectHandle pawn) noexcept;
    // pawn의 질의를 그만두고 놓는다. 없으면 아무 일도 하지 않는다.
    void Unregister(ObjectHandle pawn) noexcept;

private:
    static void OnQueryReady(const ComponentAssetReady& ready) noexcept;

    detail::EqsTestRun* FindRun(ObjectHandle pawn) const noexcept;
    // 그만둔 것을 뺀다.
    void RemoveClosedRuns() noexcept;

    Allocator& allocator_;
    // Initialize부터 PreDeinitialize까지다.
    World* world_ = nullptr;
    Array<UniquePtr<detail::EqsTestRun>> runs_;
    // 질의가 부른 코드가 Pawn을 없앨 수 있다. Tick하는 동안에는 목록에서 빼지 않는다.
    bool ticking_ = false;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::EqsTestSubsystem, ROCKS_AI_API)
