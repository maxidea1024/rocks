// 편집하는 타입을 저장하기 전에 보이기의 시험이다(Docs/Design/Foliage 11.10절): 저장된 판보다 먼저,
// 닫으면 저장된 판, 저장한 적 없는 타입, 보이는 것이 같으면 다시 만들지 않기, 틀린 값.
#include "FoliageDisplayTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Foliage/Display/FoliageTypeSource.h>
#include <Object/ObjectAccessContext.h>

namespace rocks::test::foliage_live_type_tests_file {

namespace {

using namespace rocks::test::foliage_display;

constexpr int32 SavedCull = 9000;
constexpr int32 EditedCull = 700;

// 편집기에서 열어 둔 정적 메시 타입들이다. 저장된 판과 다른 Registry에 있다.
class OpenTypes final : public FoliageTypeSource {
public:
    // id의 타입을 열고 fill로 고친다. 이미 열렸으면 고치기만 한다.
    template <class Fill>
    bool Edit(uint64 id, Fill&& fill) noexcept {
        ObjectRegistry& registry = *assets_.env.source;
        Item* item = Find(asset_test::FixedId(id));
        if (item == nullptr) {
            auto package = NewPackage(registry, registry.OwnerAccess(), asset_test::FixedId(id),
                                      PackageKind::Editor);
            auto added =
                package ? items_.TryEmplaceBack() : Result<Item*>::Failure(package.Error());
            if (!added) {
                return false;
            }

            item = added.Value();
            item->id = asset_test::FixedId(id);
            item->package = Move(package.Value());
            item->type = asset_test::Make<FoliageTypeStaticMesh>(
                registry, GeneratedType<FoliageTypeStaticMesh>::Id(), item->package.Handle(), "");
        }

        item->isOpen = true;
        const ObjectHandle type = item->type;
        return asset_test::WithBorrow<FoliageTypeStaticMesh>(
            registry, type, [&](FoliageTypeStaticMesh& value) noexcept {
                fill(value);
                return registry
                    .SetReference(registry.OwnerAccess(), type, value.mesh, assets_.Plant())
                    .IsOk();
            });
    }

    void Close(uint64 id) noexcept {
        Item* const item = Find(asset_test::FixedId(id));
        REQUIRE(item != nullptr);
        item->isOpen = false;
    }

    Result<bool> Read(const AssetId& type, const Visitor& visit) noexcept override {
        const Item* const item = Find(type);
        if (item == nullptr || !item->isOpen) {
            return Result<bool>::Success(false);
        }

        ++reads;
        ObjectRegistry& registry = *assets_.env.source;
        ObjectAccessScope scope(registry.OwnerAccess());
        visit.Execute(registry, registry.OwnerAccess(), item->type);
        return Result<bool>::Success(true);
    }

    uint32 reads = 0;

private:
    struct Item {
        AssetId id{};
        RootRef<Package> package;
        ObjectHandle type;
        bool isOpen = true;
    };

    Item* Find(const AssetId& id) noexcept {
        for (Item& item : items_) {
            if (item.id == id) {
                return &item;
            }
        }

        return nullptr;
    }

    PlantAssets assets_{0x464f4c35ull};
    Array<Item> items_{FoliageAllocator()};
};

// 저장된 풀 하나, 열어 둔 타입들, 편집 World다.
struct EditedGarden {
    EditedGarden() noexcept
        : isPublished(plants.AddType(GrassType,
                                     [](FoliageTypeStaticMesh& type) noexcept {
                                         type.endCullDistance = SavedCull;
                                     }) &&
                      plants.cooked.Publish()),
          rig(plants, WorldKind::Editor) {
        REQUIRE(isPublished && rig.isReady);
        rig.Foliage().SetTypeSource(&open);
        cell = rig.AddCell(IntVec2(0, 0));
    }

    ~EditedGarden() {
        rig.Foliage().SetTypeSource(nullptr);
    }

    // id가 바뀌었다고 알리고 한 Tick을 돈다.
    bool Change(uint64 id) noexcept {
        const AssetId type = asset_test::FixedId(id);
        rig.Foliage().TypesChanged(Span<const AssetId>(&type, 1));
        return rig.Tick();
    }

    int32 CullOf(uint32 block) noexcept {
        int32 cull = -1;
        rig.Look(rig.Part(cell, block),
                 [&](const FoliageInstancedStaticMeshComponent& value) noexcept {
                     cull = value.InstanceEndCullDistance();
                 });
        return cull;
    }

    FoliageLogs logs;
    PlantAssets plants{0x464f4c34ull};
    bool isPublished = false;
    OpenTypes open;
    FoliageWorldRig rig;
    ObjectHandle cell;
};

void EditCull(FoliageTypeStaticMesh& type) noexcept {
    type.endCullDistance = EditedCull;
}

} // namespace

// 고치면 저장하지 않아도 다음 Tick에 보이고, 닫으면 저장된 것으로 돌아간다. 놓는 규칙만 바뀌면
// 컴포넌트를 그대로 둔다.
TEST(Foliage_LiveTypeShowsUnsavedEdits) {
    EditedGarden garden;
    FoliageWorldRig& rig = garden.rig;
    const uint32 block = rig.AddPlants(garden.cell, GrassType, 3);
    REQUIRE(rig.Settle());
    CHECK(garden.CullOf(block) == SavedCull);
    const ObjectHandle saved = rig.Part(garden.cell, block);

    // 연 것만으로는 저장된 것과 같아 그대로다.
    REQUIRE(garden.open.Edit(GrassType, [](FoliageTypeStaticMesh& type) noexcept {
        type.endCullDistance = SavedCull;
    }) && garden.Change(GrassType));
    CHECK(garden.open.reads == 1 && rig.Part(garden.cell, block) == saved);

    REQUIRE(garden.open.Edit(GrassType, &EditCull));
    const AssetId type = asset_test::FixedId(GrassType);
    rig.Foliage().TypesChanged(Span<const AssetId>(&type, 1));
    CHECK(rig.Foliage().HasPendingInstances() && garden.CullOf(block) == SavedCull);
    REQUIRE(rig.Tick());
    CHECK(garden.CullOf(block) == EditedCull && garden.open.reads == 2);
    const ObjectHandle edited = rig.Part(garden.cell, block);
    CHECK(rig.Count(edited) == 3 && !rig.Foliage().HasPendingInstances());

    // 밀도를 끄는 동안이다. 알리지 않은 Tick에는 읽지 않는다.
    REQUIRE(garden.open.Edit(
                GrassType, [](FoliageTypeStaticMesh& value) noexcept { value.density = 321.0f; }) &&
            garden.Change(GrassType) && rig.Tick());
    CHECK(rig.Part(garden.cell, block) == edited && garden.open.reads == 3);

    garden.open.Close(GrassType);
    REQUIRE(garden.Change(GrassType));
    CHECK(garden.CullOf(block) == SavedCull && rig.Count(rig.Part(garden.cell, block)) == 3);
    CHECK(garden.logs.Warnings() == 0 && garden.logs.Errors() == 0);
}

// 늦게 읽힌 저장된 판도, 다시 저장한 판도 편집하는 값을 덮지 않는다. 닫으면 마지막에 저장한
// 판이다.
TEST(Foliage_LiveTypeOutranksTheSavedOne) {
    constexpr int32 ResavedCull = 4321;
    PlantAssets resaved(0x464f4c36ull);
    REQUIRE(resaved.AddType(GrassType, [](FoliageTypeStaticMesh& type) noexcept {
        type.endCullDistance = ResavedCull;
    }) && resaved.cooked.Publish());
    EditedGarden garden;
    FoliageWorldRig& rig = garden.rig;
    REQUIRE(garden.open.Edit(GrassType, &EditCull));
    const uint32 block = rig.AddPlants(garden.cell, GrassType, 2);
    // 저장된 판을 읽기 전에 이미 보인다.
    REQUIRE(rig.Tick());
    CHECK(garden.CullOf(block) == EditedCull);
    const ObjectHandle part = rig.Part(garden.cell, block);
    REQUIRE(rig.Settle());
    CHECK(rig.Part(garden.cell, block) == part);
    REQUIRE(garden.plants.cooked.Save(resaved.cooked, GrassType) && rig.Settle() && rig.Settle());
    CHECK(rig.Part(garden.cell, block) == part && garden.CullOf(block) == EditedCull);

    // 소스를 떼는 것은 모두 닫는 것이다.
    rig.Foliage().SetTypeSource(nullptr);
    REQUIRE(rig.Tick());
    CHECK(garden.CullOf(block) == ResavedCull);
    CHECK(garden.logs.Warnings() == 0 && garden.logs.Errors() == 0);
}

// 저장한 적 없는 타입도 열려 있으면 Warning 없이 보인다. 닫으면 사라지고 까닭을 한 번 남긴다.
TEST(Foliage_LiveTypeShowsTypesNeverSaved) {
    EditedGarden garden;
    FoliageWorldRig& rig = garden.rig;
    REQUIRE(garden.open.Edit(MissingType, &EditCull));
    const uint32 block = rig.AddPlants(garden.cell, MissingType, 2);
    REQUIRE(rig.Settle() && rig.Settle());
    CHECK(garden.CullOf(block) == EditedCull && garden.logs.Warnings() == 0);

    garden.open.Close(MissingType);
    REQUIRE(garden.Change(MissingType));
    CHECK(rig.Parts(garden.cell, block).IsEmpty() && !rig.Foliage().HasPendingInstances());
    CHECK(garden.logs.Warnings() == 1);

    // 알림의 목록이 비면 모두 다시 본다.
    REQUIRE(garden.open.Edit(MissingType, &EditCull));
    rig.Foliage().TypesChanged({});
    REQUIRE(rig.Tick());
    CHECK(garden.CullOf(block) == EditedCull && rig.Count(rig.Part(garden.cell, block)) == 2);
    CHECK(garden.logs.Warnings() == 1 && garden.logs.Errors() == 0);
}

// 고치는 도중의 틀린 값은 앞의 모습을 두고, 같은 까닭은 한 번만 남긴다.
TEST(Foliage_LiveTypeKeepsItsLookWhileInvalid) {
    EditedGarden garden;
    FoliageWorldRig& rig = garden.rig;
    REQUIRE(garden.open.Edit(GrassType, &EditCull));
    const uint32 block = rig.AddPlants(garden.cell, GrassType, 2);
    REQUIRE(rig.Settle());
    const ObjectHandle part = rig.Part(garden.cell, block);
    for (const int32 invalid : {-1, -2}) {
        REQUIRE(garden.open.Edit(GrassType, [invalid](FoliageTypeStaticMesh& type) noexcept {
            type.endCullDistance = invalid;
        }) && garden.Change(GrassType));
        CHECK(rig.Part(garden.cell, block) == part && garden.CullOf(block) == EditedCull);
    }

    CHECK(garden.logs.Warnings() == 1);
    REQUIRE(garden.open.Edit(GrassType, [](FoliageTypeStaticMesh& type) noexcept {
        type.endCullDistance = EditedCull + 1;
    }) && garden.Change(GrassType));
    CHECK(garden.CullOf(block) == EditedCull + 1);
    CHECK(garden.logs.Warnings() == 1 && garden.logs.Errors() == 0);
}

} // namespace rocks::test::foliage_live_type_tests_file
#endif
