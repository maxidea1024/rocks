#include "PrefabExpandTestScene.h"

#include <Base/InitializerList.h>

#include <ObjectSerialization/ClassDefaults.h>
#include <Serialization/Record.h>
#include <WorldBody/WorldBody.h>
#include <World/SceneComponent.generated.h>

// 상속 subobject 형 교체(SubobjectClass — Docs/Design/Prefab 16.40절 PF1f2)의 prefab·지문 시험이다:
// subobject 기본값 지문에 항목 형이 들어가 저장 필드를 더하지 않는 교체도 등록 지문(쿠킹 유도 키·
// PrefabRevision 입력)을 바꾸고, 교체한 Actor의 prefab 본문을 spawn하면 교체 형과 파생 필드 값이
// 이어진다.
namespace rocks::prefab_subobject_class_tests_file {

using namespace prefab_expand_test_support;
using world_fixture::SubobjectActor;
using world_fixture::SubobjectFancySceneComponent;
using world_fixture::SubobjectLogicComponent;
using world_fixture::SubobjectQuietLogicComponent;
using world_fixture::SubobjectSceneComponent;
using world_fixture::SubobjectSwapActor;

namespace {

// 펼친 표 번호다(root → part → logic).
constexpr usize PartEntry = 1;
constexpr usize LogicEntry = 2;
// 본문 Actor의 part에 준 값이다(기본값 DefaultShine과 다르다 — 차이로 저장된다).
constexpr int32 AuthoredShine = 5;
// SwapActor 원형의 노드 수다(Actor + 선언 subobject 셋).
constexpr usize SwapNodes = 4;
// Record envelope header byte 수다(Serialization/Record.h — magic·버전·schema·필드 수·payload
// 크기).
constexpr usize RecordHeaderBytes = 44;

struct DeclaredHandles {
    ObjectHandle root;
    ObjectHandle part;
    ObjectHandle logic;
};

DeclaredHandles HandlesOf(World& world, ObjectHandle actor) noexcept {
    auto read = world.With<SubobjectActor>(actor, [](SubobjectActor& value) noexcept {
        return DeclaredHandles{value.Root(), value.Part(), value.Logic()};
    });
    return read ? read.Value() : DeclaredHandles{};
}

} // namespace

// 저장 필드를 더하지 않는 교체(logic → SubobjectQuietLogicComponent)도 기본값 레코드 header의 형이
// 달라 지문이 다르다(SC7 — 필드 TLV는 같다). 필드를 더하는 교체(part)는 필드부터 다르다. 등록
// 지문(WorldTypeFingerprints — 쿠킹 유도 키·PrefabRevision 입력)의 subobject 칸도 같이 갈린다.
TEST(SubobjectClass_FingerprintIncludesEntryType) {
    ExpandScene scene(910);
    REQUIRE(scene.Ready());
    auto plain = scene.types.Acquire(GeneratedType<SubobjectActor>::Id());
    auto swapped = scene.types.Acquire(GeneratedType<SubobjectSwapActor>::Id());
    REQUIRE(plain && swapped);
    auto plainDefaults = AcquireSubobjectDefaults(plain.Value(), scene.allocator);
    auto swappedDefaults = AcquireSubobjectDefaults(swapped.Value(), scene.allocator);
    REQUIRE(plainDefaults && swappedDefaults);
    REQUIRE(plainDefaults.Value().Size() == 3 && swappedDefaults.Value().Size() == 3);
    for (const ClassDefaultsConfiguration configuration :
         {ClassDefaultsConfiguration::Editor, ClassDefaultsConfiguration::Cooked}) {
        const ClassDefaults& plainLogic = plainDefaults.Value()[LogicEntry];
        const ClassDefaults& swappedLogic = swappedDefaults.Value()[LogicEntry];
        // 두 레코드는 header의 형(schema Guid)만 다르고 필드 TLV는 같다.
        const Span<const uint8> left = plainLogic.Record(configuration);
        const Span<const uint8> right = swappedLogic.Record(configuration);
        auto leftHeader = ReadRecordHeader(left);
        auto rightHeader = ReadRecordHeader(right);
        REQUIRE(leftHeader && rightHeader);
        CHECK(leftHeader.Value().schema == GeneratedType<SubobjectLogicComponent>::Id());
        CHECK(rightHeader.Value().schema == GeneratedType<SubobjectQuietLogicComponent>::Id());
        CHECK(leftHeader.Value().fieldCount == rightHeader.Value().fieldCount);
        bool sameFields = left.Size() == right.Size();
        for (usize index = RecordHeaderBytes; sameFields && index < left.Size(); ++index) {
            sameFields = left[index] == right[index];
        }

        CHECK(sameFields);
        CHECK(plainLogic.Fingerprint(configuration) != swappedLogic.Fingerprint(configuration));
        CHECK(plainDefaults.Value()[PartEntry].Fingerprint(configuration) !=
              swappedDefaults.Value()[PartEntry].Fingerprint(configuration));

        WorldTypeFingerprint plainType(scene.allocator);
        WorldTypeFingerprint swappedType(scene.allocator);
        REQUIRE(WorldTypeFingerprints(scene.allocator, scene.types,
                                      GeneratedType<SubobjectActor>::Id(), configuration,
                                      plainType));
        REQUIRE(WorldTypeFingerprints(scene.allocator, scene.types,
                                      GeneratedType<SubobjectSwapActor>::Id(), configuration,
                                      swappedType));
        REQUIRE(plainType.subobjects.Size() == 3 && swappedType.subobjects.Size() == 3);
        CHECK(plainType.subobjects[LogicEntry] == plainLogic.Fingerprint(configuration));
        CHECK(swappedType.subobjects[LogicEntry] == swappedLogic.Fingerprint(configuration));
        CHECK(plainType.subobjects[LogicEntry] != swappedType.subobjects[LogicEntry]);
    }
}

// 교체한 Actor의 prefab 본문을 spawn하면 subobject가 교체 형으로 생기고, 기본값(파생 hook)과 본문의
// 차이 값(part.shine)이 이어진다. Root 항목(root)도 교체 형이고 part는 그 자식이다.
TEST(SubobjectClass_PrefabSpawnKeepsReplacementTypes) {
    ExpandScene scene(911);
    REQUIRE(scene.Ready());
    const ObjectHandle actor = scene.Author<SubobjectSwapActor>();
    REQUIRE(!actor.IsNull());
    const DeclaredHandles authored = HandlesOf(*scene.source, actor);
    REQUIRE(scene.source->With<SubobjectFancySceneComponent>(
        authored.part,
        [](SubobjectFancySceneComponent& value) noexcept { value.shine = AuthoredShine; }));

    const ObjectHandle roots[] = {actor};
    InputBuilder builder(scene, AssetA);
    builder.Add(scene.PlainInput(roots, AssetA));
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(Resolve(scene, builder, out, failure));
    REQUIRE(out.root.Get() != nullptr);
    REQUIRE(out.root->NodeCount() == SwapNodes);

    ObjectHandle spawned[SwapNodes];
    REQUIRE(scene.Spawn(out.root, Span<ObjectHandle>(spawned, SwapNodes)));
    World& target = *scene.target;
    ObjectHandle spawnedActor{};
    for (const ObjectHandle node : spawned) {
        if (target.Resolve<SubobjectSwapActor>(node)) {
            spawnedActor = node;
        }
    }

    REQUIRE(!spawnedActor.IsNull());
    const DeclaredHandles parts = HandlesOf(target, spawnedActor);
    auto part = target.With<SubobjectFancySceneComponent>(
        parts.part, [&](SubobjectFancySceneComponent& value) noexcept {
            return value.shine == AuthoredShine &&
                   value.setting ==
                       SubobjectActor::DefaultPartSetting * SubobjectSwapActor::SettingScale &&
                   value.Parent() == parts.root;
        });
    CHECK(part && part.Value());
    auto root = target.With<SubobjectFancySceneComponent>(
        parts.root, [](SubobjectFancySceneComponent& value) noexcept {
            return value.shine == SubobjectSwapActor::DefaultShine;
        });
    CHECK(root && root.Value());
    CHECK(target.Resolve<SubobjectQuietLogicComponent>(parts.logic));
    auto rooted = target.With<Actor>(
        spawnedActor, [&](Actor& value) noexcept { return value.RootComponent() == parts.root; });
    CHECK(rooted && rooted.Value());
}

} // namespace rocks::prefab_subobject_class_tests_file
