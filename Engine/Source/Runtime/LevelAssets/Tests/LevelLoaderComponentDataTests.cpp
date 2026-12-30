#include "../Private/LevelLoaderComponentData.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelComponentTable.h>
#include <Object/ModuleRegistration.h>
#include <TestSupport/Test.h>
#include <World/World.h>
#include <WorldTestFixtures/CookedComponentFixture.generated.h>
#include <WorldTestFixtures/NativeEditDataFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 레벨 로드의 쿠킹 componentData 적용
// 시험이다(Docs/Design/LevelPackage/07-ComponentData.ko.md 7.6절 — TNR13b3,
// ApplyLoadedLevelComponentData): 행 byte가 노드의 ReadCookedLevelData hook에 가고(파생은 기반
// hook), 노드 없음(경로·entity)·노드 형 다름·hook 없음은 CorruptData, hook 오류는 그 오류이며 첫
// 실패에서 멈춘다. 건너뛴 노드가 있으면 모르는 형·소유 Actor 없는 행을 버리고(skippedRows), 없으면
// 같은 행도 CorruptData다. bytes 수가 다르면 InvalidArgument다.
using namespace rocks;
using world_fixture::CookedPayloadChildComponent;
using world_fixture::CookedPayloadComponent;
using world_fixture::NativePayloadComponent;
using world_fixture::SaveActor;
namespace level_loader_component_data_tests_file {

namespace {

// 레벨에 없는 entity다.
constexpr Guid MissingEntity{0x0e7e0000dd110000ull, 0x99};
// 등록되지 않은 형이다.
constexpr TypeId UnknownType{0x0e7e0000dd220000ull, 0x5};
constexpr AssetId LevelAssetId{Guid{0x1e7e1000000000aaull, 0x1}};

constexpr uint8 RowA[] = {0x01, 0x02};
constexpr uint8 RowB[] = {0x03};
constexpr uint8 Poison[] = {world_fixture::CookedPayloadPoison};

// 시험 World와 Level이다: SaveActor 아래 CookedPayloadComponent(a), CookedPayloadChildComponent(b),
// NativePayloadComponent(plain — 쿠킹 hook 없음).
struct ApplyWorld {
    ApplyWorld() noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "LevelLoaderComponentData";
        desc.context = {0x4c4c4344ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~ApplyWorld() {
        if (world.Get() != nullptr) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    bool Start() noexcept {
        if (!registered || world.Get() == nullptr || !world->Initialize()) {
            return false;
        }

        auto made = world->CreateLevel("Applied");
        if (!made) {
            return false;
        }

        level = made.Value();
        SpawnParams params;
        params.level = level;
        auto actor = world->SpawnActor<SaveActor>(params);
        if (!actor) {
            return false;
        }

        auto first = world->AddComponent<CookedPayloadComponent>(actor.Value());
        auto second = world->AddComponent<CookedPayloadChildComponent>(actor.Value());
        auto third = world->AddComponent<NativePayloadComponent>(actor.Value());
        if (!first || !second || !third) {
            return false;
        }

        a = first.Value();
        b = second.Value();
        plain = third.Value();
        return true;
    }

    // node 행이다(키는 같은 레벨 값, type은 그 노드 형).
    bool Row(ObjectHandle node, TypeId type, LevelComponentData& out) noexcept {
        auto ref = world->MakeEntityRef(allocator, node, level);
        if (!ref) {
            return false;
        }

        out.entity = ref.Value().entity;
        out.type = type;
        return out.subPath.TryAssign(ref.Value().subPath.View()).IsOk();
    }

    // node(CookedPayloadComponent 계열)의 hook 기록이다.
    bool Cooked(ObjectHandle node, Span<const uint8> expected, uint32 reads) noexcept {
        auto read =
            world->With<CookedPayloadComponent>(node, [&](CookedPayloadComponent& value) noexcept {
                const Span<const uint8> cooked = value.cooked.View();
                bool same = cooked.Size() == expected.Size();
                for (usize index = 0; same && index < cooked.Size(); ++index) {
                    same = cooked[index] == expected[index];
                }

                return same && value.cookedReads == reads;
            });
        return read && read.Value();
    }

    Result<void> Apply(Span<const LevelComponentData> rows, Span<const Span<const uint8>> bytes,
                       uint32 skippedNodes, uint32& skippedRows) noexcept {
        return level_detail::ApplyLoadedLevelComponentData(allocator, *world, level, LevelAssetId,
                                                           rows, bytes, skippedNodes, skippedRows);
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
    UniquePtr<World> world;
    ObjectHandle level{};
    ObjectHandle a{};
    ObjectHandle b{};
    ObjectHandle plain{};
};

// a·b 행 두 개를 키 순으로 만든다.
bool TwoRows(ApplyWorld& scene, Array<LevelComponentData>& rows, Span<const uint8> (&bytes)[2],
             Span<const uint8> first, Span<const uint8> second) noexcept {
    LevelComponentData left(scene.allocator);
    LevelComponentData right(scene.allocator);
    if (!scene.Row(scene.a, GeneratedType<CookedPayloadComponent>::Id(), left) ||
        !scene.Row(scene.b, GeneratedType<CookedPayloadChildComponent>::Id(), right)) {
        return false;
    }

    const bool swapped = LevelComponentDataLess(right, left);
    rows.Clear();
    if (!rows.TryPushBack(swapped ? Move(right) : Move(left)) ||
        !rows.TryPushBack(swapped ? Move(left) : Move(right))) {
        return false;
    }

    bytes[0] = swapped ? second : first;
    bytes[1] = swapped ? first : second;
    return true;
}

} // namespace

// 행 byte가 노드 hook에 간다(파생은 기반 hook). 행이 없으면 아무 일도 없다.
TEST(LevelLoaderComponentData_AppliesRows) {
    ApplyWorld scene;
    REQUIRE(scene.Start());
    uint32 skipped = 7;
    REQUIRE(
        scene.Apply(Span<const LevelComponentData>(), Span<const Span<const uint8>>(), 0, skipped));
    CHECK(skipped == 0);

    Array<LevelComponentData> rows(scene.allocator);
    Span<const uint8> bytes[2];
    REQUIRE(TwoRows(scene, rows, bytes, Span<const uint8>(RowA), Span<const uint8>(RowB)));
    REQUIRE(scene.Apply(rows.View(), Span<const Span<const uint8>>(bytes, 2), 0, skipped));
    CHECK(skipped == 0);
    CHECK(scene.Cooked(scene.a, Span<const uint8>(RowA), 1));
    CHECK(scene.Cooked(scene.b, Span<const uint8>(RowB), 1));

    // bytes 수가 다르면 InvalidArgument다(hook을 부르지 않는다).
    CHECK(scene.Apply(rows.View(), Span<const Span<const uint8>>(bytes, 1), 0, skipped).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(scene.Cooked(scene.a, Span<const uint8>(RowA), 1));
}

// 노드 없음(경로·entity)·노드 형 다름·hook 없음은 CorruptData, hook 오류는 그 오류이고 첫 실패에서
// 멈춘다.
TEST(LevelLoaderComponentData_Refusals) {
    ApplyWorld scene;
    REQUIRE(scene.Start());
    uint32 skipped = 0;
    const Span<const uint8> one[] = {Span<const uint8>(RowA)};

    // 경로가 없는 노드.
    {
        LevelComponentData row(scene.allocator);
        REQUIRE(scene.Row(scene.a, GeneratedType<CookedPayloadComponent>::Id(), row));
        REQUIRE(row.subPath.TryAppend("Missing"));
        CHECK(scene.Apply(Span<const LevelComponentData>(&row, 1), one, 0, skipped).Error() ==
              ErrorCode::CorruptData);
    }

    // 레벨에 없는 entity(건너뛴 노드가 없으면 버리지 않는다).
    {
        LevelComponentData row(scene.allocator);
        REQUIRE(scene.Row(scene.a, GeneratedType<CookedPayloadComponent>::Id(), row));
        row.entity = MissingEntity;
        CHECK(scene.Apply(Span<const LevelComponentData>(&row, 1), one, 0, skipped).Error() ==
              ErrorCode::CorruptData);
        CHECK(skipped == 0);
    }

    // 노드 형 다름.
    {
        LevelComponentData row(scene.allocator);
        REQUIRE(scene.Row(scene.b, GeneratedType<CookedPayloadComponent>::Id(), row));
        CHECK(scene.Apply(Span<const LevelComponentData>(&row, 1), one, 0, skipped).Error() ==
              ErrorCode::CorruptData);
    }

    // 등록되지 않은 형(건너뛴 노드가 없으면 형 다름이다).
    {
        LevelComponentData row(scene.allocator);
        REQUIRE(scene.Row(scene.a, UnknownType, row));
        CHECK(scene.Apply(Span<const LevelComponentData>(&row, 1), one, 0, skipped).Error() ==
              ErrorCode::CorruptData);
    }

    // hook 없음.
    {
        LevelComponentData row(scene.allocator);
        REQUIRE(scene.Row(scene.plain, GeneratedType<NativePayloadComponent>::Id(), row));
        CHECK(scene.Apply(Span<const LevelComponentData>(&row, 1), one, 0, skipped).Error() ==
              ErrorCode::CorruptData);
    }

    CHECK(scene.Cooked(scene.a, Span<const uint8>(), 0));
    CHECK(scene.Cooked(scene.b, Span<const uint8>(), 0));

    // hook 오류는 그 오류이고(형이 빈 상태로 둔다) 뒤 행은 적용하지 않는다.
    Array<LevelComponentData> rows(scene.allocator);
    Span<const uint8> bytes[2];
    REQUIRE(TwoRows(scene, rows, bytes, Span<const uint8>(Poison), Span<const uint8>(Poison)));
    CHECK(scene.Apply(rows.View(), Span<const Span<const uint8>>(bytes, 2), 0, skipped).Error() ==
          ErrorCode::CorruptData);
    const uint32 readsA = scene.Cooked(scene.a, Span<const uint8>(), 1) ? 1 : 0;
    const uint32 readsB = scene.Cooked(scene.b, Span<const uint8>(), 1) ? 1 : 0;
    CHECK(readsA + readsB == 1);
}

// LP9: 건너뛴 노드가 있으면 모르는 형의 행과 노드를 못 찾는 행(소유 Actor 없음·경로 중간 객체
// 없음)을 버리고(skippedRows) 나머지는 적용한다.
TEST(LevelLoaderComponentData_SkipsRowsOfSkippedNodes) {
    ApplyWorld scene;
    REQUIRE(scene.Start());
    LevelComponentData unknown(scene.allocator);
    LevelComponentData orphan(scene.allocator);
    LevelComponentData applied(scene.allocator);
    REQUIRE(scene.Row(scene.a, UnknownType, unknown));
    REQUIRE(scene.Row(scene.a, GeneratedType<CookedPayloadComponent>::Id(), applied));
    REQUIRE(scene.Row(scene.b, GeneratedType<CookedPayloadChildComponent>::Id(), orphan));
    orphan.entity = MissingEntity;
    const Span<const uint8> bytes[] = {Span<const uint8>(RowB), Span<const uint8>(RowB),
                                       Span<const uint8>(RowA)};
    LevelComponentData rows[] = {Move(unknown), Move(orphan), Move(applied)};
    uint32 skipped = 0;
    REQUIRE(scene.Apply(Span<const LevelComponentData>(rows, 3),
                        Span<const Span<const uint8>>(bytes, 3), 1, skipped));
    CHECK(skipped == 2);
    CHECK(scene.Cooked(scene.a, Span<const uint8>(RowA), 1));
    CHECK(scene.Cooked(scene.b, Span<const uint8>(), 0));

    // 경로 중간 객체가 빠진 행(Actor·형은 있고 노드가 없음)도 건너뛴 노드가 있으면 버린다.
    LevelComponentData through(scene.allocator);
    REQUIRE(scene.Row(scene.b, GeneratedType<CookedPayloadChildComponent>::Id(), through));
    REQUIRE(through.subPath.TryAppend(".Skipped"));
    REQUIRE(scene.Apply(Span<const LevelComponentData>(&through, 1),
                        Span<const Span<const uint8>>(bytes, 1), 1, skipped));
    CHECK(skipped == 1);
    CHECK(scene.Cooked(scene.b, Span<const uint8>(), 0));

    // 건너뛴 노드가 있어도 노드 형 다름은 CorruptData다(등록된 형·있는 Actor).
    LevelComponentData mismatch(scene.allocator);
    REQUIRE(scene.Row(scene.b, GeneratedType<CookedPayloadComponent>::Id(), mismatch));
    CHECK(scene
              .Apply(Span<const LevelComponentData>(&mismatch, 1),
                     Span<const Span<const uint8>>(bytes, 1), 1, skipped)
              .Error() == ErrorCode::CorruptData);
}

} // namespace level_loader_component_data_tests_file
