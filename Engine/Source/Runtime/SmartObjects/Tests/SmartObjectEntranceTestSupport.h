#pragma once

#include "SmartObjectWorldTestSupport.h"

#include <Navigation/NavMeshBoundsVolume.generated.h>
#include <Navigation/NavMeshBoundsVolume.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <SmartObjects/SmartObjectEntranceRequest.h>
#include <SmartObjects/SmartObjectEntranceResult.h>
#include <SmartObjects/SmartObjectSlotEntrance.generated.h>
#include <SmartObjects/SmartObjectSlotEntrance.h>
#include <SmartObjects/SmartObjectSlotUserCollision.generated.h>
#include <SmartObjects/SmartObjectSlotUserCollision.h>
#include <SmartObjects/SmartObjectSlotValidationFilter.generated.h>
#include <SmartObjects/SmartObjectSlotValidationFilter.h>
#include <SmartObjectsTestFixtures/TestSlotFilter.generated.h>
#include <SmartObjectsTestFixtures/TestSlotFilter.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>

// 입구를 찾는 시험의 환경이다(Docs/Design/SmartObject 5.5절).
namespace rocks::smart_object_test {

using smart_object_fixture::TestSlotFilter;

// 확인을 모두 끈 요청이다. 시험은 볼 것만 켠다.
inline SmartObjectEntranceRequest
Unchecked(SmartObjectLocationType type = SmartObjectLocationType::Entry) noexcept {
    SmartObjectEntranceRequest request;
    request.locationType = type;
    request.projectNavigation = false;
    request.traceGround = false;
    request.checkTransition = false;
    request.checkEntranceOverlap = false;
    request.checkSlotOverlap = false;
    return request;
}

inline SmartObjectEntranceRequest CheckingEntrance() noexcept {
    SmartObjectEntranceRequest request = Unchecked();
    request.checkEntranceOverlap = true;
    return request;
}

// 시험 filter를 쓰는 요청이다.
inline SmartObjectEntranceRequest Filtered(SmartObjectEntranceRequest request) noexcept {
    request.validationFilter = ClassRef<SmartObjectSlotValidationFilter>::Of<TestSlotFilter>();
    return request;
}

// 정의와 그것을 놓은 물리 World다. 바닥은 윗면이 z 0이고 가운데가 원점인 정사각형이다. 객체는
// 원점에 있고, n번 자리는 x = n × WorldScene::SlotSpacing에 있다.
struct EntranceScene {
    static constexpr double FloorHalf = 500.0;
    static constexpr double FloorHalfZ = 10.0;
    static constexpr int SettleFrames = 3;
    // Found의 결과다. 입구가 없거나, 찾기가 다른 오류로 끝났다.
    static constexpr uint32 NoEntrance = 1000;
    static constexpr uint32 Failed = 1001;

    explicit EntranceScene(uint32 slots = 1, bool navigation = false,
                           config::ConfigContext* settings = nullptr) noexcept
        : extras{PhysicsWorldSubsystem::Type(), NavigationWorldSubsystem::Type()},
          scene(slots, WorldKind::Game,
                Span<const WorldSubsystemType>(extras, navigation ? 2u : 1u), settings) {
    }

    // 자리에 입구를 더한다. World를 열기 전에 부른다.
    SmartObjectSlotEntrance& Entrance(const Vec3d& offset, usize slot = 0) noexcept {
        auto& entrance = AddData<SmartObjectSlotEntrance>(slot);
        entrance.offset = offset;
        return entrance;
    }

    template <class T>
    T& AddData(usize slot = 0) noexcept {
        return scene.definitions.AddSlotData<T>(scene.definitions.Definition()->slots[slot]);
    }

    // World를 시작하고 바닥과 객체를 놓는다.
    bool Open() noexcept {
        if (!scene.Open() ||
            Block(Vec3d(0.0, 0.0, -FloorHalfZ), Vec3d(FloorHalf, FloorHalf, FloorHalfZ)).IsNull()) {
            return false;
        }

        object = scene.Put();
        return object.IsSet() && Settle();
    }

    // 새 충돌이 질의에 들어오게 한다.
    bool Settle() noexcept {
        for (int frame = 0; frame < SettleFrames; ++frame) {
            if (!scene.Frame()) {
                return false;
            }
        }

        return true;
    }

    // actor에 center가 가운데인 충돌 상자를 더한다.
    ObjectHandle AddBox(ObjectHandle actor, const Vec3d& center, const Vec3d& half) noexcept {
        World& world = *scene.world;
        auto box = world.AddComponent<BoxComponent>(actor);
        if (!box) {
            return {};
        }

        auto placed = world.With<BoxComponent>(box.Value(), [&](BoxComponent& value) noexcept {
            return value.SetBoxExtent(half).IsOk() && value.SetRelativeLocation(center).IsOk();
        });
        return placed && placed.Value() ? box.Value() : ObjectHandle{};
    }

    // center가 가운데인 충돌 상자를 가진 Actor다. 실패하면 빈 값이다.
    ObjectHandle Block(const Vec3d& center, const Vec3d& half) noexcept {
        auto actor = scene.world->SpawnActor<Actor>();
        return actor && !AddBox(actor.Value(), center, half).IsNull() ? actor.Value()
                                                                      : ObjectHandle{};
    }

    // 원점 둘레의 바닥에 navmesh를 만든다. 뒤에 놓은 것은 navmesh에 들어가지 않는다.
    bool BuildNavMesh() noexcept {
        World& world = *scene.world;
        const Vec3d covering(8.0, 8.0, 3.0);
        auto volume = world.SpawnActor<NavMeshBoundsVolume>(
            SpawnParams::At(Transform(Quatd::Identity(), Vec3d{}, covering)));
        if (!volume) {
            return false;
        }

        // 시험 World의 profile 테이블이 비어 NoCollision profile을 찾지 못한다. 질의가 경계
        // 상자에 막히지 않게 충돌을 직접 끈다.
        auto root = world.With<Actor>(volume.Value(),
                                      [](Actor& actor) noexcept { return actor.RootComponent(); });
        return root &&
               world
                   .With<BoxComponent>(root.Value(),
                                       [](BoxComponent& box) noexcept {
                                           return box.SetCollisionEnabled(
                                               CollisionEnabled::NoCollision);
                                       })
                   .IsOk() &&
               world.GetSubsystem<NavigationWorldSubsystem>()->Rebuild().IsOk() && Settle();
    }

    SmartObjectSlotHandle Slot(uint16 slot = 0) const noexcept {
        return SlotAt(object, slot);
    }

    Result<SmartObjectEntranceResult> Find(const SmartObjectEntranceRequest& request,
                                           uint16 slot = 0) noexcept {
        return scene.Objects().FindEntrance(Slot(slot), request);
    }

    // 찾은 입구의 번호다.
    uint32 Found(const SmartObjectEntranceRequest& request, uint16 slot = 0) noexcept {
        const auto found = Find(request, slot);
        if (!found) {
            return found.Error() == ErrorCode::NotFound ? NoEntrance : Failed;
        }

        CHECK(found.Value().valid && found.Value().entrance.slot == Slot(slot));
        return found.Value().entrance.entrance;
    }

    // 원점에 놓은 정의의 모든 후보다. 실패하면 Fatal이다.
    Array<SmartObjectEntranceResult> Query(const SmartObjectEntranceRequest& request,
                                           const Transform& place = At(Vec3d{})) noexcept {
        Array<SmartObjectEntranceResult> results(scene.allocator);
        if (!SmartObjectSubsystem::QueryEntrances(*scene.world, *scene.Shape(), place, request,
                                                  results)) {
            platform::Fatal("Test entrances could not be queried");
        }

        return results;
    }

    const WorldSubsystemType extras[WorldScene::MaxExtraSubsystems];
    WorldScene scene;
    SmartObjectHandle object;
};

// results의 입구 번호가 순서까지 expected인지다.
inline bool Lists(const Array<SmartObjectEntranceResult>& results,
                  std::initializer_list<uint32> expected) noexcept {
    if (results.Size() != expected.size()) {
        return false;
    }

    usize index = 0;
    for (const uint32 entrance : expected) {
        if (results[index++].entrance.entrance != entrance) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::smart_object_test
