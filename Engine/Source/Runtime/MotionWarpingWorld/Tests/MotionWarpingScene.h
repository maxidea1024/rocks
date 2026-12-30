#pragma once

#include "../../WorldIntegration/Tests/RootMotionRig.h"
#include "../Private/MotionWarpingSettings.h"
#include "WarpNoticeRecorder.h"

#include <MotionWarping/MotionWarpEventSettings.generated.h>
#include <MotionWarping/RootMotionScaleEventSettings.generated.h>
#include <MotionWarpingWorld/MotionWarpingWorldModule.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

#include <Base/InitializerList.h>

// MotionWarpingComponent의 시험이 함께 쓰는 World다(Docs/Design/MotionWarping 4.7절). 물리와 이동
// 컴포넌트가 없고, 메시가 자기 Actor를 스스로 옮긴다.
namespace rocks::test::motion_warping_fixture {

using namespace root_motion_fixture;

// 이진수로 딱 떨어지는 프레임이라 재생의 자리가 정확하다.
inline constexpr double StepSeconds = 0.125;
inline constexpr float WindowStart = 0.25f;
inline constexpr float WindowEnd = 0.75f;
// 구간의 끝까지 도는 프레임 수다.
inline constexpr int StepsToEnd = 6;
inline constexpr double PlaceTolerance = 1.0e-2;

inline bool IsNear(const Vec3d& left, const Vec3d& right,
                   double tolerance = PlaceTolerance) noexcept {
    return (left - right).Length() < tolerance;
}

// target이 비어 있으면 이동을 두 배로 하는 구간이다.
struct WindowSpec {
    StringView target;
    float start = WindowStart;
    float end = WindowEnd;
};

// 메시가 스스로 옮기는 Actor 하나다. 메시가 root다.
struct Runner {
    ObjectHandle actor;
    ObjectHandle mesh;
    ObjectHandle warping;
};

struct WarpScene : MotionRig {
    WarpScene() noexcept : notices(fixture.allocator) {
        // Rig가 이 스레드에 설정을 묶으므로 컴포넌트가 읽는 변수도 있어야 한다.
        ready = ready && settings.ready && RegisterMotionWarpingWorldTypes(fixture.modules) &&
                RegisterMotionWarpingSettings(*settings.context) && settings.context->Sync() &&
                StartWorld([](WorldDesc&) noexcept {});
    }

    ~WarpScene() {
        // 이름 pool과 알림의 기록이 World보다 먼저 사라지지 않게 한다.
        if (fixture.world) {
            CHECK(fixture.world->Shutdown());
        }

        fixture.world.Reset();
    }

    WarpScene(const WarpScene&) = delete;
    WarpScene& operator=(const WarpScene&) = delete;

    World& Current() noexcept {
        return *fixture.world;
    }

    // --- 만들기 ---

    // 만든 뒤로 Rig의 함수는 이 메시를 쓴다. Select로 바꾼다.
    bool AddRunner(Runner& out) noexcept {
        out.mesh = fixture.AddMesh();
        component = out.mesh;
        if (component.IsNull() || !SetMesh(HeroAsset) || !ApplyMesh(HeroAsset) || !MakeRoot() ||
            !With([&](SkeletalMeshComponent& c) noexcept {
                out.actor = c.GetOwner();
                return true;
            })) {
            return false;
        }

        out.warping = AddWarping(out.actor);
        return !out.warping.IsNull();
    }

    ObjectHandle AddWarping(ObjectHandle actor) noexcept {
        auto added = Current().AddComponent<MotionWarpingComponent>(actor);
        return added ? added.Value() : ObjectHandle{};
    }

    void Select(const Runner& chosen) noexcept {
        component = chosen.mesh;
    }

    // 메시가 없는 Actor의 root다.
    ObjectHandle AddMarker(const Vec3d& location, double yaw = 0.0) noexcept {
        auto actor = Current().SpawnActor<Actor>();
        auto added = actor ? Current().AddComponent<SceneComponent>(actor.Value())
                           : Result<ObjectHandle>::Failure(actor.Error());
        if (!added) {
            return {};
        }

        const auto rooted = Current().With<Actor>(actor.Value(), [&](Actor& value) noexcept {
            return value.SetRootComponent(added.Value());
        });
        return rooted && Place(added.Value(), location, yaw) ? added.Value() : ObjectHandle{};
    }

    bool Place(ObjectHandle scene, const Vec3d& location, double yaw = 0.0) noexcept {
        bool isPlaced = false;
        return Current()
                   .With<SceneComponent>(
                       scene,
                       [&](SceneComponent& value) noexcept {
                           isPlaced = value.SetRelativeLocation(location).IsOk() &&
                                      value
                                          .SetRelativeRotation(
                                              Rotator<double>(0.0, yaw, 0.0).ToQuaternion())
                                          .IsOk();
                       })
                   .IsOk() &&
               isPlaced;
    }

    // 2초 동안 root가 travel만큼 고르게 움직이는 컴포지션이다. 구간은 높이도 맞춘다.
    MutableComposition Travel(const Vec3& travel, std::initializer_list<WindowSpec> windows,
                              StringView group = "Body", StringView slot = "DefaultSlot") noexcept {
        MutableComposition made = Pose(group, slot, 0.0f, PlayedArm);
        if (!made || !MakeMoving(EditClip(made->clips[0]), CompositionLength)) {
            return {};
        }

        EditClip(made->clips[0]).playback.tracks[Root].translation[1] = travel;
        made->hasRootMotion = true;
        made->hasEventSettings = windows.size() != 0;
        return AddWindows(made->events, windows) ? Move(made) : MutableComposition{};
    }

    // made의 root가 2초 동안 degrees만큼 고르게 돌게 한다.
    bool Turn(const MutableComposition& made, float degrees) noexcept {
        Array<Quat>& keys = EditClip(made->clips[0]).playback.tracks[Root].rotation;
        keys.Clear();
        return keys.TryPushBack(Quat::Identity()) &&
               keys.TryPushBack(
                   Quat::FromUnitAxisAngle(Vec3::Up(), degrees * math::Pi<float> / 180.0f));
    }

    bool AddWindows(Array<ClipEvent>& events, std::initializer_list<WindowSpec> windows) noexcept {
        for (const WindowSpec& window : windows) {
            ClipEvent event;
            event.time = window.start;
            event.duration = window.end - window.start;
            if (window.target.IsEmpty()) {
                if (!event.settings.Emplace<RootMotionScaleEventSettings>(fixture.types,
                                                                          fixture.allocator)) {
                    return false;
                }

                event.settings.Get<RootMotionScaleEventSettings>()->scale = Vec3::Splat(2.0f);
            } else {
                if (!event.settings.Emplace<MotionWarpEventSettings>(fixture.types,
                                                                     fixture.allocator)) {
                    return false;
                }

                *event.settings.Get<MotionWarpEventSettings>() = Settings(window.target);
            }

            if (!events.TryPushBack(Move(event))) {
                return false;
            }
        }

        return true;
    }

    MotionWarpEventSettings Settings(StringView target) noexcept {
        MotionWarpEventSettings settings(fixture.allocator);
        settings.target = N(target);
        settings.ignoreHeight = false;
        return settings;
    }

    // --- 진행 ---

    template <class Call>
    bool Warping(ObjectHandle warping, Call&& call) noexcept {
        return Current()
            .With<MotionWarpingComponent>(
                warping, [&](MotionWarpingComponent& value) noexcept { call(value); })
            .IsOk();
    }

    template <class Call>
    bool Warping(Call&& call) noexcept {
        return Warping(runner.warping, call);
    }

    bool SetTarget(StringView name, const Vec3d& location, double yaw = 0.0) noexcept {
        bool isSet = false;
        return Warping([&](MotionWarpingComponent& c) noexcept {
                   isSet = c.SetTargetTransform(N(name), location, Rotator<double>(0.0, yaw, 0.0))
                               .IsOk();
               }) &&
               isSet;
    }

    void Run(int frames, double seconds = StepSeconds) noexcept {
        for (int index = 0; index < frames; ++index) {
            CHECK(Current().Tick(seconds));
        }
    }

    Vec3d Location(ObjectHandle scene) noexcept {
        Vec3d location;
        CHECK(Current().With<SceneComponent>(scene, [&](const SceneComponent& value) noexcept {
            location = value.WorldLocation();
        }));
        return location;
    }

    Vec3d Location() noexcept {
        return Location(runner.mesh);
    }

    double Yaw() noexcept {
        double yaw = 0.0;
        CHECK(
            Current().With<SceneComponent>(runner.mesh, [&](const SceneComponent& value) noexcept {
                const auto angles = Rotator<double>::TryFromQuaternion(value.WorldQuaternion());
                yaw = angles ? angles.Value().yaw : 1000.0;
            }));
        return yaw;
    }

    // World를 에셋과 같은 이름 pool을 쓰는 새것으로 바꾸고 runner를 만든다. edit은 World의 설정을
    // 고친다.
    template <class Edit>
    bool StartWorld(Edit&& edit) noexcept {
        fixture.world.Reset();
        WorldDesc desc;
        desc.name = "MotionWarping";
        desc.context = {0x5741525057524cull, 1};
        // 구간을 한 프레임에 지나는 시험이 있다.
        desc.timeStep = {1.0 / 60.0, 2.0, 8};
        desc.objects.names = &assets.names;
        edit(desc);
        auto made = UniquePtr<World>::TryMake(fixture.allocator, fixture.worldAllocator,
                                              fixture.types, desc);
        // World는 한 프레임을 0.4초까지만 진행한다.
        constexpr double LongestFrame = 2.0;
        if (!made || !made.Value()->Initialize() ||
            !made.Value()->WithWorldSettings<WorldSettings>([](WorldSettings& value) noexcept {
                value.maxUndilatedFrameTime = LongestFrame;
            }) ||
            !made.Value()->BeginPlay()) {
            return false;
        }

        fixture.world = Move(made.Value());
        bool isAttached = false;
        return AddRunner(runner) && Warping([&](MotionWarpingComponent& c) noexcept {
                   isAttached = notices.Attach(c);
               }) &&
               isAttached;
    }

    Runner runner;
    WarpNoticeRecorder notices;
};

} // namespace rocks::test::motion_warping_fixture
