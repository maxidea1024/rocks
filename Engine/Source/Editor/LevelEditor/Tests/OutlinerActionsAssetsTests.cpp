#include "../Private/Outliner/OutlinerActions.h"

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/AssetReferenceFixture.generated.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// Outliner Asset Options의 참조 에셋 모으기 시험이다(Docs/Design/RocksStrata/
// 36-PlacementAndMenus.ko.md 36.3절 20 PA4c): 루트 → 나머지 Component → Actor 차례, null 참조
// 빠짐, EditorOnly 필드·EditorOnly 타입 Component 빠짐, 여러 Actor의 같은 참조는 한 번, 다른 레벨·
// 파괴 대기 Actor 빠짐, 빈 선택은 빈 결과.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace outliner_actions_assets_tests_file {

using editor::OutlinerActions;
using world_fixture::AssetReferenceComponent;
using world_fixture::AssetReferenceEntry;
using world_fixture::AssetValueScene;
using world_fixture::EditorValueScene;
using world_fixture::SaveActor;

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;
constexpr AssetId RootAsset{Guid{0xA55E7ull, 1}};
constexpr AssetId ExtraAsset{Guid{0xA55E7ull, 2}};
constexpr AssetId ActorAsset{Guid{0xA55E7ull, 3}};
constexpr AssetId EditorFieldAsset{Guid{0xA55E7ull, 4}};
constexpr AssetId EditorTypeAsset{Guid{0xA55E7ull, 5}};
constexpr AssetId SecondAsset{Guid{0xA55E7ull, 6}};
constexpr AssetId OtherLevelAsset{Guid{0xA55E7ull, 7}};
constexpr AssetId DoomedAsset{Guid{0xA55E7ull, 8}};
constexpr AssetId IconAsset{Guid{0xA55E7ull, 9}};
constexpr AssetId ListFirstAsset{Guid{0xA55E7ull, 10}};
constexpr AssetId ListSecondAsset{Guid{0xA55E7ull, 11}};
constexpr AssetId KeyFirstAsset{Guid{0xA55E7ull, 12}};
constexpr AssetId KeySecondAsset{Guid{0xA55E7ull, 13}};

// 편집 World 하나다(World 타입과 World 시험 fixture 타입을 등록한다).
struct AssetsFixture {
    AssetsFixture() noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "OutlinerAssets";
        desc.context = {0x4F55544C41ull, 2u};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = WorldKind::Editor;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~AssetsFixture() {
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    bool Start() noexcept {
        return registered && world && world->Initialize().IsOk();
    }

    // level(비면 영구 Level)에 SaveActor를 두고 Actor 자신의 Soft 참조를 actorAsset으로 쓴다.
    ObjectHandle SpawnSaveActor(AssetId actorAsset, ObjectHandle level = {}) noexcept {
        SpawnParams params;
        params.level = level;
        auto spawned = world->SpawnActor<SaveActor>(params);
        if (!spawned) {
            return {};
        }

        auto set = world->With<SaveActor>(spawned.Value(), [&](SaveActor& value) noexcept {
            return value.asset.TryAssign(actorAsset, StringView());
        });
        return set ? spawned.Value() : ObjectHandle{};
    }

    // actor에 AssetValueScene을 더해 Soft 참조를 asset으로 쓴다(root면 루트로 둔다).
    ObjectHandle AddAssetScene(ObjectHandle actor, AssetId asset, bool root = false,
                               AssetId editorAsset = {}) noexcept {
        auto added = world->AddComponent<AssetValueScene>(actor);
        if (!added) {
            return {};
        }

        auto set =
            world->With<AssetValueScene>(added.Value(), [&](AssetValueScene& value) noexcept {
                auto assigned = value.asset.TryAssign(asset, StringView());
                if (!assigned) {
                    return assigned;
                }

                return value.editorAsset.TryAssign(editorAsset, StringView());
            });
        if (!set) {
            return {};
        }

        if (root) {
            auto rooted = world->With<Actor>(actor, [&](Actor& value) noexcept {
                return value.SetRootComponent(added.Value());
            });
            if (!rooted) {
                return {};
            }
        }

        return added.Value();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<World> world;
    bool registered = false;
};

} // namespace

TEST(OutlinerActions_ReferencedAssets) {
    AssetsFixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;

    // 첫 Actor: 나머지 Component를 루트보다 먼저 더해도 루트가 먼저다. 같은 참조는 한 번이고
    // EditorOnly 필드(editorAsset)·EditorOnly 타입 Component(EditorValueScene)는 빠진다.
    const ObjectHandle first = fixture.SpawnSaveActor(ActorAsset);
    REQUIRE(!first.IsNull());
    REQUIRE(!fixture.AddAssetScene(first, ExtraAsset).IsNull());
    REQUIRE(!fixture.AddAssetScene(first, RootAsset, true, EditorFieldAsset).IsNull());
    REQUIRE(!fixture.AddAssetScene(first, RootAsset).IsNull());
    auto editorScene = world.AddComponent<EditorValueScene>(first);
    REQUIRE(editorScene);
    REQUIRE(world.With<EditorValueScene>(editorScene.Value(), [](EditorValueScene& value) noexcept {
        return value.asset.TryAssign(EditorTypeAsset, StringView());
    }));

    const ObjectHandle level = world.PersistentLevel();
    Array<AssetId> out(fixture.allocator);
    REQUIRE(out.TryPushBack(DoomedAsset));
    const ObjectHandle one[] = {first};
    REQUIRE(OutlinerActions::ReferencedAssets(fixture.allocator, world, level, one, out));
    REQUIRE(out.Size() == 3);
    CHECK(out[0] == RootAsset);
    CHECK(out[1] == ExtraAsset);
    CHECK(out[2] == ActorAsset);

    // 둘째 Actor: 루트 참조는 새것, Actor 참조는 첫 Actor 루트와 같다(한 번 — 처음 차례). null
    // 참조만 가진 Actor는 아무것도 더하지 않는다.
    const ObjectHandle second = fixture.SpawnSaveActor(RootAsset);
    REQUIRE(!second.IsNull());
    REQUIRE(!fixture.AddAssetScene(second, SecondAsset, true).IsNull());
    const ObjectHandle empty = fixture.SpawnSaveActor(AssetId{});
    REQUIRE(!empty.IsNull());
    REQUIRE(!fixture.AddAssetScene(empty, AssetId{}, true).IsNull());

    // 다른 레벨·파괴 대기 Actor는 빠진다.
    auto sublevel = world.CreateLevel("AssetsSubLevel");
    REQUIRE(sublevel);
    const ObjectHandle elsewhere = fixture.SpawnSaveActor(OtherLevelAsset, sublevel.Value());
    const ObjectHandle doomed = fixture.SpawnSaveActor(DoomedAsset);
    REQUIRE(!elsewhere.IsNull() && !doomed.IsNull());
    REQUIRE(world.DestroyActor(doomed));

    const ObjectHandle many[] = {empty, first, elsewhere, second, doomed};
    REQUIRE(OutlinerActions::ReferencedAssets(fixture.allocator, world, level, many, out));
    REQUIRE(out.Size() == 4);
    CHECK(out[0] == RootAsset);
    CHECK(out[1] == ExtraAsset);
    CHECK(out[2] == ActorAsset);
    CHECK(out[3] == SecondAsset);

    // 빈 level은 영구 Level이고, 하위 레벨을 대상으로 하면 그 레벨 Actor만이다.
    REQUIRE(OutlinerActions::ReferencedAssets(fixture.allocator, world, {}, many, out));
    CHECK(out.Size() == 4);
    REQUIRE(
        OutlinerActions::ReferencedAssets(fixture.allocator, world, sublevel.Value(), many, out));
    REQUIRE(out.Size() == 1);
    CHECK(out[0] == OtherLevelAsset);

    // 빈 선택·참조 없는 Actor는 빈 결과다(out을 비운다).
    REQUIRE(OutlinerActions::ReferencedAssets(fixture.allocator, world, level, {}, out));
    CHECK(out.IsEmpty());
    const ObjectHandle nothing[] = {empty};
    REQUIRE(out.TryPushBack(DoomedAsset));
    REQUIRE(OutlinerActions::ReferencedAssets(fixture.allocator, world, level, nothing, out));
    CHECK(out.IsEmpty());
}

// 일반 AssetId 필드, Soft 참조 배열(null 원소 빠짐), AssetId 키 사전을 모두 모은다. 사전
// 값 struct의 마지막 필드가 EditorOnly여도 다음 키는 빠지지 않는다(경로 단계별 EditorOnly).
TEST(OutlinerActions_ReferencedAssetShapes) {
    AssetsFixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle actor = fixture.SpawnSaveActor(AssetId{});
    REQUIRE(!actor.IsNull());
    auto added = world.AddComponent<AssetReferenceComponent>(actor);
    REQUIRE(added);
    auto filled = world.With<AssetReferenceComponent>(
        added.Value(), [&](AssetReferenceComponent& value) noexcept {
            value.icon = IconAsset;
            const AssetId listed[] = {ListFirstAsset, AssetId{}, ListSecondAsset};
            for (const AssetId asset : listed) {
                SoftObjectRef<> reference(fixture.allocator);
                if (!reference.TryAssign(asset, StringView()) ||
                    !value.list.TryPushBack(Move(reference))) {
                    return false;
                }
            }

            AssetReferenceEntry entry;
            entry.weight = 1;
            entry.note = 2;
            return value.keyed.Insert(KeyFirstAsset, entry).IsOk() &&
                   value.keyed.Insert(KeySecondAsset, entry).IsOk();
        });
    REQUIRE(filled && filled.Value());

    Array<AssetId> out(fixture.allocator);
    const ObjectHandle one[] = {actor};
    REQUIRE(OutlinerActions::ReferencedAssets(fixture.allocator, world, world.PersistentLevel(),
                                              one, out));
    // 필드 사이 차례는 스키마 필드 차례(리플렉션 순회)라 정하지 않는다. 배열·사전 안은 원소 차례다.
    const auto at = [&out](AssetId asset) noexcept {
        for (usize index = 0; index < out.Size(); ++index) {
            if (out[index] == asset) {
                return index;
            }
        }

        return out.Size();
    };
    REQUIRE(out.Size() == 5);
    CHECK(at(IconAsset) < out.Size());
    CHECK(at(ListFirstAsset) < at(ListSecondAsset));
    CHECK(at(ListSecondAsset) < out.Size());
    CHECK(at(KeyFirstAsset) < at(KeySecondAsset));
    CHECK(at(KeySecondAsset) < out.Size());
}

} // namespace outliner_actions_assets_tests_file

#endif
