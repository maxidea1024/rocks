#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <ContentHashing/ContentHasher.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabBody.h>
#include <Prefab/PrefabModule.h>
#include <Prefab/PrefabRevision.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/SubobjectFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 해석된 프리팹 원형 시험이다(Docs/Design/Prefab/08-Pf2ArchetypeData.ko.md 11.5·11.8절 PF2d):
// resolvedRevision 형식(내용·구성·지금 등록의 타입 지문 — 저장 지문이 아니다), 표 판정(Cooked 지문
// 다름·Editor Warning·높은·낮은 스키마·미등록), NodeTable 대조, NodeGuid 색인·root 목록.
using namespace rocks;
using world_fixture::SaveActor;
using world_fixture::SaveComponent;
using world_fixture::SubobjectActor;

namespace prefab_archetype_tests_file {

namespace {

constexpr uint64 ArchetypeContextKind = 0x50524641ull;
constexpr AssetId ArchetypeAsset{Guid{0x5052454641420000ull, 1}};
constexpr Guid ComponentNode{0x434f4d504f4e454eull, 1};
// 등록되지 않은 TypeId다(어느 byte 순서로 정렬해도 마지막이라 표 정렬을 깨지 않는다).
constexpr Guid UnknownType{~0ull, ~0ull};
// SubobjectActor의 선언 subobject 수다(root·part·logic).
constexpr usize ActorSubobjects = 3;

// 시험이 키 형식을 다시 셀 때 한 자리를 바꾼다(그 자리가 키에 들어가는지 본다).
enum class KeyTweak : uint8 {
    None,
    SchemaVersion,
    ClassDefaults,
    Subobject,
    StoredVersion,
    StoredDefaults,
    ObjectCount,
    SubobjectRow
};

// World·Prefab·fixture 타입을 등록한 TypeRegistry와 World 하나다.
struct ArchetypeScene {
    ArchetypeScene() noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() && RegisterPrefabTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        REQUIRE(registered);
        WorldDesc desc;
        desc.name = "PrefabArchetype";
        desc.context = {ArchetypeContextKind, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        REQUIRE(made);
        world = Move(made.Value());
        REQUIRE(world->Initialize());
        auto created = world->CreateLevel("Prefab");
        REQUIRE(created);
        level = created.Value();
    }

    ~ArchetypeScene() {
        if (world.Get() != nullptr) {
            CHECK(world->Shutdown());
            world = UniquePtr<World>();
        }

        CHECK(modules.Unregister().IsOk());
    }

    template <class T>
    ObjectHandle Spawn() noexcept {
        SpawnParams params;
        params.level = level;
        auto actor = world->SpawnActor<T>(params);
        CHECK(actor);
        return actor ? actor.Value() : ObjectHandle{};
    }

    // roots 본문을 인코딩해 해석 입력을 만든다(Cooked면 타입 표를 Cooked 구성으로 다시 센다 —
    // 쿠킹 본문의 표와 같다). resolvedRevision은 지금 등록으로 구한다.
    bool MakeInput(Span<const ObjectHandle> roots, const PrefabNodeGuids& guids,
                   ClassDefaultsConfiguration configuration, PrefabArchetypeInput& out) noexcept {
        PrefabBodyEncodeResult encoded(allocator);
        if (!EncodePrefabBody(allocator, world->Objects(), types, world->Access(), roots, guids,
                              encoded)) {
            return false;
        }

        WorldBodyDescription description(allocator);
        if (configuration == ClassDefaultsConfiguration::Cooked) {
            if (!DescribeWorldBody(allocator, world->Objects(), types, world->Access(),
                                   encoded.bytes.View(), configuration, MakePrefabGraphLimits(),
                                   description)) {
                return false;
            }
        } else {
            description = Move(encoded.description);
        }

        out.asset = ArchetypeAsset;
        out.contentRevision =
            ComputePrefabContentRevision(encoded.bytes.View(), encoded.nodeInfo.View());
        out.objectCount = description.objectCount;
        out.body = Move(encoded.bytes);
        out.nodeInfo = Move(encoded.nodeInfo);
        out.bodyTypes = Move(description.types);
        out.bodySubobjects = Move(description.subobjects);
        auto key = ComputePrefabResolvedRevision(allocator, types, configuration, KeyOf(out));
        if (!key) {
            return false;
        }

        out.resolvedRevision = key.Value();
        return true;
    }

    // input의 키 입력이다.
    static PrefabResolveKeyInput KeyOf(const PrefabArchetypeInput& input) noexcept {
        return PrefabResolveKeyInput{input.contentRevision, input.objectCount,
                                     input.bodyTypes.View(), input.bodySubobjects.View()};
    }

    // input의 복사본이다(시험이 판정마다 한 칸을 바꾼다).
    bool CopyInput(const PrefabArchetypeInput& input, PrefabArchetypeInput& out) noexcept {
        out.asset = input.asset;
        out.contentRevision = input.contentRevision;
        out.resolvedRevision = input.resolvedRevision;
        out.objectCount = input.objectCount;
        out.body.Clear();
        out.nodeInfo.Clear();
        out.bodyTypes.Clear();
        out.bodySubobjects.Clear();
        return out.body.TryAppend(input.body.View()) &&
               out.nodeInfo.TryAppend(input.nodeInfo.View()) &&
               out.bodyTypes.TryAppend(input.bodyTypes.View()) &&
               out.bodySubobjects.TryAppend(input.bodySubobjects.View());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<World> world;
    ObjectHandle level;
    bool registered = false;
};

// SaveActor에 더한 Component 하나의 NodeGuid를 주는 콜백이다.
struct OneGuid {
    ObjectHandle node{};
    Guid guid{};

    static Result<Guid> Lookup(ObjectHandle handle, void* user) noexcept {
        const auto* self = static_cast<const OneGuid*>(user);
        return handle == self->node ? Result<Guid>::Success(self->guid)
                                    : Result<Guid>::Failure(ErrorCode::NotFound);
    }

    PrefabNodeGuids Guids() noexcept {
        return PrefabNodeGuids{&OneGuid::Lookup, this};
    }
};

template <usize Size>
void HashLittle(ContentHasher& hasher, uint64 value) noexcept {
    uint8 bytes[Size];
    for (usize index = 0; index < Size; ++index) {
        bytes[index] = static_cast<uint8>(value >> (8 * index));
    }

    hasher.Update(Span<const uint8>(bytes, Size));
}

// 11.5절 resolvedRevision 형식을 시험 쪽에서 다시 센다(지금 등록 지문은 WorldTypeFingerprints).
// tweak은 한 자리를 바꾼다: 지금 등록 스키마 버전·클래스 기본값(첫 타입), 지금 등록 subobject
// 지문(그것이 있는 첫 타입), 저장 스키마 버전·클래스 기본값(첫 행), objectCount, 첫 subobject 행의
// 저장 기본값.
ContentHash ExpectedKey(ArchetypeScene& scene, ClassDefaultsConfiguration configuration,
                        const PrefabResolveKeyInput& input,
                        KeyTweak tweak = KeyTweak::None) noexcept {
    ContentHasher hasher;
    const usize domain = sizeof(PrefabResolvedRevisionDomain) - 1;
    HashLittle<sizeof(uint32)>(hasher, domain);
    hasher.Update(
        Span<const uint8>(reinterpret_cast<const uint8*>(PrefabResolvedRevisionDomain), domain));
    const uint8 config = configuration == ClassDefaultsConfiguration::Cooked ? 1 : 0;
    hasher.Update(Span<const uint8>(&config, 1));
    hasher.Update(Span<const uint8>(input.contentRevision.bytes, ContentHash::Bytes));
    const uint8 noBase = 0;
    hasher.Update(Span<const uint8>(&noBase, 1));
    HashLittle<sizeof(uint32)>(hasher, 0);
    HashLittle<sizeof(uint32)>(hasher,
                               input.objectCount + (tweak == KeyTweak::ObjectCount ? 1 : 0));
    HashLittle<sizeof(uint32)>(hasher, input.bodyTypes.Size());
    bool tweaked = false;
    for (usize index = 0; index < input.bodyTypes.Size(); ++index) {
        const WorldBodyType& row = input.bodyTypes[index];
        WorldTypeFingerprint fingerprint(scene.allocator);
        CHECK(WorldTypeFingerprints(scene.allocator, scene.types, row.type, configuration,
                                    fingerprint));
        uint32 storedVersion = row.schemaVersion;
        ContentHash storedDefaults = row.classDefaults;
        uint32 version = fingerprint.schemaVersion;
        ContentHash defaults = fingerprint.classDefaults;
        if (index == 0) {
            version += tweak == KeyTweak::SchemaVersion ? 1 : 0;
            defaults.bytes[0] ^= tweak == KeyTweak::ClassDefaults ? 1 : 0;
            storedVersion += tweak == KeyTweak::StoredVersion ? 1 : 0;
            storedDefaults.bytes[0] ^= tweak == KeyTweak::StoredDefaults ? 1 : 0;
        }

        if (!tweaked && tweak == KeyTweak::Subobject && !fingerprint.subobjects.IsEmpty()) {
            fingerprint.subobjects[0].bytes[0] ^= 1;
            tweaked = true;
        }

        hasher.Update(GuidBytes(row.type).View());
        HashLittle<sizeof(uint32)>(hasher, storedVersion);
        hasher.Update(Span<const uint8>(storedDefaults.bytes, ContentHash::Bytes));
        HashLittle<sizeof(uint32)>(hasher, version);
        hasher.Update(Span<const uint8>(defaults.bytes, ContentHash::Bytes));
        HashLittle<sizeof(uint32)>(hasher, fingerprint.subobjects.Size());
        for (const ContentHash& subobject : fingerprint.subobjects) {
            hasher.Update(Span<const uint8>(subobject.bytes, ContentHash::Bytes));
        }

        const uint8 editorOnly = fingerprint.editorOnly ? 1 : 0;
        hasher.Update(Span<const uint8>(&editorOnly, 1));
    }

    HashLittle<sizeof(uint32)>(hasher, input.bodySubobjects.Size());
    for (usize index = 0; index < input.bodySubobjects.Size(); ++index) {
        const WorldBodySubobject& row = input.bodySubobjects[index];
        ContentHash stored = row.defaults;
        if (index == 0 && tweak == KeyTweak::SubobjectRow) {
            stored.bytes[0] ^= 1;
            tweaked = true;
        }

        hasher.Update(GuidBytes(row.owner).View());
        hasher.Update(GuidBytes(row.subobject).View());
        hasher.Update(Span<const uint8>(stored.bytes, ContentHash::Bytes));
    }

    // 추가 노드 타입 행(지금 등록 지문만 — 16.37.2절 C5 6)이다.
    HashLittle<sizeof(uint32)>(hasher, input.addedTypes.Size());
    for (const TypeId& type : input.addedTypes) {
        WorldTypeFingerprint fingerprint(scene.allocator);
        CHECK(
            WorldTypeFingerprints(scene.allocator, scene.types, type, configuration, fingerprint));
        hasher.Update(GuidBytes(type).View());
        HashLittle<sizeof(uint32)>(hasher, fingerprint.schemaVersion);
        hasher.Update(Span<const uint8>(fingerprint.classDefaults.bytes, ContentHash::Bytes));
        HashLittle<sizeof(uint32)>(hasher, fingerprint.subobjects.Size());
        for (const ContentHash& subobject : fingerprint.subobjects) {
            hasher.Update(Span<const uint8>(subobject.bytes, ContentHash::Bytes));
        }

        const uint8 editorOnly = fingerprint.editorOnly ? 1 : 0;
        hasher.Update(Span<const uint8>(&editorOnly, 1));
    }

    CHECK((tweak != KeyTweak::Subobject && tweak != KeyTweak::SubobjectRow) || tweaked);
    return hasher.Finish();
}

// input을 해석한다(실패면 오류와 진단 코드를 돌려준다).
struct Judged {
    ErrorCode error = ErrorCode::None;
    AssetDiagnosticCode code = AssetDiagnosticCode::None;
    SharedPtr<const PrefabArchetype> archetype;
};

Judged Judge(ArchetypeScene& scene, const PrefabArchetypeInput& input,
             ClassDefaultsConfiguration configuration) noexcept {
    Judged out;
    PrefabArchetypeInput copy(scene.allocator);
    CHECK(scene.CopyInput(input, copy));
    AssetDiagnostic failure;
    auto made =
        ResolvePrefabArchetype(scene.allocator, scene.types, configuration, Move(copy), &failure);
    if (!made) {
        out.error = made.Error();
        out.code = failure.code;
        CHECK(failure.error == made.Error());
        CHECK(failure.asset == input.asset);
        return out;
    }

    out.archetype = Move(made.Value());
    return out;
}

} // namespace

// resolvedRevision(11.5절)은 문서 형식 그대로다: 시험이 다시 센 값과 같고, 형식의 각 자리(지금
// 등록의 스키마 버전·클래스 기본값·subobject 기본값, 저장 표의 스키마 버전·클래스 기본값·
// subobject 기본값, objectCount)를 바꾸면 다른 값이 된다 — 지금 등록이 바뀌어도, 다시 저장해 표만
// 바뀌어도 키가 바뀐다. 구현에서도 저장 표·objectCount·contentRevision·구성·타입 목록을 바꾸면 키가
// 바뀐다. 미등록 타입(본문 타입 표, 표 밖 subobject 소유 타입)은 키 전 NotFound다.
TEST(PrefabRevision_ResolvedChangesWithContentAndTypeFingerprint) {
    ArchetypeScene scene;
    const ObjectHandle owner = scene.Spawn<SubobjectActor>();
    const ObjectHandle plain = scene.Spawn<SaveActor>();
    const ObjectHandle roots[] = {owner, plain};
    PrefabArchetypeInput input(scene.allocator);
    REQUIRE(scene.MakeInput(roots, {}, ClassDefaultsConfiguration::Editor, input));
    REQUIRE(input.bodyTypes.Size() >= 2);
    REQUIRE(!input.bodySubobjects.IsEmpty());
    const PrefabResolveKeyInput base = ArchetypeScene::KeyOf(input);

    using C = ClassDefaultsConfiguration;
    auto key = [&](C configuration, const PrefabResolveKeyInput& parts) noexcept {
        auto made =
            ComputePrefabResolvedRevision(scene.allocator, scene.types, configuration, parts);
        CHECK(made);
        return made ? made.Value() : ContentHash{};
    };

    const ContentHash editor = key(C::Editor, base);
    CHECK(editor == input.resolvedRevision);
    CHECK(editor == ExpectedKey(scene, C::Editor, base));
    CHECK(key(C::Editor, base) == editor);
    for (const KeyTweak tweak :
         {KeyTweak::SchemaVersion, KeyTweak::ClassDefaults, KeyTweak::Subobject,
          KeyTweak::StoredVersion, KeyTweak::StoredDefaults, KeyTweak::ObjectCount,
          KeyTweak::SubobjectRow}) {
        CHECK(!(ExpectedKey(scene, C::Editor, base, tweak) == editor));
    }

    const ContentHash cooked = key(C::Cooked, base);
    CHECK(!(cooked == editor));
    CHECK(cooked == ExpectedKey(scene, C::Cooked, base));

    PrefabResolveKeyInput changed = base;
    changed.contentRevision.bytes[ContentHash::Bytes - 1] ^= 1;
    CHECK(!(key(C::Editor, changed) == editor));
    changed = base;
    ++changed.objectCount;
    CHECK(!(key(C::Editor, changed) == editor));

    // 저장 표(다시 저장하면 바뀌는 칸)가 바뀌면 키가 바뀐다.
    Array<WorldBodyType> stored(scene.allocator);
    REQUIRE(stored.TryAppend(base.bodyTypes));
    stored[0].classDefaults.bytes[0] ^= 1;
    changed = base;
    changed.bodyTypes = stored.View();
    CHECK(!(key(C::Editor, changed) == editor));
    Array<WorldBodySubobject> subobjects(scene.allocator);
    REQUIRE(subobjects.TryAppend(base.bodySubobjects));
    subobjects[0].defaults.bytes[0] ^= 1;
    changed = base;
    changed.bodySubobjects = subobjects.View();
    CHECK(!(key(C::Editor, changed) == editor));

    // 타입 목록이 바뀌면 키가 바뀐다.
    changed = base;
    changed.bodyTypes = base.bodyTypes.Slice(0, 1);
    CHECK(!(key(C::Editor, changed) == editor));

    stored[stored.Size() - 1].type = UnknownType;
    changed = base;
    changed.bodyTypes = stored.View();
    auto unknown = ComputePrefabResolvedRevision(scene.allocator, scene.types, C::Editor, changed);
    REQUIRE(!unknown);
    CHECK(unknown.Error() == ErrorCode::NotFound);

    WorldBodySubobject orphanRow;
    orphanRow.owner = UnknownType;
    orphanRow.subobject = Guid{1, 1};
    REQUIRE(subobjects.TryPushBack(orphanRow));
    changed = base;
    changed.bodySubobjects = subobjects.View();
    auto orphan = ComputePrefabResolvedRevision(scene.allocator, scene.types, C::Editor, changed);
    REQUIRE(!orphan);
    CHECK(orphan.Error() == ErrorCode::NotFound);
}

// 표 판정(11.5절 해석 1단계 — 11.2절 규칙): Editor 기준은 통과하고 지문 다름은 Warning과
// 계속(ChangedDefaults), Cooked 기준은 통과하고 지문 다름은 Unsupported·UnsupportedVersion, 높은
// 스키마는 Editor Unsupported·NewerVersion·Cooked Unsupported·UnsupportedVersion, 낮은 스키마
// Unsupported·UnsupportedVersion, 미등록 NotFound. 2단계: 노드 수가 objectCount와 다르면
// CorruptData·PrefabNodeTableMismatch, NodeGuid 0은 CorruptData·PrefabDuplicateNodeGuid(읽은 값의
// 손상 — ValidatePrefabNodeInfo).
// 추가 노드 타입(16.37.2절 C5 6)은 키에 든다: 형식은 문서 그대로이고(시험이 다시 센 값과 같다),
// 타입 목록이 다르면 키가 다르다. AppendPrefabAddedTypes는 Object 추가 노드 타입만 TypeId 순·중복
// 없이 모은다(중첩 배치 집합 포함). 미등록 타입은 키 전 NotFound다.
TEST(PrefabRevision_AddedTypesEnterKey) {
    ArchetypeScene scene;
    const ObjectHandle actor = scene.Spawn<SaveActor>();
    const ObjectHandle roots[] = {actor};
    PrefabArchetypeInput input(scene.allocator);
    REQUIRE(scene.MakeInput(roots, PrefabNodeGuids{}, ClassDefaultsConfiguration::Editor, input));
    PrefabResolveKeyInput key = ArchetypeScene::KeyOf(input);
    auto none = ComputePrefabResolvedRevision(scene.allocator, scene.types,
                                              ClassDefaultsConfiguration::Editor, key);
    REQUIRE(none);
    CHECK(none.Value() == ExpectedKey(scene, ClassDefaultsConfiguration::Editor, key));

    PrefabOverrideSet overrides(scene.allocator);
    Array<PrefabPlacement> nested(scene.allocator);
    PrefabAddedNode component(scene.allocator);
    component.type = GeneratedType<SaveComponent>::Id();
    PrefabAddedNode again(scene.allocator);
    again.type = GeneratedType<SaveComponent>::Id();
    PrefabAddedNode declared(scene.allocator);
    declared.kind = PrefabAddedNodeKind::DeclaredSubobject;
    REQUIRE(overrides.added.TryPushBack(Move(component)));
    REQUIRE(overrides.added.TryPushBack(Move(declared)));
    PrefabPlacement placement(scene.allocator);
    PrefabAddedNode actorNode(scene.allocator);
    actorNode.type = GeneratedType<SubobjectActor>::Id();
    REQUIRE(placement.overrides.added.TryPushBack(Move(actorNode)));
    REQUIRE(placement.overrides.added.TryPushBack(Move(again)));
    REQUIRE(nested.TryPushBack(Move(placement)));
    Array<TypeId> added(scene.allocator);
    REQUIRE(AppendPrefabAddedTypes(overrides, nested.View(), added));
    REQUIRE(added.Size() == 2);
    CHECK(GuidLess(added[0], added[1]));
    CHECK((added[0] == GeneratedType<SaveComponent>::Id() ||
           added[1] == GeneratedType<SaveComponent>::Id()));
    CHECK((added[0] == GeneratedType<SubobjectActor>::Id() ||
           added[1] == GeneratedType<SubobjectActor>::Id()));

    for (const ClassDefaultsConfiguration configuration :
         {ClassDefaultsConfiguration::Editor, ClassDefaultsConfiguration::Cooked}) {
        key.addedTypes = added.View();
        auto with = ComputePrefabResolvedRevision(scene.allocator, scene.types, configuration, key);
        REQUIRE(with);
        CHECK(with.Value() == ExpectedKey(scene, configuration, key));
        key.addedTypes = Span<const TypeId>(added.Data(), 1);
        auto one = ComputePrefabResolvedRevision(scene.allocator, scene.types, configuration, key);
        REQUIRE(one);
        CHECK(!(one.Value() == with.Value()));
        key.addedTypes = {};
        auto empty =
            ComputePrefabResolvedRevision(scene.allocator, scene.types, configuration, key);
        REQUIRE(empty);
        CHECK(!(empty.Value() == one.Value()));
    }

    const TypeId unknown[] = {UnknownType};
    key.addedTypes = Span<const TypeId>(unknown, 1);
    auto missing = ComputePrefabResolvedRevision(scene.allocator, scene.types,
                                                 ClassDefaultsConfiguration::Editor, key);
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);
}

TEST(PrefabArchetype_TableJudgement) {
    ArchetypeScene scene;
    const ObjectHandle actor = scene.Spawn<SaveActor>();
    REQUIRE(scene.world->With<SaveActor>(actor, [](SaveActor& value) noexcept {
        value.score = 4;
        return true;
    }));
    const ObjectHandle roots[] = {actor};
    PrefabArchetypeInput editor(scene.allocator);
    PrefabArchetypeInput cooked(scene.allocator);
    REQUIRE(scene.MakeInput(roots, {}, ClassDefaultsConfiguration::Editor, editor));
    REQUIRE(scene.MakeInput(roots, {}, ClassDefaultsConfiguration::Cooked, cooked));
    REQUIRE(!editor.bodyTypes.IsEmpty());

    using C = ClassDefaultsConfiguration;
    Judged base = Judge(scene, editor, C::Editor);
    REQUIRE(base.archetype);
    CHECK(!base.archetype->ChangedDefaults());
    Judged cookedBase = Judge(scene, cooked, C::Cooked);
    REQUIRE(cookedBase.archetype);
    CHECK(cookedBase.archetype->Configuration() == C::Cooked);

    // 기본값 지문 다름.
    PrefabArchetypeInput changed(scene.allocator);
    REQUIRE(scene.CopyInput(editor, changed));
    changed.bodyTypes[0].classDefaults.bytes[0] ^= 1;
    Judged warned = Judge(scene, changed, C::Editor);
    REQUIRE(warned.archetype);
    CHECK(warned.archetype->ChangedDefaults());
    // 판정 사본(spawn이 WorldBodyLoadOptions::judged로 넘긴다 — 12.3절).
    REQUIRE(warned.archetype->Graphs().Size() == 1);
    const WorldBodyTableCheck& judged = warned.archetype->Graphs()[0].judged;
    CHECK(judged.changedDefaults.Size() == 1);
    CHECK(judged.changedDefaults[0] == changed.bodyTypes[0].type);
    CHECK(!judged.readOnly);
    REQUIRE(scene.CopyInput(cooked, changed));
    changed.bodyTypes[0].classDefaults.bytes[0] ^= 1;
    Judged refused = Judge(scene, changed, C::Cooked);
    CHECK(refused.error == ErrorCode::Unsupported);
    CHECK(refused.code == AssetDiagnosticCode::UnsupportedVersion);

    // 높은 스키마.
    REQUIRE(scene.CopyInput(editor, changed));
    ++changed.bodyTypes[0].schemaVersion;
    Judged newer = Judge(scene, changed, C::Editor);
    CHECK(newer.error == ErrorCode::Unsupported);
    CHECK(newer.code == AssetDiagnosticCode::NewerVersion);
    REQUIRE(scene.CopyInput(cooked, changed));
    ++changed.bodyTypes[0].schemaVersion;
    Judged cookedNewer = Judge(scene, changed, C::Cooked);
    CHECK(cookedNewer.error == ErrorCode::Unsupported);
    CHECK(cookedNewer.code == AssetDiagnosticCode::UnsupportedVersion);

    // 낮은 스키마.
    REQUIRE(scene.CopyInput(editor, changed));
    REQUIRE(changed.bodyTypes[0].schemaVersion > 0);
    --changed.bodyTypes[0].schemaVersion;
    Judged older = Judge(scene, changed, C::Editor);
    CHECK(older.error == ErrorCode::Unsupported);
    CHECK(older.code == AssetDiagnosticCode::UnsupportedVersion);

    // 미등록 타입.
    REQUIRE(scene.CopyInput(editor, changed));
    changed.bodyTypes[changed.bodyTypes.Size() - 1].type = UnknownType;
    Judged unknown = Judge(scene, changed, C::Editor);
    CHECK(unknown.error == ErrorCode::NotFound);

    // 노드 수.
    REQUIRE(scene.CopyInput(editor, changed));
    ++changed.objectCount;
    Judged counted = Judge(scene, changed, C::Editor);
    CHECK(counted.error == ErrorCode::CorruptData);
    CHECK(counted.code == AssetDiagnosticCode::PrefabNodeTableMismatch);

    // 노드 정보가 NodeTable과 다름(ValidatePrefabNodeInfo — 그 진단).
    REQUIRE(scene.CopyInput(editor, changed));
    changed.nodeInfo[0].node = Guid{};
    Judged zero = Judge(scene, changed, C::Editor);
    CHECK(zero.error == ErrorCode::CorruptData);
    CHECK(zero.code == AssetDiagnosticCode::PrefabDuplicateNodeGuid);

    // subobject 표: Cooked subobject 기본값 지문 다름 Unsupported·UnsupportedVersion, Editor는
    // Warning과 계속. 표 정렬이 깨지면 CorruptData.
    const ObjectHandle owner = scene.Spawn<SubobjectActor>();
    const ObjectHandle plain = scene.Spawn<SaveActor>();
    auto component = scene.world->AddComponent<SaveComponent>(plain);
    REQUIRE(component);
    OneGuid guids{component.Value(), ComponentNode};
    const ObjectHandle mixed[] = {owner, plain};
    PrefabArchetypeInput editorMixed(scene.allocator);
    PrefabArchetypeInput cookedMixed(scene.allocator);
    REQUIRE(scene.MakeInput(mixed, guids.Guids(), C::Editor, editorMixed));
    REQUIRE(scene.MakeInput(mixed, guids.Guids(), C::Cooked, cookedMixed));
    REQUIRE(!cookedMixed.bodySubobjects.IsEmpty() && editorMixed.bodyTypes.Size() >= 2);
    REQUIRE(Judge(scene, cookedMixed, C::Cooked).archetype);
    REQUIRE(scene.CopyInput(cookedMixed, changed));
    changed.bodySubobjects[0].defaults.bytes[0] ^= 1;
    Judged subobject = Judge(scene, changed, C::Cooked);
    CHECK(subobject.error == ErrorCode::Unsupported);
    CHECK(subobject.code == AssetDiagnosticCode::UnsupportedVersion);
    REQUIRE(scene.CopyInput(editorMixed, changed));
    changed.bodySubobjects[0].defaults.bytes[0] ^= 1;
    Judged warnedSubobject = Judge(scene, changed, C::Editor);
    REQUIRE(warnedSubobject.archetype);
    CHECK(warnedSubobject.archetype->ChangedDefaults());

    REQUIRE(scene.CopyInput(editorMixed, changed));
    const WorldBodyType first = changed.bodyTypes[0];
    changed.bodyTypes[0] = changed.bodyTypes[1];
    changed.bodyTypes[1] = first;
    Judged unsorted = Judge(scene, changed, C::Editor);
    CHECK(unsorted.error == ErrorCode::CorruptData);

    // 원형이 만든 노드(SaveComponent — 종류 0)의 타입이 본문 타입 표에 없으면 CorruptData·
    // PrefabNodeTableMismatch다.
    REQUIRE(scene.CopyInput(editorMixed, changed));
    Array<WorldBodyType> without(scene.allocator);
    for (const WorldBodyType& row : changed.bodyTypes) {
        if (!(row.type == GeneratedType<SaveComponent>::Id())) {
            REQUIRE(without.TryPushBack(row));
        }
    }

    REQUIRE(without.Size() + 1 == changed.bodyTypes.Size());
    changed.bodyTypes = Move(without);
    Judged missing = Judge(scene, changed, C::Editor);
    CHECK(missing.error == ErrorCode::CorruptData);
    CHECK(missing.code == AssetDiagnosticCode::PrefabNodeTableMismatch);
}

// 해석된 원형(11.5절 3단계): 본문·노드 정보·타입 표를 입력 그대로 담고, NodeGuid → 노드 번호
// 색인(모든 노드 — 없는 NodeGuid는 NotFound)과 root 목록(Outer 없는 노드 — 본문 순서)을 만든다.
// World를 닫아도 원형은 그대로다(입력 byte와 타입 lease만 쥔다 — 쥔 동안 타입 등록 해제는 Busy).
TEST(PrefabArchetype_IndexesNodesAndRoots) {
    ArchetypeScene scene;
    SharedPtr<const PrefabArchetype> archetype;
    Array<uint8> body(scene.allocator);
    {
        const ObjectHandle owner = scene.Spawn<SubobjectActor>();
        const ObjectHandle plain = scene.Spawn<SaveActor>();
        auto component = scene.world->AddComponent<SaveComponent>(plain);
        REQUIRE(component);
        OneGuid guids{component.Value(), ComponentNode};
        const ObjectHandle roots[] = {owner, plain};
        PrefabArchetypeInput input(scene.allocator);
        REQUIRE(scene.MakeInput(roots, guids.Guids(), ClassDefaultsConfiguration::Editor, input));
        REQUIRE(input.nodeInfo.Size() == 1 + ActorSubobjects + 2);
        Array<GraphNodeTableEntry> table(scene.allocator);
        REQUIRE(
            ReadGraphNodeTable(scene.allocator, input.body.View(), MakePrefabGraphLimits(), table));
        Array<uint32> expectedRoots(scene.allocator);
        for (usize index = 0; index < table.Size(); ++index) {
            if (table[index].outer == 0) {
                REQUIRE(expectedRoots.TryPushBack(static_cast<uint32>(index)));
            }
        }

        CHECK(expectedRoots.Size() == 2);
        Array<PrefabNodeInfo> nodes(scene.allocator);
        Array<WorldBodyType> types(scene.allocator);
        REQUIRE(nodes.TryAppend(input.nodeInfo.View()));
        REQUIRE(types.TryAppend(input.bodyTypes.View()));
        REQUIRE(body.TryAppend(input.body.View()));
        const ContentHash key = input.resolvedRevision;
        auto made = ResolvePrefabArchetype(scene.allocator, scene.types,
                                           ClassDefaultsConfiguration::Editor, Move(input));
        REQUIRE(made);
        archetype = Move(made.Value());
        CHECK(archetype->Asset() == ArchetypeAsset);
        CHECK(archetype->ResolvedRevision() == key);
        CHECK(archetype->Configuration() == ClassDefaultsConfiguration::Editor);
        REQUIRE(archetype->Roots().Size() == expectedRoots.Size());
        for (usize index = 0; index < expectedRoots.Size(); ++index) {
            CHECK(archetype->Roots()[index] == expectedRoots[index]);
        }

        REQUIRE(archetype->NodeInfo().Size() == nodes.Size());
        for (usize index = 0; index < nodes.Size(); ++index) {
            CHECK(archetype->NodeInfo()[index].node == nodes[index].node);
            auto found = archetype->FindNode(nodes[index].node);
            REQUIRE(found);
            CHECK(found.Value() == index);
        }

        auto added = archetype->FindNode(ComponentNode);
        REQUIRE(added);
        CHECK(archetype->NodeInfo()[added.Value()].kind == PrefabNodeKind::Object);
        REQUIRE(archetype->Graphs().Size() == 1);
        REQUIRE(archetype->Graphs()[0].types.Size() == types.Size());
        for (usize index = 0; index < types.Size(); ++index) {
            CHECK(archetype->Graphs()[0].types[index].type == types[index].type);
        }

        auto missing = archetype->FindNode(Guid{0x4d495353494e4700ull, 1});
        REQUIRE(!missing);
        CHECK(missing.Error() == ErrorCode::NotFound);
    }

    CHECK(scene.world->Shutdown());
    scene.world = UniquePtr<World>();
    REQUIRE(archetype->Graphs().Size() == 1);
    const Array<uint8>& kept = archetype->Graphs()[0].body;
    REQUIRE(kept.Size() == body.Size());
    for (usize index = 0; index < body.Size(); ++index) {
        CHECK(kept[index] == body[index]);
    }

    // 원형은 본문 타입 lease를 쥔다 — 쥔 동안 타입 등록 해제는 Busy다(놓으면 scene 소멸이
    // 해제한다).
    auto unregistered = scene.modules.Unregister();
    REQUIRE(!unregistered);
    CHECK(unregistered.Error() == ErrorCode::Busy);
    archetype = SharedPtr<const PrefabArchetype>();
}

} // namespace prefab_archetype_tests_file
