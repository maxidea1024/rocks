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
// 순환 시험 prefab이다(PingAsset·PongAsset은 서로를 기준으로 둔 variant, ForkAsset은 본문 없이
// 자기를 셋 중첩, OuterAsset은 Leaf와 Fork를 중첩).
constexpr AssetId PingAsset{Guid{0x5750494e47000000ull, 5}};
constexpr AssetId PongAsset{Guid{0x57504f4e47000000ull, 6}};
constexpr AssetId ForkAsset{Guid{0x57464f524b000000ull, 7}};
constexpr AssetId OuterAsset{Guid{0x574f555445520000ull, 8}};
constexpr Guid PingNode{0x5049000000000000ull, 9};
constexpr Guid PongNode{0x504f000000000000ull, 10};
constexpr Guid OuterNode{0x4f55000000000000ull, 11};
constexpr Guid ForkNests[] = {
    {0x4631000000000000ull, 1}, {0x4632000000000000ull, 2}, {0x4633000000000000ull, 3}};
constexpr Guid LeafNest{0x4c4e000000000000ull, 12};
// 시험 catalog 칸 수다.
constexpr usize CatalogSlots = 8;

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
    // 찾기가 failingError로 실패하는 prefab이다(NotFound가 아닌 조회 오류).
    AssetId failing{};
    ErrorCode failingError = ErrorCode::None;
};

Result<ObjectHandle> FindInCatalog(void* user, AssetId asset) noexcept {
    const auto& catalog = *static_cast<const Catalog*>(user);
    if (asset == catalog.hidden) {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    if (asset == catalog.failing) {
        return Result<ObjectHandle>::Failure(catalog.failingError);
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

// 걷기 한도와 가지 오류: 서로를 기준으로 둔 variant 둘(Ping ↔ Pong)은 기준 사슬 한도에서 멈춰 두
// 집합 주소만 대응한다. 본문 없이 자기를 셋 중첩한 Fork는 out이 늘지 않아도 일 수 상한에서 멈춘다.
// Outer(본문 + Leaf·Fork 중첩)에서 중첩 Leaf 찾기가 NotFound가 아닌 오류(Busy)면 그 가지만 Warning
// 뒤 건너뛰고(복제는 계속), 배치 prefab 자신의 같은 오류는 실패다.
TEST(PrefabPlacementRemap_DeriveWalkLimitsAndBranchErrors) {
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

            put(LeafAsset, MakePrefab(registry, access,
                                      [&](PrefabAsset& leaf) noexcept { AddInfo(leaf, LeafA); }));
            put(PingAsset, MakePrefab(registry, access, [&](PrefabAsset& ping) noexcept {
                    ping.base.asset = PongAsset;
                    REQUIRE(
                        ping.overrides.addresses.TryPushBack(AddressOf(allocator, {}, PingNode)));
                    ping.overrides.archetypeNodes = 1;
                }));
            put(PongAsset, MakePrefab(registry, access, [&](PrefabAsset& pong) noexcept {
                    pong.base.asset = PingAsset;
                    REQUIRE(
                        pong.overrides.addresses.TryPushBack(AddressOf(allocator, {}, PongNode)));
                    pong.overrides.archetypeNodes = 1;
                }));
            put(ForkAsset, MakePrefab(registry, access, [&](PrefabAsset& fork) noexcept {
                    for (const Guid& nest : ForkNests) {
                        REQUIRE(fork.nested.TryPushBack(PlacementOf(allocator, nest, ForkAsset)));
                    }
                }));
            put(OuterAsset, MakePrefab(registry, access, [&](PrefabAsset& outer) noexcept {
                    AddInfo(outer, OuterNode);
                    REQUIRE(outer.nested.TryPushBack(PlacementOf(allocator, LeafNest, LeafAsset)));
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

            // 기준 사슬 순환: 두 집합 주소만(중복 제거).
            placement.prefab.asset = PingAsset;
            Array<EntityRemap> out(allocator);
            REQUIRE(hook.derive(&assets, element, FreshInstance, out));
            CHECK(out.Size() == 2);
            CHECK(HasAddress(out.View(), {}, PingNode));
            CHECK(HasAddress(out.View(), {}, PongNode));

            // 분기 순환(본문 없음): 일 수 상한에서 멈추고 대응은 없다.
            placement.prefab.asset = ForkAsset;
            out.Clear();
            REQUIRE(hook.derive(&assets, element, FreshInstance, out));
            CHECK(out.IsEmpty());

            // 가지 조회 오류: Leaf 가지만 빠지고 본문 노드는 대응한다.
            placement.prefab.asset = OuterAsset;
            catalog.failing = LeafAsset;
            catalog.failingError = ErrorCode::Busy;
            out.Clear();
            REQUIRE(hook.derive(&assets, element, FreshInstance, out));
            CHECK(out.Size() == 1);
            CHECK(HasAddress(out.View(), {}, OuterNode));
            const Guid leafStep[] = {LeafNest};
            CHECK(!HasAddress(out.View(), leafStep, LeafA));

            // 배치 prefab 자신의 조회 오류는 실패다.
            catalog.failing = OuterAsset;
            out.Clear();
            auto failed = hook.derive(&assets, element, FreshInstance, out);
            REQUIRE(!failed);
            CHECK(failed.Error() == ErrorCode::Busy);
        }

        CHECK(registry.Shutdown(access));
    }
}

// 4096을 넘는 배치(Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절 E2 — 펼침이 부분
// 그래프로 나뉜다): 3000 노드 Leaf를 넷 중첩한 prefab(12000 노드 — 옛 상한 MaxPrefabNodes * 2를
// 넘는다)도 모든 노드 주소 Entity를 새 instanceGuid로 대응한다(경고·걷기 중단 없음).
TEST(PrefabPlacementRemap_Over4096) {
    constexpr uint32 WideLeafNodes = 3000;
    constexpr AssetId WideLeafAsset{Guid{0x574c574944450000ull, 9}};
    constexpr AssetId WideAsset{Guid{0x5757494445000000ull, 10}};
    constexpr Guid WideNests[] = {{0x5731000000000000ull, 1},
                                  {0x5732000000000000ull, 2},
                                  {0x5733000000000000ull, 3},
                                  {0x5734000000000000ull, 4}};
    constexpr uint64 WideNodeHigh = 0x574e4f4445000000ull;
    WalkScene scene;
    REQUIRE(scene.registered);
    Allocator& allocator = scene.allocator;
    const EntityRemapPlacementHook& hook = PrefabPlacementRemapHook();
    {
        ObjectRegistry registry(allocator, scene.types, WalkContext);
        const ObjectAccessContext access = registry.OwnerAccess();
        {
            Catalog catalog;
            catalog.ids[0] = WideLeafAsset;
            catalog.objects[0] = MakePrefab(registry, access, [&](PrefabAsset& leaf) noexcept {
                for (uint32 index = 0; index < WideLeafNodes; ++index) {
                    AddInfo(leaf, Guid{WideNodeHigh, index + 1});
                }
            });
            catalog.ids[1] = WideAsset;
            catalog.objects[1] = MakePrefab(registry, access, [&](PrefabAsset& wide) noexcept {
                for (const Guid& nest : WideNests) {
                    REQUIRE(wide.nested.TryPushBack(PlacementOf(allocator, nest, WideLeafAsset)));
                }
            });
            catalog.count = 2;

            EntityRemapAssets assets;
            assets.registry = &registry;
            assets.access = &access;
            assets.find = &FindInCatalog;
            assets.user = &catalog;

            InstancedStruct<> element;
            REQUIRE(element.Emplace<PrefabPlacement>(scene.types, allocator));
            PrefabPlacement& placement = *element.Get<PrefabPlacement>();
            placement.instanceGuid = OldInstance;
            placement.prefab.asset = WideAsset;
            Array<EntityRemap> out(allocator);
            REQUIRE(hook.derive(&assets, element, FreshInstance, out));
            const usize nodes = usize{WideLeafNodes} * (sizeof(WideNests) / sizeof(WideNests[0]));
            REQUIRE(nodes > usize{MaxPrefabNodes} * 2);
            CHECK(out.Size() == nodes);
            for (const Guid& nest : WideNests) {
                const Guid step[] = {nest};
                CHECK(HasAddress(out.View(), step, Guid{WideNodeHigh, 1}));
                CHECK(HasAddress(out.View(), step, Guid{WideNodeHigh, WideLeafNodes}));
            }
        }

        CHECK(registry.Shutdown(access));
    }
}

} // namespace rocks::prefab_placement_remap_walk_tests_file
