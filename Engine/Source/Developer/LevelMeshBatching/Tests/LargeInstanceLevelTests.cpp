#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelBody.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/LevelSaveChecks.h>
#include <World/World.h>
#include <WorldBody/WorldBody.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

// 인스턴스가 많은 레벨의 저장 검증·저장·열기 시험이다(Docs/Design/PackedStructArray.ko.md 7절).
// 인스턴스 배열을 원소마다 Record로 쓰던 형식은 값 byte 한도 때문에 이 크기를 저장하지 못했다.
using namespace rocks;

namespace large_instance_level_tests_file {

namespace {

constexpr int32 LargeInstanceCount = 1300000;

struct InstanceWorld {
    // 저장할 레벨은 편집 World에서 만든다(CreateLevel이 저장 검증이 요구하는 WorldSettings를 둔다).
    InstanceWorld(Allocator& allocator, uint32 salt, WorldKind kind) noexcept
        : types(allocator), modules(types, allocator) {
        WorldDesc desc;
        desc.name = "LevelBodyInstances";
        desc.context = {0x4c4249ull, salt};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = kind;
        const bool registered = RegisterWorldIntegrationTypes(modules).IsOk();
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (registered && created) {
            world = Move(created.Value());
            ready = world->Initialize().IsOk();
        }
    }

    ~InstanceWorld() {
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<World> world;
    bool ready = false;
};

// 모든 컴포넌트를 이어 센 index 번 인스턴스의 변환이다(double이 정확히 담는 값만 쓴다).
Transform PlacedAt(int32 index) noexcept {
    const double value = static_cast<double>(index);
    return Transform(Quatd::Identity(), Vec3d(value, -value * 0.5, value * 0.25),
                     Vec3d(1.0 + static_cast<double>(index % 7), 1.0, 2.0));
}

// level에 components개의 컴포넌트를 두고 count개를 고르게 나눠 넣는다(나누어떨어지는 수만 준다).
bool Fill(World& world, ObjectHandle level, int32 components, int32 count) noexcept {
    SystemAllocator allocator;
    const int32 each = count / components;
    SpawnParams params;
    params.level = level;
    for (int32 index = 0; index < components; ++index) {
        Array<Transform> transforms(allocator);
        if (!transforms.TryReserve(static_cast<usize>(each))) {
            return false;
        }

        for (int32 instance = 0; instance < each; ++instance) {
            if (!transforms.TryPushBack(PlacedAt(index * each + instance))) {
                return false;
            }
        }

        auto actor = world.SpawnActor<Actor>(params);
        if (!actor) {
            return false;
        }

        auto component = world.AddComponent<InstancedStaticMeshComponent>(actor.Value());
        if (!component || !world.With<InstancedStaticMeshComponent>(
                              component.Value(), [&](InstancedStaticMeshComponent& mesh) noexcept {
                                  return mesh.AddInstances(transforms.View());
                              })) {
            return false;
        }
    }

    return true;
}

// level의 컴포넌트를 Actor 순서로 이어 볼 때 인스턴스가 Fill이 넣은 것과 같은 수다. 하나라도 다르면
// −1이다.
int32 CountMatching(World& world, ObjectHandle level) noexcept {
    auto loaded = world.Objects().Resolve<Level>(world.Access(), level);
    if (!loaded) {
        return -1;
    }

    int32 matched = 0;
    for (const ObjectHandle handle : loaded.Value().Get().Value()->Actors()) {
        auto actor = world.Objects().Resolve<Actor>(world.Access(), handle);
        if (!actor) {
            return -1;
        }

        for (const ObjectHandle owned : actor.Value().Get().Value()->Components()) {
            auto mesh =
                world.Objects().Resolve<InstancedStaticMeshComponent>(world.Access(), owned);
            if (!mesh) {
                return -1;
            }

            for (const InstancedStaticMeshInstanceData& instance :
                 mesh.Value().Get().Value()->PerInstanceSmData()) {
                const Transform expected = PlacedAt(matched);
                if (!(instance.transform.translation == expected.translation) ||
                    !(instance.transform.scale == expected.scale) ||
                    !(instance.transform.rotation == expected.rotation)) {
                    return -1;
                }

                ++matched;
            }
        }
    }

    return matched;
}

} // namespace

// 인스턴스 1,300,000개를 컴포넌트 하나에 넣은 레벨과 100개에 나눈 레벨이 저장 검증을 지나 저장되고,
// 다른 World에서 열면 모든 인스턴스가 같다.
TEST(LevelBody_LargeInstanceArraysRoundTrip) {
    // 묶음 원소 하나는 8 byte 실수 열이다(3.2절 — 회전 4, 위치 3, scale 3).
    constexpr usize ElementBytes = 80;
    for (const int32 components : {1, 100}) {
        SystemAllocator allocator;
        LevelBodyEncodeResult body(allocator);
        {
            InstanceWorld source(allocator, 1, WorldKind::Editor);
            REQUIRE(source.ready);
            auto level = source.world->CreateLevel("Instances");
            REQUIRE(level);
            REQUIRE(Fill(*source.world, level.Value(), components, LargeInstanceCount));
            Array<LevelDiagnostic> found(allocator);
            REQUIRE(ValidateLevelForSave(source.world->Objects(), source.types,
                                         source.world->Access(), level.Value(),
                                         LevelCheckPoint::EditorSave, found));
            CHECK(found.IsEmpty());
            REQUIRE(EncodeLevelBody(allocator, source.world->Objects(), source.types,
                                    source.world->Access(), level.Value(), LevelSaveConfig::Editor,
                                    body));
            REQUIRE(source.world->Shutdown());
        }

        // 나머지(Level·Actor·컴포넌트의 다른 필드)는 컴포넌트마다 몇 KiB 안쪽이다.
        constexpr usize Instances = static_cast<usize>(LargeInstanceCount) * ElementBytes;
        CHECK(body.bytes.Size() > Instances);
        CHECK(body.bytes.Size() < Instances + static_cast<usize>(components + 1) * 8192);

        InstanceWorld target(allocator, 2, WorldKind::Game);
        REQUIRE(target.ready);
        {
            WorldBodyLoadOptions options;
            options.configuration = ClassDefaultsConfiguration::Editor;
            auto stage = BeginLevelBody(
                allocator, target.world->Objects(), target.types, target.world->Access(),
                body.bytes.View(),
                WorldBodyTables{body.description.types.View(), body.description.subobjects.View()},
                options);
            REQUIRE(stage);
            REQUIRE(ValidateWorldBody(*stage.Value()));
            auto adopted = AdoptLevelBody(allocator, *target.world, *stage.Value());
            REQUIRE(adopted);
            // 레벨의 WorldSettings가 Actor 하나로 함께 편입된다.
            CHECK(adopted.Value().actors == static_cast<uint32>(components) + 1);
            CHECK(CountMatching(*target.world, adopted.Value().level) == LargeInstanceCount);
        }

        REQUIRE(target.world->Shutdown());
    }
}

} // namespace large_instance_level_tests_file
