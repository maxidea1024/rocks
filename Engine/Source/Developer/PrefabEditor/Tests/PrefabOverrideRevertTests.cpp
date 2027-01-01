#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Object/PropertyBag.h>
#include <PrefabEditor/PrefabExplicitOverrides.h>
#include <PrefabEditor/PrefabOverrideRevert.h>
#include <TestSupport/Test.h>
#include <World/Component.generated.h>
#include <WorldTestFixtures/PrefabLinksFixture.generated.h>
#include <WorldTestFixtures/PrefabRangeFixture.generated.h>
#include "PrefabOverrideTestScene.h"

// 원형 값으로 되돌리기 시험이다(Docs/Design/Prefab/10-Pf4Override.ko.md 13.8.2절 PF4f): 단일 값·
// 비Atomic struct 통째·배열 통째·Map key 쓰기·지우기·참조(원형 노드 → 인스턴스 handle, 지운 노드
// → null)·SoftEntityId(파생 ID, 지운 Actor는 빈 값, struct 배열과 InstancedStruct 안까지)·명시 표지
// 지움·되돌린 뒤 빈 수집, setter ReadOnly 필드, 구조·spawn 단위 거부(아무것도 쓰지 않음),
// PropertyBag 필드의 수집·적용·되돌리기 왕복(리플렉션 B9n5).
namespace rocks::prefab_override_test::revert_file {

namespace {

// 시험 값이다.
constexpr int32 RevertArchetypeValue = 1;
constexpr int32 RevertInstanceValue = 40;
constexpr int32 RevertArchetypeX = 5;
constexpr int32 RevertInstanceX = 7;
constexpr int32 RevertInstanceY = 3;
constexpr int32 RevertFirstNumber = 1;
constexpr int32 RevertSecondNumber = 2;
constexpr int32 RevertInstanceNumber = 9;
constexpr uint32 RevertKeptKey = 2;
constexpr uint32 RevertAddedKey = 3;
constexpr int32 RevertArchetypeScore = 20;
constexpr int32 RevertInstanceScore = 25;
constexpr int32 RevertAddedScore = 30;
constexpr double RevertInstanceHeight = 250.0;
// 인스턴스가 SoftEntityId에 넣은 임의 값이다.
constexpr Guid RevertStrayEntity{0x52565445, 7};
// 묶음 서술 id와 값이다.
constexpr Guid RevertBagCountId{0x52564247, 1};
constexpr Guid RevertBagLabelId{0x52564247, 2};
constexpr Guid RevertBagNumbersId{0x52564247, 3};
constexpr Guid RevertBagEntityId{0x52564247, 4};
constexpr Guid RevertBagTargetId{0x52564247, 5};
constexpr Guid RevertBagExtraId{0x52564247, 6};
constexpr const char* RevertBagLabel = "authored label";
// 검증 hook struct를 담은 Component의 NodeGuid다.
constexpr Guid RevertRangeNode{0x52564e47, 1};

// archetype의 node 원형 노드 위치다(없으면 Fatal 대신 CHECK 실패 + 0).
usize IndexOf(const PrefabArchetype& archetype, const Guid& node) noexcept {
    const uint32 address = CollectScene::AddressOf(archetype, node);
    CHECK(address != 0);
    return address == 0 ? 0 : address - 1;
}

// nodes에서 handle의 위치다(없으면 CHECK 실패 + 0).
usize NodeIndex(Span<const ObjectHandle> nodes, ObjectHandle handle) noexcept {
    for (usize index = 0; index < nodes.Size(); ++index) {
        if (nodes[index] == handle) {
            return index;
        }
    }

    CHECK(false);
    return 0;
}

// 되돌리기 한 번의 입력 묶음이다.
struct Reverting {
    Result<void> Run(ObjectHandle node, Span<const PathStep> steps,
                     Span<const PathKey> keys = {}) noexcept {
        PrefabCollectInput input;
        input.instanceGuid = instance;
        input.nodes = nodes;
        failure = AssetDiagnostic{};
        return RevertPrefabOverride(*scene->prefabs, *archetype, input, node,
                                    PropertyPath{steps, keys}, explicitOverrides, &failure);
    }

    CollectScene* scene = nullptr;
    const PrefabArchetype* archetype = nullptr;
    Guid instance;
    Span<const ObjectHandle> nodes;
    PrefabExplicitOverrides* explicitOverrides = nullptr;
    AssetDiagnostic failure;
};

// 서술 하나를 목록 끝에 넣는다.
void PushBagDesc(Array<PropertyBagPropertyDesc>& descs, Allocator& allocator, Guid id,
                 StringView name, PropertyBagPropertyType type, TypeId typeId = TypeId{},
                 PropertyBagContainerType container = PropertyBagContainerType::None) noexcept {
    PropertyBagPropertyDesc desc(allocator);
    desc.id = id;
    desc.valueType = type;
    desc.valueTypeId = typeId;
    desc.container = container;
    REQUIRE(desc.name.TryAssign(name));
    REQUIRE(descs.TryPushBack(Move(desc)));
}

// 원형 묶음을 채운다: 수·문자열·배열과 pointer 노드를 가리키는 SoftEntityId·weak Object다.
void FillAuthoredBag(TypeRegistry& types, Allocator& allocator, PropertyBag& bag,
                     ObjectHandle pointer, Guid pointerNode) noexcept {
    Array<PropertyBagPropertyDesc> descs(allocator);
    PushBagDesc(descs, allocator, RevertBagCountId, "Count", PropertyBagPropertyType::Int32);
    PushBagDesc(descs, allocator, RevertBagLabelId, "Label", PropertyBagPropertyType::String);
    PushBagDesc(descs, allocator, RevertBagNumbersId, "Numbers", PropertyBagPropertyType::Int32,
                TypeId{}, PropertyBagContainerType::Array);
    PushBagDesc(descs, allocator, RevertBagEntityId, "Entity", PropertyBagPropertyType::Struct,
                GeneratedType<SoftEntityId>::Id());
    PushBagDesc(descs, allocator, RevertBagTargetId, "Target", PropertyBagPropertyType::Object,
                GeneratedType<Actor>::Id());
    REQUIRE(bag.AddProperties(types, allocator, descs.View()));
    REQUIRE(bag.SetInt64("Count", RevertArchetypeValue));
    REQUIRE(bag.SetString("Label", RevertBagLabel));
    auto numbers = bag.GetMutableArray("Numbers");
    REQUIRE(numbers);
    const int32 authored[] = {RevertFirstNumber, RevertSecondNumber};
    for (const int32 number : authored) {
        FieldValue value(allocator);
        value.kind = ValueKind::Int32;
        value.signedInteger = number;
        REQUIRE(numbers.Value().AddValue(value));
    }

    SoftEntityId entity(allocator);
    entity.entity = pointerNode;
    REQUIRE(bag.SetStruct("Entity", GeneratedType<SoftEntityId>::Id(), &entity));
    FieldValue target(allocator);
    target.kind = ValueKind::WeakObjectReference;
    target.reference = pointer;
    REQUIRE(bag.SetValue("Target", target));
}

// bag이 원형 묶음의 이 인스턴스 값인지 본다(SoftEntityId·Object는 이 인스턴스의 pointer).
void CheckAuthoredBag(Allocator& allocator, const PropertyBag& bag, ObjectHandle pointer,
                      Guid pointerEntity) noexcept {
    auto count = bag.GetInt64("Count");
    REQUIRE(count);
    CHECK(count.Value() == RevertArchetypeValue);
    auto label = bag.GetString("Label");
    REQUIRE(label);
    CHECK(label.Value() == StringView(RevertBagLabel));
    auto numbers = bag.GetArray("Numbers");
    REQUIRE(numbers);
    CHECK(numbers.Value().Num() == 2);
    auto entity = bag.GetStruct("Entity", GeneratedType<SoftEntityId>::Id());
    REQUIRE(entity);
    CHECK(static_cast<const SoftEntityId*>(entity.Value())->entity == pointerEntity);
    FieldValue target(allocator);
    REQUIRE(bag.GetValue("Target", target));
    CHECK(target.reference == pointer);
    CHECK(!bag.GetInt64("Extra"));
}

// node의 links 끝에 node를 가리키는 원소를 넣는다. held면 InstancedStruct 안에서도 가리킨다.
void AddLink(World& world, ObjectHandle actor, int32 weight, Guid node, bool held) noexcept {
    REQUIRE(world.With<world_fixture::PrefabLinksActor>(
        actor, [&](world_fixture::PrefabLinksActor& value) noexcept {
            Allocator& storage = world.Objects().ObjectAllocator();
            world_fixture::PrefabOverrideLink link(storage);
            link.weight = weight;
            link.target.entity = node;
            if (held) {
                REQUIRE(link.payload.Emplace<SoftEntityId>(world.Objects().Types(), storage));
                link.payload.Get<SoftEntityId>()->entity = node;
            }

            REQUIRE(value.links.TryPushBack(Move(link)));
        }));
}

} // namespace

// 원형 값으로 되돌린다: 단일 값·비Atomic struct 통째·배열 통째·Map key 쓰기·지우기(이미 없으면
// 성공)·참조(원형 노드 → 이 인스턴스 handle)·SoftEntityId(파생 ID). 되돌린 단위의 명시 표지를
// 지우고, 모두 되돌린 인스턴스는 빈 집합으로 수집된다.
TEST(PrefabOverride_RevertRestoresArchetypeValue) {
    CollectScene scene(101);
    REQUIRE(scene.ready);
    const ObjectHandle pointer = scene.Author<world_fixture::SaveActor>();
    const ObjectHandle holder = scene.Author<world_fixture::PrefabOverrideActor>();
    const Guid holderNode = scene.NodeOf(holder);
    const Guid pointerNode = scene.NodeOf(pointer);
    REQUIRE(scene.source->With<world_fixture::SaveActor>(
        pointer,
        [&](world_fixture::SaveActor& value) noexcept { value.target.entity = holderNode; }));
    REQUIRE(scene.source->With<world_fixture::PrefabOverrideActor>(
        holder, [&](world_fixture::PrefabOverrideActor& value) noexcept {
            value.value = RevertArchetypeValue;
            value.point.x = RevertArchetypeX;
            if (!value.numbers.TryPushBack(RevertFirstNumber) ||
                !value.numbers.TryPushBack(RevertSecondNumber) ||
                !value.scores.InsertOrAssign(RevertKeptKey, RevertArchetypeScore)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            return scene.source->Objects().SetReference(scene.source->Access(), holder,
                                                        value.partner, pointer);
        }));
    const ObjectHandle roots[] = {pointer, holder};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    const usize holderIndex = IndexOf(*archetype, holderNode);
    const usize pointerIndex = IndexOf(*archetype, pointerNode);
    const ObjectHandle holderInstance = nodes[holderIndex];
    const ObjectHandle pointerInstance = nodes[pointerIndex];

    // 인스턴스를 고친다(모든 단위 — partner는 자기 자신으로).
    REQUIRE(scene.target->With<world_fixture::PrefabOverrideActor>(
        holderInstance, [&](world_fixture::PrefabOverrideActor& value) noexcept {
            value.value = RevertInstanceValue;
            value.point.x = RevertInstanceX;
            value.point.y = RevertInstanceY;
            value.numbers.Clear();
            if (!value.numbers.TryPushBack(RevertInstanceNumber) ||
                !value.scores.InsertOrAssign(RevertKeptKey, RevertInstanceScore) ||
                !value.scores.InsertOrAssign(RevertAddedKey, RevertAddedScore)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            return scene.target->Objects().SetReference(scene.target->Access(), holderInstance,
                                                        value.partner, holderInstance);
        }));
    REQUIRE(scene.target->With<world_fixture::SaveActor>(
        pointerInstance,
        [](world_fixture::SaveActor& value) noexcept { value.target.entity = RevertStrayEntity; }));

    // 편집기가 기억한 명시 표지다(value·point 단위, scores key 3).
    auto lease = scene.types.Acquire(GeneratedType<world_fixture::PrefabOverrideActor>::Id());
    REQUIRE(lease);
    const Guid holderGuid = archetype->NodeInfo()[holderIndex].node;
    const PathStep valueSteps[] = {{FieldOf<world_fixture::PrefabOverrideActor>("value")}};
    const PathStep pointSteps[] = {{FieldOf<world_fixture::PrefabOverrideActor>("point")}};
    const Guid scoresField = FieldOf<world_fixture::PrefabOverrideActor>("scores");
    const Array<uint8> keptWire = U32Key(scene.allocator, RevertKeptKey);
    const Array<uint8> addedWire = U32Key(scene.allocator, RevertAddedKey);
    const PathKey keptKey{ValueKind::UInt32, keptWire.View()};
    const PathKey addedKey{ValueKind::UInt32, addedWire.View()};
    PrefabExplicitOverrides explicitOverrides(scene.allocator);
    REQUIRE(explicitOverrides.Add(PrefabNodeRef(holderGuid), lease.Value(), valueSteps));
    REQUIRE(explicitOverrides.Add(PrefabNodeRef(holderGuid), lease.Value(), pointSteps));
    REQUIRE(
        explicitOverrides.AddKey(PrefabNodeRef(holderGuid), lease.Value(), scoresField, addedKey));

    Reverting revert;
    revert.scene = &scene;
    revert.archetype = archetype.Get();
    revert.instance = spawned.Value().instanceGuid;
    revert.nodes = nodes.View();
    revert.explicitOverrides = &explicitOverrides;

    // 단일 값: 그 단위의 명시 표지만 지운다(point의 x·y 단위가 남는다).
    REQUIRE(revert.Run(holderInstance, valueSteps));
    const OverrideSet* units = explicitOverrides.Units(PrefabNodeRef(holderGuid));
    REQUIRE(units != nullptr);
    CHECK(units->Count() == 2);
    // 비Atomic struct 통째(x·y 단위 모두).
    REQUIRE(revert.Run(holderInstance, pointSteps));
    CHECK(explicitOverrides.Units(PrefabNodeRef(holderGuid)) == nullptr);
    // 배열 통째.
    const PathStep numbersSteps[] = {{FieldOf<world_fixture::PrefabOverrideActor>("numbers")}};
    REQUIRE(revert.Run(holderInstance, numbersSteps));
    // Map key: 원형에 없는 key 3은 지우고(다시 불러도 성공), key 2는 원형 값으로 쓴다.
    const PathStep keySteps[] = {{scoresField, 0, PathSelector::Key}};
    REQUIRE(revert.Run(holderInstance, keySteps, Span<const PathKey>(&addedKey, 1)));
    CHECK(explicitOverrides.Keys(PrefabNodeRef(holderGuid)).IsEmpty());
    REQUIRE(revert.Run(holderInstance, keySteps, Span<const PathKey>(&addedKey, 1)));
    REQUIRE(revert.Run(holderInstance, keySteps, Span<const PathKey>(&keptKey, 1)));
    // 참조: 원형 번호 → 이 인스턴스의 pointer handle.
    const PathStep partnerSteps[] = {{FieldOf<world_fixture::PrefabOverrideActor>("partner")}};
    REQUIRE(revert.Run(holderInstance, partnerSteps));
    // SoftEntityId: 원형 NodeGuid → 이 인스턴스의 파생 ID.
    const PathStep targetSteps[] = {{FieldOf<world_fixture::SaveActor>("target")}};
    REQUIRE(revert.Run(pointerInstance, targetSteps));

    auto restored = scene.target->With<world_fixture::PrefabOverrideActor>(
        holderInstance, [&](world_fixture::PrefabOverrideActor& value) noexcept {
            const int32* kept = value.scores.Find(RevertKeptKey);
            return value.value == RevertArchetypeValue && value.point.x == RevertArchetypeX &&
                   value.point.y == 0 && value.numbers.Size() == 2 &&
                   value.numbers[0] == RevertFirstNumber &&
                   value.numbers[1] == RevertSecondNumber && value.scores.Count() == 1 &&
                   kept != nullptr && *kept == RevertArchetypeScore &&
                   value.partner.Handle() == pointerInstance;
        });
    CHECK(restored && restored.Value());
    auto entity = scene.target->With<world_fixture::SaveActor>(
        pointerInstance,
        [](world_fixture::SaveActor& value) noexcept { return value.target.entity; });
    REQUIRE(entity);
    CHECK(entity.Value() == DerivePrefabEntityId(spawned.Value().instanceGuid, holderNode));
    CHECK(revert.failure.code == AssetDiagnosticCode::None);

    // 모두 되돌린 인스턴스는 빈 집합이다.
    PrefabOverrideSet set(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), set));
    ExpectEmpty(set, *archetype);
    CHECK(scene.issues.IsEmpty());
}

// 원형 참조가 지운 노드를 가리키면 null로, SoftEntityId가 지운 Actor를 가리키면 빈 값으로
// 되돌린다(spawn이 지운 노드 참조를 두는 것과 같다).
TEST(PrefabOverride_RevertReferenceToRemovedNodeIsNull) {
    CollectScene scene(102);
    REQUIRE(scene.ready);
    const ObjectHandle doomed = scene.Author<world_fixture::PrefabOverrideActor>();
    const ObjectHandle holder = scene.Author<world_fixture::PrefabOverrideActor>();
    const ObjectHandle lost = scene.Author<world_fixture::SaveActor>();
    const Guid doomedNode = scene.NodeOf(doomed);
    REQUIRE(scene.source->With<world_fixture::SaveActor>(
        lost, [&](world_fixture::SaveActor& value) noexcept { value.target.entity = doomedNode; }));
    REQUIRE(scene.source->With<world_fixture::PrefabOverrideActor>(
        holder, [&](world_fixture::PrefabOverrideActor& value) noexcept {
            return scene.source->Objects().SetReference(scene.source->Access(), holder,
                                                        value.partner, doomed);
        }));
    const ObjectHandle roots[] = {doomed, holder, lost};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    const ObjectHandle holderInstance = nodes[IndexOf(*archetype, scene.NodeOf(holder))];
    const ObjectHandle lostInstance = nodes[IndexOf(*archetype, scene.NodeOf(lost))];
    const ObjectHandle doomedInstance = nodes[IndexOf(*archetype, doomedNode)];
    REQUIRE(scene.target->With<world_fixture::PrefabOverrideActor>(
        holderInstance, [&](world_fixture::PrefabOverrideActor& value) noexcept {
            return scene.target->Objects().SetReference(scene.target->Access(), holderInstance,
                                                        value.partner, holderInstance);
        }));
    REQUIRE(scene.target->With<world_fixture::SaveActor>(
        lostInstance,
        [](world_fixture::SaveActor& value) noexcept { value.target.entity = RevertStrayEntity; }));
    // 같은 프레임 파괴 요청(정리 전)도 지운 노드다(수집과 같은 판정).
    REQUIRE(scene.target->DestroyActor(doomedInstance));

    Reverting revert;
    revert.scene = &scene;
    revert.archetype = archetype.Get();
    revert.instance = spawned.Value().instanceGuid;
    revert.nodes = nodes.View();
    const PathStep partnerSteps[] = {{FieldOf<world_fixture::PrefabOverrideActor>("partner")}};
    REQUIRE(revert.Run(holderInstance, partnerSteps));
    const PathStep targetSteps[] = {{FieldOf<world_fixture::SaveActor>("target")}};
    REQUIRE(revert.Run(lostInstance, targetSteps));
    auto partner = scene.target->With<world_fixture::PrefabOverrideActor>(
        holderInstance,
        [](world_fixture::PrefabOverrideActor& value) noexcept { return value.partner.Handle(); });
    REQUIRE(partner);
    CHECK(partner.Value().IsNull());
    auto entity = scene.target->With<world_fixture::SaveActor>(
        lostInstance, [](world_fixture::SaveActor& value) noexcept { return value.target.entity; });
    REQUIRE(entity);
    CHECK(entity.Value() == Guid{});
    // 지운 노드 자체는 되돌리지 않는다(되살리기는 PF5).
    auto stale = revert.Run(doomedInstance, partnerSteps);
    REQUIRE(!stale);
    CHECK(stale.Error() == ErrorCode::StaleHandle);
    // 수집은 지운 노드를 가리키는 원형 값(참조 번호·NodeGuid)과 null·빈 값을 같다고 본다(PF5
    // 14.3절) — 삭제만 남는다.
    PrefabOverrideSet set(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), set));
    CHECK(set.removed.Size() == 1);
    CHECK(set.values.IsEmpty());
}

// PropertyBag 필드(리플렉션 B9n5)의 왕복: 인스턴스가 서술과 값을 바꾼 묶음은 필드 하나로 수집되고,
// 그 집합으로 spawn한 다른 인스턴스는 바꾼 묶음을 받는다. 두 인스턴스 모두 되돌리면 원형의 서술과
// 값(배열, 파생 Entity, 이 인스턴스의 노드 handle)이고 빈 집합으로 수집된다.
TEST(PrefabOverride_PropertyBagRoundTrip) {
    using world_fixture::PrefabSoftActor;
    CollectScene scene(109);
    REQUIRE(scene.ready);
    const ObjectHandle pointer = scene.Author<world_fixture::SaveActor>();
    const ObjectHandle holder = scene.Author<PrefabSoftActor>();
    const Guid pointerNode = scene.NodeOf(pointer);
    const Guid holderNode = scene.NodeOf(holder);
    REQUIRE(scene.source->With<PrefabSoftActor>(holder, [&](PrefabSoftActor& value) noexcept {
        // Required 필드가 비면 원형 본문 저장이 거부된다.
        REQUIRE(value.required.TryAssign(CollectAsset, ""));
        FillAuthoredBag(scene.types, scene.source->Objects().ObjectAllocator(), value.lazyBag,
                        pointer, pointerNode);
    }));
    const ObjectHandle roots[] = {pointer, holder};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    const usize holderIndex = IndexOf(*archetype, holderNode);
    const usize pointerIndex = IndexOf(*archetype, pointerNode);
    const auto checkAuthored = [&](const PrefabSpawnResult& instance,
                                   Span<const ObjectHandle> handles) noexcept {
        REQUIRE(scene.target->With<PrefabSoftActor>(
            handles[holderIndex], [&](PrefabSoftActor& value) noexcept {
                CheckAuthoredBag(scene.allocator, value.lazyBag, handles[pointerIndex],
                                 DerivePrefabEntityId(instance.instanceGuid, pointerNode));
            }));
        PrefabOverrideSet none(scene.allocator);
        REQUIRE(scene.Collect(*archetype, instance, handles, none));
        ExpectEmpty(none, *archetype);
    };
    checkAuthored(spawned.Value(), nodes.View());

    // 인스턴스가 서술을 바꾼다(Count 값, Extra 더하기, 나머지 지우기).
    REQUIRE(scene.target->With<PrefabSoftActor>(
        nodes[holderIndex], [&](PrefabSoftActor& value) noexcept {
            Allocator& storage = scene.target->Objects().ObjectAllocator();
            Array<PropertyBagPropertyDesc> descs(scene.allocator);
            PushBagDesc(descs, scene.allocator, RevertBagCountId, "Count",
                        PropertyBagPropertyType::Int32);
            PushBagDesc(descs, scene.allocator, RevertBagExtraId, "Extra",
                        PropertyBagPropertyType::Int32);
            value.lazyBag.Reset();
            REQUIRE(value.lazyBag.AddProperties(scene.types, storage, descs.View()));
            REQUIRE(value.lazyBag.SetInt64("Count", RevertInstanceValue));
            REQUIRE(value.lazyBag.SetInt64("Extra", RevertInstanceNumber));
        }));
    PrefabOverrideSet set(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), set));
    REQUIRE(set.values.Size() == 1);
    CHECK(set.keys.IsEmpty() && set.added.IsEmpty() && set.removed.IsEmpty());
    const PathStep bagSteps[] = {{FieldOf<PrefabSoftActor>("lazyBag")}};
    const Guid bagPath[] = {bagSteps[0].fieldId};
    CHECK(SameGuids(set.values[0].path, bagPath));

    // 수집한 집합을 다른 인스턴스에 적용한다.
    Array<ObjectHandle> otherNodes(scene.allocator);
    auto other = scene.Spawn(archetype, otherNodes, &set);
    REQUIRE(other);
    CHECK(scene.spawnIssues.IsEmpty());
    REQUIRE(scene.target->With<PrefabSoftActor>(otherNodes[holderIndex],
                                                [&](PrefabSoftActor& value) noexcept {
                                                    auto count = value.lazyBag.GetInt64("Count");
                                                    auto extra = value.lazyBag.GetInt64("Extra");
                                                    REQUIRE(count && extra);
                                                    CHECK(count.Value() == RevertInstanceValue);
                                                    CHECK(extra.Value() == RevertInstanceNumber);
                                                    CHECK(!value.lazyBag.GetString("Label"));
                                                }));

    // 두 인스턴스를 되돌린다.
    const auto revertBag = [&](const PrefabSpawnResult& instance,
                               Span<const ObjectHandle> handles) noexcept {
        Reverting revert;
        revert.scene = &scene;
        revert.archetype = archetype.Get();
        revert.instance = instance.instanceGuid;
        revert.nodes = handles;
        REQUIRE(revert.Run(handles[holderIndex], bagSteps));
        CHECK(revert.failure.code == AssetDiagnosticCode::None);
        checkAuthored(instance, handles);
    };
    revertBag(spawned.Value(), nodes.View());
    revertBag(other.Value(), otherNodes.View());
    CHECK(scene.issues.IsEmpty());
}

// 두 멤버를 함께 검증하는 struct(low ≤ high)를 통째로 되돌린다(리플렉션 B9n6 — 전에는 low를 먼저
// 쓴 {5,2}가 거부돼 되돌리지 못했다). 멤버 하나만 되돌려 결과가 규칙을 어기면 거부하고 값은
// 그대로다.
TEST(PrefabOverride_RevertValidatedStruct) {
    using world_fixture::PrefabRange;
    using world_fixture::PrefabRangeComponent;
    CollectScene scene(110);
    REQUIRE(scene.ready);
    const ObjectHandle owner = scene.Author<world_fixture::SaveActor>();
    auto authored = scene.source->AddComponent<PrefabRangeComponent>(owner);
    REQUIRE(authored);
    const auto setRange = [](World& world, ObjectHandle component, int32 low, int32 high) noexcept {
        REQUIRE(
            world.With<PrefabRangeComponent>(component, [&](PrefabRangeComponent& value) noexcept {
                value.range.low = low;
                value.range.high = high;
            }));
    };
    setRange(*scene.source, authored.Value(), 5, 10);
    const GuidTable guids{{authored.Value(), {}}, {RevertRangeNode, {}}};
    const ObjectHandle roots[] = {owner};
    auto archetype = scene.Make(roots, guids.Guids());
    REQUIRE(archetype);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    const ObjectHandle component = nodes[IndexOf(*archetype, RevertRangeNode)];
    const auto expect = [&](int32 low, int32 high) noexcept {
        REQUIRE(scene.target->With<PrefabRangeComponent>(
            component, [&](PrefabRangeComponent& value) noexcept {
                CHECK(value.range.low == low && value.range.high == high);
            }));
    };
    setRange(*scene.target, component, 1, 2);
    Reverting revert;
    revert.scene = &scene;
    revert.archetype = archetype.Get();
    revert.instance = spawned.Value().instanceGuid;
    revert.nodes = nodes.View();
    const Guid rangeField = FieldOf<PrefabRangeComponent>("range");
    const PathStep lowSteps[] = {{rangeField}, {FieldOf<PrefabRange>("low")}};
    auto rejected = revert.Run(component, lowSteps);
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
    expect(1, 2);
    const PathStep rangeSteps[] = {{rangeField}};
    REQUIRE(revert.Run(component, rangeSteps));
    expect(5, 10);
    PrefabOverrideSet set(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), set));
    ExpectEmpty(set, *archetype);
}

// setter 있는 ReadOnly 필드(Component enabled)는 setter로 되돌린다.
TEST(PrefabOverride_RevertSetterReadOnlyField) {
    CollectScene scene(103);
    REQUIRE(scene.ready);
    const ObjectHandle owner = scene.Author<world_fixture::SubobjectActor>();
    const ObjectHandle roots[] = {owner};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    const ObjectHandle root = scene.RootOf(*scene.target, nodes[0]);
    REQUIRE(!root.IsNull());
    REQUIRE(scene.target->With<Component>(
        root, [](Component& value) noexcept { return value.SetEnabled(false); }));
    Reverting revert;
    revert.scene = &scene;
    revert.archetype = archetype.Get();
    revert.instance = spawned.Value().instanceGuid;
    revert.nodes = nodes.View();
    const PathStep enabledSteps[] = {{FieldOf<Component>("enabled")}};
    REQUIRE(revert.Run(root, enabledSteps));
    auto enabled = scene.target->With<Component>(
        root, [](Component& value) noexcept { return value.IsEnabled(); });
    REQUIRE(enabled);
    CHECK(enabled.Value());
    (void)NodeIndex(nodes.View(), root);
    // setter 필드의 비Atomic struct 통째(멤버 단위 둘)는 계획 하나로 setter를 한 번 부른다.
    const reflection_text::TextAssignment edits[] = {
        {reflection_text::AssignmentKind::Set, "tickSettings.priority", "3", 0},
        {reflection_text::AssignmentKind::Set, "tickSettings.lateTick", "true", 1}};
    REQUIRE(ApplyText(*scene.target, root, edits, scene.allocator));
    const PathStep tickSteps[] = {{FieldOf<Component>("tickSettings")}};
    REQUIRE(revert.Run(root, tickSteps));
    auto settings = scene.target->With<Component>(root, [](Component& value) noexcept {
        return value.GetTickSettings().priority == 0 && !value.GetTickSettings().lateTick;
    });
    REQUIRE(settings);
    CHECK(settings.Value());
    PrefabOverrideSet set(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), set));
    ExpectEmpty(set, *archetype);
}

// 구조·spawn 단위와 잘못된 입력은 거부하고 아무것도 쓰지 않는다: 최상위 root의
// relativeTransform·attachParent(Unsupported·PrefabOverridePathInvalid), setter 없는 ReadOnly
// (rootComponent — Unsupported), Actor entityGuid·소유 목록·복제 제외 필드(InvalidArgument),
// 원소 단계·key 단위 필드가 아닌 key 단계, nodes 밖 handle, 다른 Editor 아닌 입력 길이.
TEST(PrefabOverride_RevertStructureFieldUnsupported) {
    CollectScene scene(104);
    REQUIRE(scene.ready);
    const ObjectHandle owner = scene.Author<world_fixture::SubobjectActor>();
    const ObjectHandle cached = scene.Author<world_fixture::PrefabOverrideActor>();
    const ObjectHandle roots[] = {owner, cached};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    const ObjectHandle ownerInstance = nodes[IndexOf(*archetype, scene.NodeOf(owner))];
    const ObjectHandle cachedInstance = nodes[IndexOf(*archetype, scene.NodeOf(cached))];
    const ObjectHandle root = scene.RootOf(*scene.target, ownerInstance);
    REQUIRE(!root.IsNull());
    (void)NodeIndex(nodes.View(), root);
    REQUIRE(scene.target->With<SceneComponent>(root, [](SceneComponent& value) noexcept {
        return value.SetRelativeLocation(Vec3d(0.0, 0.0, RevertInstanceHeight));
    }));
    Reverting revert;
    revert.scene = &scene;
    revert.archetype = archetype.Get();
    revert.instance = spawned.Value().instanceGuid;
    revert.nodes = nodes.View();

    // 최상위 root 배치.
    const PathStep transformSteps[] = {{FieldOf<SceneComponent>("relativeTransform")}};
    const PathStep parentSteps[] = {{FieldOf<SceneComponent>("attachParent")}};
    const Span<const PathStep> placement[] = {Span<const PathStep>(transformSteps),
                                              Span<const PathStep>(parentSteps)};
    for (const Span<const PathStep>& steps : placement) {
        auto rejected = revert.Run(root, steps);
        REQUIRE(!rejected);
        CHECK(rejected.Error() == ErrorCode::Unsupported);
        CHECK(revert.failure.code == AssetDiagnosticCode::PrefabOverridePathInvalid);
        CHECK(revert.failure.error == ErrorCode::Unsupported);
        CHECK(revert.failure.asset == CollectAsset);
    }

    // 구조 필드(setter 없는 ReadOnly).
    const PathStep rootSteps[] = {{FieldOf<Actor>("rootComponent")}};
    auto structure = revert.Run(ownerInstance, rootSteps);
    REQUIRE(!structure);
    CHECK(structure.Error() == ErrorCode::Unsupported);
    CHECK(revert.failure.code == AssetDiagnosticCode::PrefabOverridePathInvalid);

    // spawn이 정하는 단위·override 단위가 아닌 필드.
    const PathStep entitySteps[] = {{FieldOf<Actor>("entityGuid")}};
    const PathStep listSteps[] = {
        {GeneratedType<world_fixture::PrefabOverrideActor>::Schema().subobjectListField}};
    const PathStep cachedSteps[] = {{FieldOf<world_fixture::PrefabOverrideActor>("cached")}};
    const Span<const PathStep> spawnUnits[] = {Span<const PathStep>(entitySteps),
                                               Span<const PathStep>(listSteps),
                                               Span<const PathStep>(cachedSteps)};
    for (const Span<const PathStep>& steps : spawnUnits) {
        auto rejected = revert.Run(cachedInstance, steps);
        REQUIRE(!rejected);
        CHECK(rejected.Error() == ErrorCode::InvalidArgument);
    }

    // 원소 단계·key 단위가 아닌 필드의 key 단계·keys 수 불일치.
    const PathStep elementSteps[] = {
        {FieldOf<world_fixture::PrefabOverrideActor>("numbers"), 0, PathSelector::Index}};
    const PathStep byKeySteps[] = {
        {FieldOf<world_fixture::PrefabOverrideActor>("byKey"), 0, PathSelector::Key}};
    const Array<uint8> wire = U32Key(scene.allocator, RevertKeptKey);
    const PathKey key{ValueKind::UInt32, wire.View()};
    auto element = revert.Run(cachedInstance, elementSteps);
    REQUIRE(!element);
    CHECK(element.Error() == ErrorCode::InvalidArgument);
    auto byKey = revert.Run(cachedInstance, byKeySteps, Span<const PathKey>(&key, 1));
    REQUIRE(!byKey);
    CHECK(byKey.Error() == ErrorCode::InvalidArgument);
    const PathStep valueSteps[] = {{FieldOf<world_fixture::PrefabOverrideActor>("value")}};
    auto extraKey = revert.Run(cachedInstance, valueSteps, Span<const PathKey>(&key, 1));
    REQUIRE(!extraKey);
    CHECK(extraKey.Error() == ErrorCode::InvalidArgument);

    // 인스턴스 밖 handle·nodes 길이 불일치.
    const ObjectHandle outside = scene.Outside<world_fixture::PrefabOverrideActor>();
    auto foreign = revert.Run(outside, valueSteps);
    REQUIRE(!foreign);
    CHECK(foreign.Error() == ErrorCode::InvalidArgument);
    revert.nodes = nodes.View().Left(nodes.Size() - 1);
    auto shorter = revert.Run(cachedInstance, valueSteps);
    REQUIRE(!shorter);
    CHECK(shorter.Error() == ErrorCode::InvalidArgument);

    // 거부된 되돌리기는 아무것도 쓰지 않았다.
    auto height = scene.target->With<SceneComponent>(root, [](SceneComponent& value) noexcept {
        return value.RelativeTransform().translation.z;
    });
    REQUIRE(height);
    CHECK(height.Value() == RevertInstanceHeight);
}

// Name key는 컨테이너 동등 규칙(대소문자 무시)으로 찾고 원형 key 텍스트로 되돌린다: 인스턴스가
// Gold를 gold로 바꿨으면 GOLD 되돌리기가 gold를 지우고 Gold를 원형 값으로 넣는다. 같은 규칙의 명시
// key도 지운다. 되돌린 뒤 수집은 비어 있다.
TEST(PrefabOverride_RevertNameKeyCaseVariant) {
    CollectScene scene(105);
    REQUIRE(scene.ready);
    const ObjectHandle actor = scene.Author<world_fixture::PrefabOverrideActor>();
    const reflection_text::TextAssignment authored[] = {
        {reflection_text::AssignmentKind::Set, "nameScores[Gold]", "1", 0}};
    REQUIRE(ApplyText(*scene.source, actor, authored, scene.allocator));
    const ObjectHandle roots[] = {actor};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    const Guid actorGuid = archetype->NodeInfo()[0].node;
    PrefabExplicitOverrides explicitOverrides(scene.allocator);
    // 같은 key(대소문자 무시)의 지우기·넣기는 대입 묶음 하나에 둘 수 없다 — 호출 둘로 나눈다.
    const reflection_text::TextAssignment erased[] = {
        {reflection_text::AssignmentKind::Erase, "nameScores[Gold]", "", 0}};
    REQUIRE(
        ApplyText(*scene.target, nodes[0], erased, scene.allocator, &explicitOverrides, actorGuid));
    const reflection_text::TextAssignment lowered[] = {
        {reflection_text::AssignmentKind::Set, "nameScores[gold]", "2", 0}};
    REQUIRE(ApplyText(*scene.target, nodes[0], lowered, scene.allocator, &explicitOverrides,
                      actorGuid));
    CHECK(!explicitOverrides.Keys(PrefabNodeRef(actorGuid)).IsEmpty());
    PathKeyValue upper;
    upper.kind = ValueKind::Name;
    upper.text = "GOLD";
    Array<uint8> upperWire(scene.allocator);
    REQUIRE(AppendPathKey(upper, upperWire));
    const PathKey key{ValueKind::Name, upperWire.View()};
    Reverting revert;
    revert.scene = &scene;
    revert.archetype = archetype.Get();
    revert.instance = spawned.Value().instanceGuid;
    revert.nodes = nodes.View();
    revert.explicitOverrides = &explicitOverrides;
    const PathStep keySteps[] = {
        {FieldOf<world_fixture::PrefabOverrideActor>("nameScores"), 0, PathSelector::Key}};
    REQUIRE(revert.Run(nodes[0], keySteps, Span<const PathKey>(&key, 1)));
    CHECK(explicitOverrides.Keys(PrefabNodeRef(actorGuid)).IsEmpty());
    auto count = scene.target->With<world_fixture::PrefabOverrideActor>(
        nodes[0], [](world_fixture::PrefabOverrideActor& value) noexcept {
            return value.nameScores.Count();
        });
    REQUIRE(count);
    CHECK(count.Value() == 1);
    PrefabOverrideSet set(scene.allocator);
    REQUIRE(
        scene.Collect(*archetype, spawned.Value(), nodes.View(), set, nullptr, &explicitOverrides));
    ExpectEmpty(set, *archetype);
}

// 컨테이너 통째(Set·key 단위 Map)·Optional(set → 원형 unset, unset → 원형 set)을 되돌리고, key 단위
// 필드 통째 되돌리기는 그 필드의 명시 key를 모두 지운다. 되돌린 뒤 수집은 비어 있다.
TEST(PrefabOverride_RevertContainersAndOptional) {
    CollectScene scene(106);
    REQUIRE(scene.ready);
    const ObjectHandle limited = scene.Author<world_fixture::PrefabOverrideActor>();
    const ObjectHandle open = scene.Author<world_fixture::PrefabOverrideActor>();
    REQUIRE(scene.source->With<world_fixture::PrefabOverrideActor>(
        limited, [](world_fixture::PrefabOverrideActor& value) noexcept {
            value.limit = Optional<int32>(RevertArchetypeValue);
            if (!value.markers.Add(RevertKeptKey) ||
                !value.scores.InsertOrAssign(RevertKeptKey, RevertArchetypeScore)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            return Result<void>::Success();
        }));
    const ObjectHandle roots[] = {limited, open};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    const usize limitedIndex = IndexOf(*archetype, scene.NodeOf(limited));
    const usize openIndex = IndexOf(*archetype, scene.NodeOf(open));
    const ObjectHandle limitedInstance = nodes[limitedIndex];
    const ObjectHandle openInstance = nodes[openIndex];
    REQUIRE(scene.target->With<world_fixture::PrefabOverrideActor>(
        limitedInstance, [](world_fixture::PrefabOverrideActor& value) noexcept {
            value.limit.Reset();
            if (!value.markers.Add(RevertAddedKey) ||
                !value.scores.InsertOrAssign(RevertKeptKey, RevertInstanceScore) ||
                !value.scores.InsertOrAssign(RevertAddedKey, RevertAddedScore)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            return Result<void>::Success();
        }));
    REQUIRE(scene.target->With<world_fixture::PrefabOverrideActor>(
        openInstance, [](world_fixture::PrefabOverrideActor& value) noexcept {
            value.limit = Optional<int32>(RevertInstanceValue);
        }));
    auto lease = scene.types.Acquire(GeneratedType<world_fixture::PrefabOverrideActor>::Id());
    REQUIRE(lease);
    const Guid limitedGuid = archetype->NodeInfo()[limitedIndex].node;
    const Guid scoresField = FieldOf<world_fixture::PrefabOverrideActor>("scores");
    const Array<uint8> keptWire = U32Key(scene.allocator, RevertKeptKey);
    const Array<uint8> addedWire = U32Key(scene.allocator, RevertAddedKey);
    PrefabExplicitOverrides explicitOverrides(scene.allocator);
    REQUIRE(explicitOverrides.AddKey(PrefabNodeRef(limitedGuid), lease.Value(), scoresField,
                                     PathKey{ValueKind::UInt32, keptWire.View()}));
    REQUIRE(explicitOverrides.AddKey(PrefabNodeRef(limitedGuid), lease.Value(), scoresField,
                                     PathKey{ValueKind::UInt32, addedWire.View()}));
    Reverting revert;
    revert.scene = &scene;
    revert.archetype = archetype.Get();
    revert.instance = spawned.Value().instanceGuid;
    revert.nodes = nodes.View();
    revert.explicitOverrides = &explicitOverrides;
    const PathStep markersSteps[] = {{FieldOf<world_fixture::PrefabOverrideActor>("markers")}};
    const PathStep scoresSteps[] = {{scoresField}};
    const PathStep limitSteps[] = {{FieldOf<world_fixture::PrefabOverrideActor>("limit")}};
    REQUIRE(revert.Run(limitedInstance, markersSteps));
    REQUIRE(revert.Run(limitedInstance, scoresSteps));
    CHECK(explicitOverrides.Keys(PrefabNodeRef(limitedGuid)).IsEmpty());
    REQUIRE(revert.Run(limitedInstance, limitSteps));
    REQUIRE(revert.Run(openInstance, limitSteps));
    auto restored = scene.target->With<world_fixture::PrefabOverrideActor>(
        limitedInstance, [](world_fixture::PrefabOverrideActor& value) noexcept {
            const int32* kept = value.scores.Find(RevertKeptKey);
            return value.limit.HasValue() && value.limit.Value() == RevertArchetypeValue &&
                   value.markers.Count() == 1 && value.markers.Contains(RevertKeptKey) &&
                   value.scores.Count() == 1 && kept != nullptr && *kept == RevertArchetypeScore;
        });
    CHECK(restored && restored.Value());
    auto unset = scene.target->With<world_fixture::PrefabOverrideActor>(
        openInstance,
        [](world_fixture::PrefabOverrideActor& value) noexcept { return !value.limit.HasValue(); });
    CHECK(unset && unset.Value());
    PrefabOverrideSet set(scene.allocator);
    REQUIRE(
        scene.Collect(*archetype, spawned.Value(), nodes.View(), set, nullptr, &explicitOverrides));
    ExpectEmpty(set, *archetype);
}

// struct 원소 배열 통째(Docs/Design/WholeValueRevert.ko.md 3.8절): 원형의 원소 수와 값으로
// 돌아가고, 원소와 그 InstancedStruct 안의 SoftEntityId가 이 인스턴스의 파생 ID가 된다. 지운
// Actor를 가리키면 비고, 원형 밖의 Entity는 그대로다. 되돌린 뒤 수집에는 지운 노드만 남는다.
TEST(PrefabOverride_RevertStructArray) {
    using world_fixture::PrefabLinksActor;
    CollectScene scene(107);
    REQUIRE(scene.ready);
    const ObjectHandle pointer = scene.Author<world_fixture::SaveActor>();
    const ObjectHandle doomed = scene.Author<world_fixture::SaveActor>();
    const ObjectHandle holder = scene.Author<PrefabLinksActor>();
    const Guid pointerNode = scene.NodeOf(pointer);
    const Guid doomedNode = scene.NodeOf(doomed);
    AddLink(*scene.source, holder, RevertArchetypeValue, pointerNode, true);
    AddLink(*scene.source, holder, RevertArchetypeX, doomedNode, true);
    AddLink(*scene.source, holder, RevertArchetypeScore, RevertStrayEntity, false);
    const ObjectHandle roots[] = {pointer, doomed, holder};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    const ObjectHandle holderInstance = nodes[IndexOf(*archetype, scene.NodeOf(holder))];
    REQUIRE(scene.target->With<PrefabLinksActor>(
        holderInstance, [](PrefabLinksActor& value) noexcept { value.links.Clear(); }));
    AddLink(*scene.target, holderInstance, RevertInstanceValue, RevertStrayEntity, true);
    REQUIRE(scene.target->DestroyActor(nodes[IndexOf(*archetype, doomedNode)]));
    {
        PrefabOverrideSet set(scene.allocator);
        REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), set));
        CHECK(set.values.Size() == 1);
    }

    Reverting revert;
    revert.scene = &scene;
    revert.archetype = archetype.Get();
    revert.instance = spawned.Value().instanceGuid;
    revert.nodes = nodes.View();
    const PathStep linksSteps[] = {{FieldOf<PrefabLinksActor>("links")}};
    REQUIRE(revert.Run(holderInstance, linksSteps));
    CHECK(revert.failure.code == AssetDiagnosticCode::None);

    const Guid derived = DerivePrefabEntityId(spawned.Value().instanceGuid, pointerNode);
    REQUIRE(
        scene.target->With<PrefabLinksActor>(holderInstance, [&](PrefabLinksActor& value) noexcept {
            REQUIRE(value.links.Size() == 3);
            const auto held = [](const world_fixture::PrefabOverrideLink& link) noexcept {
                const SoftEntityId* entity = link.payload.Get<SoftEntityId>();
                CHECK(entity != nullptr);
                return entity != nullptr ? entity->entity : RevertStrayEntity;
            };
            CHECK(value.links[0].weight == RevertArchetypeValue);
            CHECK(value.links[0].target.entity == derived);
            CHECK(held(value.links[0]) == derived);
            CHECK(value.links[1].weight == RevertArchetypeX);
            CHECK(value.links[1].target.entity == Guid{});
            CHECK(held(value.links[1]) == Guid{});
            CHECK(value.links[2].weight == RevertArchetypeScore);
            CHECK(value.links[2].target.entity == RevertStrayEntity);
            CHECK(value.links[2].payload.IsEmpty());
        }));

    PrefabOverrideSet set(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), set));
    CHECK(set.removed.Size() == 1);
    CHECK(set.values.IsEmpty());
}

} // namespace rocks::prefab_override_test::revert_file
