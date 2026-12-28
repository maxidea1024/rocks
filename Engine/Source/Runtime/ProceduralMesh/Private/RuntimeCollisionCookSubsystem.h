#pragma once

#include "RuntimeCollisionCookJob.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Physics/PhysicsSettings.h>
#include <World/Subsystem.h>
#include <World/World.h>

namespace rocks {

class RuntimeCollisionMeshComponent;
class WorkerScheduler;

// 실행 중에 바뀌는 메시의 충돌 형상을 작업 스레드에서 만드는 World 하위 시스템이다
// (Docs/Design/DynamicMesh 4.6절). 게임과 Tryout World에만 있다. 갱신마다 끝난 작업을 보낸 차례로
// 컴포넌트에 적용하고, 그다음 기다리는 컴포넌트의 작업을 보낸다.
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_PROCEDURALMESH_API RuntimeCollisionCookSubsystem final : public WorldSubsystem {
public:
    static WorldSubsystemType Type() noexcept;

    RuntimeCollisionCookSubsystem() noexcept;

    Result<void> Initialize(World& world) noexcept override;
    // 작업을 모두 취소하고 도는 작업이 끝나기를 기다린다.
    void Deinitialize(World& world) noexcept override;

    bool IsTickable() const noexcept override {
        return true;
    }

    // 멈춘 동안 바꾼 메시도 충돌이 따라온다.
    bool TickWhenPaused() const noexcept override {
        return true;
    }

    void OnTick(World& world, const TickContext& context) noexcept override;

    // World에 작업 스케줄러가 있다.
    bool CanCook() const noexcept {
        return scheduler_ != nullptr;
    }

    // 다음 갱신에 component의 작업을 보낸다. 오류: 할당 실패.
    Result<void> Queue(ObjectHandle component) noexcept;

    // component가 ticket으로 보낸 작업의 결과를 쓰지 않는다. 아직 돌지 않은 것은 거두고, 도는 것은
    // 만들던 원소까지만 만든다.
    void Cancel(ObjectHandle component, uint32 ticket) noexcept;

private:
    void ApplyFinished(World& world) noexcept;
    void SubmitQueued(World& world) noexcept;
    Result<void> Submit(RuntimeCollisionMeshComponent& mesh) noexcept;

    WorkerScheduler* scheduler_ = nullptr;
    // 물리 장면이 만들어질 때와 같은 설정이다.
    PhysicsSettings settings_;
    // 작업을 기다리는 컴포넌트다(요청한 차례). 그사이에 사라졌거나 기다리지 않게 된 것도 남아 있다.
    Array<ObjectHandle> queued_;
    // 보낸 작업이다(보낸 차례).
    Array<UniquePtr<detail::RuntimeCollisionCookJob>> jobs_;
    // 작업을 보내지 못했다고 알렸다. 다시 보내면 지운다.
    bool submitFailureReported_ = false;
};

} // namespace rocks
