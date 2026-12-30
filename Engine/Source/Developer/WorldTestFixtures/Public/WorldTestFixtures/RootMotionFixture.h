#pragma once

#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Meta/Annotations.h>
#include <World/Movement/IRootMotionProvider.h>
#include <World/SceneComponent.h>

namespace rocks::world_fixture {

// 애니메이션 없이 움직임을 주는 root motion fixture다(Docs/Design/EngineRuntime 35.16절). 시험이
// 속도와 회전을 직접 둔다.
ROCKS_CLASS()
class RootMotionFixture final : public SceneComponent, public IRootMotionProvider {
    ROCKS_GENERATED_BODY()

public:
    using Hook = void (*)(void* user) noexcept;

    explicit RootMotionFixture(Allocator& allocator) noexcept : SceneComponent(allocator) {
        PrimaryTick().tick = true;
    }

    bool IsPlayingRootMotion() const noexcept override {
        return isPlaying;
    }

    Optional<Transform3f> AdvanceRootMotion(double deltaSeconds) noexcept override {
        ++advances;
        advancedSeconds += deltaSeconds;
        if (hook != nullptr) {
            hook(hookUser);
        }

        if (!moves) {
            return {};
        }

        Transform3f motion = Transform3f::Identity();
        motion.translation = velocity * static_cast<float>(deltaSeconds);
        motion.rotation = turn;
        return motion;
    }

    void OnTick(const TickContext& context) noexcept override {
        SceneComponent::OnTick(context);
        ++ticks;
        advancesAtTick = advances;
    }

    ROCKS_NATIVE() bool isPlaying = true;
    // 거짓이면 재생 중이지만 이번에 움직이지 않는다.
    ROCKS_NATIVE() bool moves = true;
    // component 공간의 속도(cm/s)와 한 번 진행할 때의 회전이다.
    ROCKS_NATIVE() Vec3 velocity;
    ROCKS_NATIVE() Quat turn = Quat::Identity();
    // 진행할 때마다 부른다(이벤트 처리기 자리).
    ROCKS_NATIVE() Hook hook = nullptr;
    ROCKS_NATIVE() void* hookUser = nullptr;
    ROCKS_NATIVE() uint32 advances = 0;
    ROCKS_NATIVE() double advancedSeconds = 0.0;
    ROCKS_NATIVE() uint32 ticks = 0;
    // 마지막 Tick 때의 advances다. 이동이 먼저면 그 프레임의 진행을 이미 센다.
    ROCKS_NATIVE() uint32 advancesAtTick = 0;
};

} // namespace rocks::world_fixture
