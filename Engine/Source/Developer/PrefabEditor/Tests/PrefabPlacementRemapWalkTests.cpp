#include <Core/Memory/SystemAllocator.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabLimits.h>
#include <Prefab/PrefabModule.h>
#include <Prefab/PrefabOverride.generated.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <Prefab/PrefabSpawn.h>
#include <PrefabEditor/PrefabPlacementRemap.h>
#include <TestSupport/Test.h>
#include <World/World.h>

// 레벨 복제 배치 다시 매기기 hook의 구성 걷기
// 시험이다(Docs/Design/Prefab/12-Pf6NestingVariant.ko.md 15.27절 PF6d1): derive는 원형을 해석하지
// 않고 variant 기준·nested·추가 중첩 인스턴스를 걸어 펼친 노드 주소 Entity 상위 집합을 대응한다 —
// 집합 주소에는 그 집합 접두를 붙이고, 같은 잎을 두 번 중첩해도 경로로 갈리며, 열리지 않은 prefab
// 가지와 자기 중첩 순환은 Warning 뒤 그 가지만 건너뛴다.
namespace rocks::prefab_placement_remap_walk_tests_file {

namespace {

constexpr ContextId WalkContext{0x5052454d57414c4bull, 1};
constexpr Guid OldInstance{0x574f4c4400000000ull, 1};
constexpr Guid FreshInstance{0x574e455700000000ull, 2};
// 시험 prefab 에셋이다: Leaf(Object 둘 + ClassSubobject), Nest(본문 + Leaf 중첩 둘), Variant(Nest
// 기준 + Leaf 추가 중첩), Cycle(자기 자신을 중첩).
constexpr AssetId LeafAsset{Guid{0x574c454146000000ull, 1}};
constexpr AssetId NestAsset{Guid{0x574e455354000000ull, 2}};
constexpr AssetId VariantAsset{Guid{0x5756415249000000ull, 3}};
constexpr AssetId CycleAsset{Guid{0x5743594300000000ull, 4}};
// 노드 NodeGuid다.
constexpr Guid LeafA{0x4c41000000000000ull, 1};
constexpr Guid LeafB{0x4c42000000000000ull, 2};
constexpr Guid LeafSub{0x4c53000000000000ull, 3};
constexpr Guid BodyNode{0x424f000000000000ull, 4};
constexpr Guid CycleNode{0x4359000000000000ull, 5};
constexpr Guid AddedInner{0x4149000000000000ull, 6};
constexpr Guid Vanished{0x5641000000000000ull, 7};
constexpr Guid MissingNode{0x4d4e000000000000ull, 8};
// 중첩 인스턴스 Guid다(Added는 variant 집합의 추가 중첩 G, Missing은 원형에 없는 경로 머리).
constexpr Guid FirstNest{0x4e31000000000000ull, 1};
constexpr Guid SecondNest{0x4e32000000000000ull, 2};
constexpr Guid AddedNest{0x4147000000000000ull, 3};
constexpr Guid MissingNest{0x4d47000000000000ull, 4};
constexpr Guid SelfNest{0x5345000000000000ull, 5};
// 시험 catalog 칸 수다.
constexpr usize CatalogSlots = 4;

struct WalkScene {
    WalkScene() noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() && RegisterPrefabTypes(modules).IsOk();
    }

    ~WalkScene() {
        CHECK(modules.Unregister().IsOk());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
};

// AssetId → PrefabAsset handle 찾기다(hidden은 NotFound — 열리지 않은 prefab).
struct Catalog {
    AssetId ids[CatalogSlots]{};
    ObjectHandle objects[CatalogSlots]{};
    usize count = 0;
    AssetId hidden{};
};

Result<ObjectHandle> FindInCatalog(void* user, AssetId asset) noexcept {
    const auto& catalog = *static_cast<const Catalog*>(user);
    if (asset == catalog.hidden) {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    for (usize index = 0; index < catalog.count; ++index) {
        if (catalog.ids[index] == asset) {
            return Result<ObjectHandle>::Success(catalog.objects[index]);
        }
    }

    return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
}

PrefabNodeAddress AddressOf(Allocator& allocator, Span<const Guid> path, Guid node) noexcept {
    PrefabNodeAddress address(allocator);
    address.node = node;
    CHECK(address.instancePath.TryAppend(path));
    return address;
}

PrefabPlacement PlacementOf(Allocator& allocator, Guid instance, AssetId prefab) noexcept {
    PrefabPlacement placement(allocator);
    placement.instanceGuid = instance;
    placement.prefab.asset = prefab;
    return placement;
}

// 추가 노드 하나(kind — NestedInstance면 prefab)를 set 끝에 둔다(주소는 빈 경로 node).
void AddNode(Allocator& allocator, PrefabOverrideSet& set, PrefabAddedNodeKind kind, Guid node,
             AssetId prefab = AssetId{}) noexcept {
    PrefabAddedNode added(allocator);
    added.kind = kind;
    added.prefab.asset = prefab;
    REQUIRE(set.added.TryPushBack(Move(added)));
    REQUIRE(set.addresses.TryPushBack(AddressOf(allocator, {}, node)));
}

// path 아래 node의 주소 Entity 대응이 out에 있는지다.
bool HasAddress(Span<const EntityRemap> out, Span<const Guid> path, Guid node) noexcept {
    const Guid entity = DerivePrefabAddressEntity(path, node);
    const EntityRemap expected{DerivePrefabEntityId(OldInstance, entity),
                               DerivePrefabEntityId(FreshInstance, entity)};
    for (const EntityRemap& entry : out) {
        if (entry.from == expected.from && entry.to == expected.to) {
            return true;
        }
    }

    return false;
}

// 새 PrefabAsset을 fill로 채운 handle이다(실패하면 CHECK 실패 + null handle).
template <class Fill>
ObjectHandle MakePrefab(ObjectRegistry& registry, const ObjectAccessContext& access,
                        Fill&& fill) noexcept {
    auto prefab = registry.NewObject<PrefabAsset>(access, GeneratedType<PrefabAsset>::Id());
    CHECK(prefab);
    if (!prefab) {
        return ObjectHandle{};
    }

    auto borrowed = registry.ResolveForWrite<PrefabAsset>(access, prefab.Value().Handle());
    CHECK(borrowed);
    if (!borrowed) {
        return ObjectHandle{};
    }

    auto value = borrowed.Value().Get();
    CHECK(value);
    if (!value) {
        return ObjectHandle{};
    }

    fill(*value.Value());
    return prefab.Value().Handle();
}

void AddInfo(PrefabAsset& asset, Guid node, PrefabNodeKind kind = PrefabNodeKind::Object) noexcept {
    PrefabNodeInfo info;
    info.node = node;
    info.kind = kind;
    REQUIRE(asset.nodeInfo.TryPushBack(info));
}

} // namespace

// variant 배치: Variant(기준 Nest + 집합 — [N1] LeafB 주소·사라진 노드·추가 중첩 G → Leaf),
// Nest(본문
// + Leaf 중첩 N1(집합 — LeafA 주소·추가 Object)·N2), 배치 집합([N2] LeafA — 걷기와 겹침·원형에
// 없는 경로 [M]). 대응은 주소 Entity 열한 개(중복 없음, ClassSubobject 없음)다: 배치·variant 집합
// 주소, 본문 노드, N1 집합 주소에 접두 [N1], 같은 Leaf 세 사본 [N1]·[N2]·[G]. Leaf가 열리지 않으면
// 그 가지만 빠져 여덟 개다. 자기 자신을 중첩한 prefab은 깊이 한도까지(경로 0–16) 걷고 멈춘다.
TEST(PrefabPlacementRemap_DeriveWalksVariantAndNestedNodes) {
    WalkScene scene;
    REQUIRE(scene.registered);
    Allocator& allocator = scene.allocator;
    const EntityRemapPlacementHook& hook = PrefabPlacementRemapHook();
    {
        ObjectRegistry registry(allocator, scene.types, WalkContext);
        const ObjectAccessContext access = registry.OwnerAccess();
        {
            Catalog catalog;
            const auto put = [&](AssetId id, ObjectHandle object) noexcept {
                catalog.ids[catalog.count] = id;
                catalog.objects[catalog.count] = object;
                ++catalog.count;
            };

            put(LeafAsset, MakePrefab(registry, access, [&](PrefabAsset& leaf) noexcept {
                    AddInfo(leaf, LeafA);
                    AddInfo(leaf, LeafSub, PrefabNodeKind::ClassSubobject);
                    AddInfo(leaf, LeafB);
                }));
            put(NestAsset, MakePrefab(registry, access, [&](PrefabAsset& nest) noexcept {
                    AddInfo(nest, BodyNode);
                    PrefabPlacement first = PlacementOf(allocator, FirstNest, LeafAsset);
                    REQUIRE(first.overrides.addresses.TryPushBack(AddressOf(allocator, {}, LeafA)));
                    first.overrides.archetypeNodes = 1;
                    AddNode(allocator, first.overrides, PrefabAddedNodeKind::Object, AddedInner);
                    REQUIRE(nest.nested.TryPushBack(Move(first)));
                    REQUIRE(nest.nested.TryPushBack(PlacementOf(allocator, SecondNest, LeafAsset)));
                }));
            const Guid firstStep[] = {FirstNest};
            put(VariantAsset, MakePrefab(registry, access, [&](PrefabAsset& variant) noexcept {
                    variant.base.asset = NestAsset;
                    REQUIRE(variant.overrides.addresses.TryPushBack(
                        AddressOf(allocator, firstStep, LeafB)));
                    REQUIRE(variant.overrides.addresses.TryPushBack(
                        AddressOf(allocator, {}, Vanished)));
                    variant.overrides.archetypeNodes = 2;
                    AddNode(allocator, variant.overrides, PrefabAddedNodeKind::NestedInstance,
                            AddedNest, LeafAsset);
                }));
            const Guid selfStep[] = {SelfNest};
            put(CycleAsset, MakePrefab(registry, access, [&](PrefabAsset& cycle) noexcept {
                    AddInfo(cycle, CycleNode);
                    REQUIRE(cycle.nested.TryPushBack(PlacementOf(allocator, SelfNest, CycleAsset)));
                }));

            EntityRemapAssets assets;
            assets.registry = &registry;
            assets.access = &access;
            assets.find = &FindInCatalog;
            assets.user = &catalog;

            InstancedStruct<> element;
            REQUIRE(element.Emplace<PrefabPlacement>(scene.types, allocator));
            PrefabPlacement& placement = *element.Get<PrefabPlacement>();
            placement.instanceGuid = OldInstance;
            placement.prefab.asset = VariantAsset;
            const Guid secondStep[] = {SecondNest};
            const Guid missingStep[] = {MissingNest};
            REQUIRE(
                placement.overrides.addresses.TryPushBack(AddressOf(allocator, secondStep, LeafA)));
            REQUIRE(placement.overrides.addresses.TryPushBack(
                AddressOf(allocator, missingStep, MissingNode)));
            placement.overrides.archetypeNodes = 2;

            const Guid addedStep[] = {AddedNest};
            Array<EntityRemap> out(allocator);
            REQUIRE(hook.derive(&assets, element, FreshInstance, out));
            CHECK(out.Size() == 11);
            CHECK(HasAddress(out.View(), secondStep, LeafA));
            CHECK(HasAddress(out.View(), missingStep, MissingNode));
            CHECK(HasAddress(out.View(), firstStep, LeafB));
            CHECK(HasAddress(out.View(), {}, Vanished));
            CHECK(HasAddress(out.View(), {}, AddedNest));
            CHECK(HasAddress(out.View(), {}, BodyNode));
            CHECK(HasAddress(out.View(), firstStep, LeafA));
            CHECK(HasAddress(out.View(), firstStep, AddedInner));
            CHECK(HasAddress(out.View(), secondStep, LeafB));
            CHECK(HasAddress(out.View(), addedStep, LeafA));
            CHECK(HasAddress(out.View(), addedStep, LeafB));
            CHECK(!HasAddress(out.View(), firstStep, LeafSub));
            CHECK(!HasAddress(out.View(), {}, AddedInner));

            // Leaf가 열리지 않음: Leaf 본문에서만 온 노드([N2] LeafB·[G] LeafA·[G] LeafB)가 빠진다
            // (집합 주소는 그 집합을 지닌 prefab 몫이라 남는다).
            catalog.hidden = LeafAsset;
            out.Clear();
            REQUIRE(hook.derive(&assets, element, FreshInstance, out));
            CHECK(out.Size() == 8);
            CHECK(HasAddress(out.View(), firstStep, LeafA));
            CHECK(HasAddress(out.View(), firstStep, LeafB));
            CHECK(!HasAddress(out.View(), secondStep, LeafB));
            CHECK(!HasAddress(out.View(), addedStep, LeafA));
            CHECK(!HasAddress(out.View(), addedStep, LeafB));
            catalog.hidden = AssetId{};

            // 자기 중첩 순환: 경로 길이 0–MaxPrefabNestingDepth의 CycleNode 주소까지만이다.
            placement.prefab.asset = CycleAsset;
            placement.overrides = PrefabOverrideSet(allocator);
            out.Clear();
            REQUIRE(hook.derive(&assets, element, FreshInstance, out));
            CHECK(out.Size() == usize{MaxPrefabNestingDepth} + 1);
            Array<Guid> path(allocator);
            for (uint32 depth = 0; depth <= MaxPrefabNestingDepth; ++depth) {
                CHECK(HasAddress(out.View(), path.View(), CycleNode));
                REQUIRE(path.TryPushBack(selfStep[0]));
            }

            CHECK(!HasAddress(out.View(), path.View(), CycleNode));
        }

        CHECK(registry.Shutdown(access));
    }
}

} // namespace rocks::prefab_placement_remap_walk_tests_file
