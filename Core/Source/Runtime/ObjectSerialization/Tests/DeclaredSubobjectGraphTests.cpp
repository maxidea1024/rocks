#include <ReflectionTestFixtures/SubobjectFixture.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/ClassDefaults.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Serialization/Archive.h>
#include <TestSupport/Test.h>

#include "GraphTestSupport.h"
#include <Serialization/Record.h>

// 선언 subobject의 graph 형식 3 시험이다(Docs/Design/Prefab 10.4·10.8절 PF1c): 저장이 선언
// subobject를 NodeTable 종류 1 노드로 쓰고, 복원이 새로 만들지 않고 소유 노드가 만든 subobject에
// 묶으며(이름·생성 출처·소유 구조가 그대로), 저장된 값(덮은 기본값)과 실행 중 더한 원소가 남는지,
// 사용자가 지운 Root가 표 대상으로 되살아나지 않는지, 클래스 표에 없는 SubobjectGuid를
// 거부하는지다.
using namespace rocks;
using reflection_fixture::SubobjectOwner;
using reflection_fixture::SubobjectPart;
using reflection_fixture::SubobjectScenePart;

namespace declared_subobject_graph_tests_file {

namespace {

struct Fixture {
    explicit Fixture(Allocator& allocator) noexcept
        : allocator(allocator), types(allocator), registry(allocator, types, {0x53554231, 1}) {
    }

    bool Start() noexcept {
        access = registry.OwnerAccess();
        return GeneratedType<SubobjectPart>::Register(types) &&
               GeneratedType<SubobjectScenePart>::Register(types) &&
               GeneratedType<SubobjectOwner>::Register(types);
    }

    RootRef<Object> SpawnOwner() noexcept {
        ConstructionContext transaction(registry, access);
        auto owner = transaction.Create<SubobjectOwner>(TypeIdOf<SubobjectOwner>());
        if (!owner) {
            return {};
        }

        ObjectHandle parts[MaxClassSubobjects];
        if (!transaction.CreateDeclaredSubobjects(owner.Value(), parts)) {
            return {};
        }

        auto committed = transaction.Commit();
        return committed ? Move(committed.Value()) : RootRef<Object>();
    }

    // owner의 parts·root와 선언 subobject handle을 읽는다.
    struct View {
        ObjectHandle body;
        ObjectHandle arm;
        ObjectHandle plain;
        ObjectHandle root;
        usize parts = 0;
        ObjectHandle lastPart;
    };

    View Read(ObjectHandle owner) noexcept {
        View view;
        auto borrowed = registry.Resolve<SubobjectOwner>(access, owner);
        if (!borrowed) {
            return view;
        }

        const SubobjectOwner& value = *borrowed.Value().Get().Value();
        view.body = value.Body();
        view.arm = value.Arm();
        view.plain = value.Plain();
        view.root = value.root.Handle();
        view.parts = value.parts.Size();
        view.lastPart = view.parts != 0 ? value.parts[view.parts - 1] : ObjectHandle{};
        return view;
    }

    int32 CountOf(ObjectHandle handle) noexcept {
        auto part = registry.Resolve<SubobjectPart>(access, handle);
        return part ? part.Value().Get().Value()->count : -1;
    }

    bool IsClassSubobject(ObjectHandle handle) noexcept {
        auto origin = registry.GetOrigin(access, handle);
        return origin && origin.Value() == ObjectOrigin::ClassSubobject;
    }

    Allocator& allocator;
    TypeRegistry types;
    ObjectRegistry registry;
    ObjectAccessContext access;
};

// bytes 안 needle의 첫 위치다(없으면 bytes 크기).
usize FindBytes(Span<const uint8> bytes, Span<const uint8> needle) noexcept {
    for (usize at = 0; at + needle.Size() <= bytes.Size(); ++at) {
        bool same = true;
        for (usize index = 0; same && index < needle.Size(); ++index) {
            same = bytes[at + index] == needle[index];
        }

        if (same) {
            return at;
        }
    }

    return bytes.Size();
}

// bytes의 선언 subobject 항목(종류 1) id를 replacement로 바꾼다.
bool ReplaceSubobjectEntry(Array<uint8>& bytes, const Guid& id, const Guid& replacement) noexcept {
    uint8 needle[1 + sizeof(Guid)];
    needle[0] = test::graph::NodeKindDeclaredSubobject;
    ArchiveWriter before(bytes.GetAllocator());
    ArchiveWriter after(bytes.GetAllocator());
    if (!before.WriteGuid(id) || !after.WriteGuid(replacement)) {
        return false;
    }

    for (usize index = 0; index < sizeof(Guid); ++index) {
        needle[1 + index] = before.View()[index];
    }

    const usize at = FindBytes(bytes.View(), needle);
    if (at >= bytes.Size()) {
        return false;
    }

    for (usize index = 0; index < sizeof(Guid); ++index) {
        bytes[at + 1 + index] = after.View()[index];
    }

    return true;
}

// 클래스 표에 없는 SubobjectGuid다.
constexpr Guid ForgottenSubobject{0x7a11, 0x5eed};

// bytes의 선언 subobject 항목 id를 클래스 표에 없는 값으로 바꾼 사본을 out에 둔다. 클래스가 그
// 부분을 더는 선언하지 않는 것과 같다.
bool ForgetSubobjectEntry(Span<const uint8> bytes, const Guid& id, Array<uint8>& out) noexcept {
    return out.TryAppend(bytes) && ReplaceSubobjectEntry(out, id, ForgottenSubobject);
}

} // namespace

TEST(GraphV3_DeclaredSubobjectNodeRoundTrip) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    RootRef<Object> owner = fixture.SpawnOwner();
    REQUIRE(!owner.Handle().IsNull());
    const Fixture::View before = fixture.Read(owner.Handle());

    // 저장 전 바꾼 값: arm의 count(덮은 기본값 2 → 7), 실행 중 더한 부품 하나(선언 subobject가
    // 아니다).
    {
        auto arm = fixture.registry.ResolveForWrite<SubobjectPart>(fixture.access, before.arm);
        REQUIRE(arm);
        arm.Value().Get().Value()->count = 7;
    }

    auto extra = fixture.registry.NewObject<SubobjectPart>(
        fixture.access, TypeIdOf<SubobjectPart>(), owner.Handle(), "extra");
    REQUIRE(extra);
    {
        auto view =
            fixture.registry.ResolveForWrite<SubobjectOwner>(fixture.access, owner.Handle());
        REQUIRE(view);
        REQUIRE(fixture.registry.AddReference(fixture.access, owner.Handle(),
                                              view.Value().Get().Value()->parts,
                                              extra.Value().Handle()));
    }

    auto bytes = SaveObjectGraph(allocator, fixture.registry, fixture.access, owner.Handle());
    REQUIRE(bytes);
    auto loaded = LoadObjectGraph(allocator, fixture.registry, fixture.types, fixture.access,
                                  bytes.Value().View());
    REQUIRE(loaded);
    const Fixture::View after = fixture.Read(loaded.Value().Handle());
    // 새 선언 subobject가 묶였다(원본과 다른 객체, 생성 출처 ClassSubobject, Outer = 새 소유 객체).
    CHECK(!after.body.IsNull() && after.body != before.body);
    CHECK(fixture.IsClassSubobject(after.body) && fixture.IsClassSubobject(after.arm) &&
          fixture.IsClassSubobject(after.plain));
    auto outer = fixture.registry.GetOuter(fixture.access, after.arm);
    CHECK(outer && outer.Value() == loaded.Value().Handle());
    // 소유 구조: 목록은 선언 subobject 셋 + 더한 부품(한 번씩), Root는 body.
    CHECK(after.parts == 4);
    CHECK(after.root == after.body);
    CHECK(!fixture.IsClassSubobject(after.lastPart));
    // 저장한 값: arm은 7, body는 덮은 기본값 1.
    CHECK(fixture.CountOf(after.arm) == 7);
    CHECK(fixture.CountOf(after.body) == 1);
}

// 참조만 저장(LevelPackage 02 2.6절 LP3f)은 출력이 없어 NodeTable 없이도 소유 객체와 선언
// subobject를 함께 받는다(레벨 저장 검증의 길). 보통 저장은 NodeTable 없이 선언 subobject를 표현할
// 수 없어 InvalidArgument이고, NodeTable이 있으면 같은 노드 목록이다.
TEST(DefaultSubobject_ReferencesOnlySavesWithoutNodeTable) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    RootRef<Object> owner = fixture.SpawnOwner();
    REQUIRE(!owner.Handle().IsNull());
    const Fixture::View view = fixture.Read(owner.Handle());
    const ObjectHandle set[] = {owner.Handle(), view.body, view.arm, view.plain};

    ObjectGraphSaveOptions plain;
    plain.writeNodeTable = false;
    CHECK(SaveObjectGraphSet(allocator, fixture.registry, fixture.access, set, plain).Error() ==
          ErrorCode::InvalidArgument);

    ObjectGraphSaveOptions only = plain;
    only.referencesOnly = true;
    auto visited = SaveObjectGraphSet(allocator, fixture.registry, fixture.access, set, only);
    REQUIRE(visited);
    CHECK(visited.Value().Bytes().Size() == 0);

    ObjectGraphSaveOptions table;
    table.writeNodeTable = true;
    auto saved = SaveObjectGraphSet(allocator, fixture.registry, fixture.access, set, table);
    REQUIRE(saved);
    const Span<const ObjectHandle> fullNodes = saved.Value().Nodes();
    const Span<const ObjectHandle> onlyNodes = visited.Value().Nodes();
    REQUIRE(fullNodes.Size() == onlyNodes.Size());
    for (usize index = 0; index < fullNodes.Size(); ++index) {
        CHECK(fullNodes[index] == onlyNodes[index]);
    }
}

TEST(DefaultSubobject_ClearedRootIsSaved) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    RootRef<Object> owner = fixture.SpawnOwner();
    REQUIRE(!owner.Handle().IsNull());
    {
        auto view =
            fixture.registry.ResolveForWrite<SubobjectOwner>(fixture.access, owner.Handle());
        REQUIRE(view);
        REQUIRE(fixture.registry.SetReference(fixture.access, owner.Handle(),
                                              view.Value().Get().Value()->root, ObjectHandle{}));
    }

    // 차이 쓰기(Editor 기준)에서도 Root 필드는 기준(null)과 같아도 쓴다 — 복원이 표 대상(body)을
    // 다시 써 넣지 않는다.
    ObjectGraphSaveOptions options;
    options.baseline = GraphBaseline::Editor;
    auto bytes =
        SaveObjectGraph(allocator, fixture.registry, fixture.access, owner.Handle(), options);
    REQUIRE(bytes);
    auto loaded = LoadObjectGraph(allocator, fixture.registry, fixture.types, fixture.access,
                                  bytes.Value().View());
    REQUIRE(loaded);
    CHECK(fixture.Read(loaded.Value().Handle()).root.IsNull());
}

TEST(DefaultSubobject_MissingSubobjectRejected) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    RootRef<Object> owner = fixture.SpawnOwner();
    REQUIRE(!owner.Handle().IsNull());
    auto bytes = SaveObjectGraph(allocator, fixture.registry, fixture.access, owner.Handle());
    REQUIRE(bytes);
    Array<uint8> corrupted(allocator);
    REQUIRE(ForgetSubobjectEntry(
        bytes.Value().View(), GeneratedType<SubobjectOwner>::Schema().subobjects[1].id, corrupted));
    auto loaded = LoadObjectGraph(allocator, fixture.registry, fixture.types, fixture.access,
                                  corrupted.View());
    CHECK(!loaded && loaded.Error() == ErrorCode::InvalidArgument);
}

// skipMissingSubobjects는 사라진 선언 부분과 그 자손만 건너뛰고 나머지를 되살린다.
TEST(DefaultSubobject_MissingSubobjectSkipped) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    RootRef<Object> owner = fixture.SpawnOwner();
    REQUIRE(!owner.Handle().IsNull());
    const Fixture::View before = fixture.Read(owner.Handle());
    // arm 아래의 객체도 함께 건너뛴다. 그것을 parts가 가리킨다.
    auto below = fixture.registry.NewObject<SubobjectPart>(
        fixture.access, TypeIdOf<SubobjectPart>(), before.arm, "below");
    REQUIRE(below);
    {
        auto view =
            fixture.registry.ResolveForWrite<SubobjectOwner>(fixture.access, owner.Handle());
        REQUIRE(view);
        REQUIRE(fixture.registry.AddReference(fixture.access, owner.Handle(),
                                              view.Value().Get().Value()->parts,
                                              below.Value().Handle()));
    }

    auto bytes = SaveObjectGraph(allocator, fixture.registry, fixture.access, owner.Handle());
    REQUIRE(bytes);
    Array<uint8> changed(allocator);
    REQUIRE(ForgetSubobjectEntry(
        bytes.Value().View(), GeneratedType<SubobjectOwner>::Schema().subobjects[1].id, changed));
    struct CountSkips final : FieldCodecHooks {
        Result<void> Report(const FieldDiagnostic& diagnostic) noexcept override {
            skipped += diagnostic.kind == FieldDiagnosticKind::UnknownNodeSkipped &&
                               diagnostic.value == UnknownNodeSkippedSubobject
                           ? 1u
                           : 0u;
            return Result<void>::Success();
        }

        uint32 skipped = 0;
    } hooks;
    ObjectGraphLoadOptions options;
    options.skipMissingSubobjects = true;
    options.hooks = &hooks;
    auto loaded = LoadObjectGraph(allocator, fixture.registry, fixture.types, fixture.access,
                                  changed.View(), options);
    REQUIRE(loaded);
    CHECK(hooks.skipped == 1);
    const Fixture::View after = fixture.Read(loaded.Value().Handle());
    CHECK(after.root == after.body && fixture.CountOf(after.body) == 1);
    // 시험 클래스는 여전히 arm을 선언하므로 새로 만든 arm이 기본값으로 있다. below만 없다.
    CHECK(after.parts == 3 && fixture.CountOf(after.arm) == 2);
}

// 노드 요약은 사라진 선언 부분 자신만 vanished로 가리키고 자손은 removed만 참이다. 같은 (소유 노드,
// SubobjectGuid)가 둘이면 사라진 부분이어도 손상이다.
TEST(DefaultSubobject_MissingSubobjectSummaryAndDuplicate) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    RootRef<Object> owner = fixture.SpawnOwner();
    REQUIRE(!owner.Handle().IsNull());
    const Fixture::View before = fixture.Read(owner.Handle());
    auto below = fixture.registry.NewObject<SubobjectPart>(
        fixture.access, TypeIdOf<SubobjectPart>(), before.arm, "below");
    REQUIRE(below);
    {
        auto view =
            fixture.registry.ResolveForWrite<SubobjectOwner>(fixture.access, owner.Handle());
        REQUIRE(view);
        REQUIRE(fixture.registry.AddReference(fixture.access, owner.Handle(),
                                              view.Value().Get().Value()->parts,
                                              below.Value().Handle()));
    }

    auto bytes = SaveObjectGraph(allocator, fixture.registry, fixture.access, owner.Handle());
    REQUIRE(bytes);
    const auto& declared = GeneratedType<SubobjectOwner>::Schema().subobjects;
    Array<uint8> changed(allocator);
    REQUIRE(ForgetSubobjectEntry(bytes.Value().View(), declared[1].id, changed));
    ObjectGraphLoadOptions options;
    options.skipMissingSubobjects = true;
    {
        ObjectGraphStage stage(allocator, fixture.registry, fixture.types, fixture.access, options);
        ObjectGraphInput input;
        input.bytes = changed.View();
        REQUIRE(stage.Validate(input));
        usize vanished = 0;
        usize removed = 0;
        for (usize node = 0; node < stage.NodeCount(); ++node) {
            auto summary = stage.NodeSummary(node);
            REQUIRE(summary);
            vanished += summary.Value().vanished ? 1 : 0;
            removed += summary.Value().removed ? 1 : 0;
            CHECK(!summary.Value().vanished || (summary.Value().declaredSubobject &&
                                                summary.Value().subobjectId == ForgottenSubobject));
        }

        CHECK(vanished == 1 && removed == 2);
    }

    REQUIRE(ReplaceSubobjectEntry(changed, declared[2].id, ForgottenSubobject));
    auto loaded = LoadObjectGraph(allocator, fixture.registry, fixture.types, fixture.access,
                                  changed.View(), options);
    CHECK(!loaded && loaded.Error() == ErrorCode::CorruptData);
}

TEST(DefaultSubobject_EditorBaselineRoundTrip) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    RootRef<Object> owner = fixture.SpawnOwner();
    REQUIRE(!owner.Handle().IsNull());
    ObjectGraphSaveOptions options;
    options.baseline = GraphBaseline::Editor;
    auto bytes =
        SaveObjectGraph(allocator, fixture.registry, fixture.access, owner.Handle(), options);
    REQUIRE(bytes);
    auto loaded = LoadObjectGraph(allocator, fixture.registry, fixture.types, fixture.access,
                                  bytes.Value().View());
    REQUIRE(loaded);
    const Fixture::View after = fixture.Read(loaded.Value().Handle());
    CHECK(after.parts == 3 && after.root == after.body);
    CHECK(fixture.CountOf(after.body) == 1 && fixture.CountOf(after.arm) == 2);
}

TEST(DefaultSubobject_DestroyedSubobjectIsNotSaved) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    RootRef<Object> owner = fixture.SpawnOwner();
    REQUIRE(!owner.Handle().IsNull());
    {
        auto view =
            fixture.registry.ResolveForWrite<SubobjectOwner>(fixture.access, owner.Handle());
        REQUIRE(view);
        REQUIRE(fixture.registry.SetReference(fixture.access, owner.Handle(),
                                              view.Value().Get().Value()->ArmField(),
                                              ObjectHandle{}));
    }

    // 전부 저장(소유 필드 null을 쓴다)해도 복원은 그 subobject로 되돌린다(UE default subobject처럼
    // 선언 subobject의 파괴는 저장하지 않는다).
    auto bytes = SaveObjectGraph(allocator, fixture.registry, fixture.access, owner.Handle());
    REQUIRE(bytes);
    auto loaded = LoadObjectGraph(allocator, fixture.registry, fixture.types, fixture.access,
                                  bytes.Value().View());
    REQUIRE(loaded);
    const Fixture::View after = fixture.Read(loaded.Value().Handle());
    CHECK(!after.arm.IsNull() && fixture.IsClassSubobject(after.arm));
    CHECK(after.parts == 3);
}

TEST(DefaultSubobject_MalformedNodesRejected) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    const TypeSchema& ownerSchema = GeneratedType<SubobjectOwner>::Schema();
    RecordBuilder ownerBuilder(allocator, ownerSchema.id, ownerSchema.version);
    RecordBuilder sceneBuilder(allocator, GeneratedType<SubobjectScenePart>::Schema().id,
                               GeneratedType<SubobjectScenePart>::Schema().version);
    auto ownerRecord = ownerBuilder.Build();
    auto sceneRecord = sceneBuilder.Build();
    REQUIRE(ownerRecord && sceneRecord);
    const Guid body = ownerSchema.subobjects[0].id;
    const auto node = [&](uint8 kind, TypeId type, uint32 outer, StringView name,
                          Span<const uint8> record) noexcept {
        test::graph::Node value{type, outer, name, record};
        value.kind = kind;
        return value;
    };
    const test::graph::Node ownerNode =
        node(test::graph::NodeKindObject, ownerSchema.id, 0, {}, ownerRecord.Value().View());
    const auto load = [&](Span<const test::graph::Node> nodes) noexcept {
        auto bytes = test::graph::Build(allocator, nodes);
        if (!bytes) {
            return bytes.Error();
        }

        auto loaded = LoadObjectGraph(allocator, fixture.registry, fixture.types, fixture.access,
                                      bytes.Value().View());
        return loaded ? ErrorCode::None : loaded.Error();
    };

    // 양성 대조: 소유 노드 + body 종류 1 항목.
    const test::graph::Node valid[] = {ownerNode, node(test::graph::NodeKindDeclaredSubobject, body,
                                                       1, {}, sceneRecord.Value().View())};
    CHECK(load(valid) == ErrorCode::None);
    // 알 수 없는 종류 byte.
    const test::graph::Node unknownKind[] = {ownerNode,
                                             node(2, body, 1, {}, sceneRecord.Value().View())};
    CHECK(load(unknownKind) == ErrorCode::CorruptData);
    // 종류 1에 이름이 있다, 소유 노드가 없다.
    const test::graph::Node named[] = {ownerNode, node(test::graph::NodeKindDeclaredSubobject, body,
                                                       1, "x", sceneRecord.Value().View())};
    CHECK(load(named) == ErrorCode::CorruptData);
    const test::graph::Node orphan[] = {ownerNode, node(test::graph::NodeKindDeclaredSubobject,
                                                        body, 0, {}, sceneRecord.Value().View())};
    CHECK(load(orphan) == ErrorCode::CorruptData);
    // 소유 노드가 종류 1 노드다.
    const test::graph::Node nested[] = {
        ownerNode,
        node(test::graph::NodeKindDeclaredSubobject, body, 1, {}, sceneRecord.Value().View()),
        node(test::graph::NodeKindDeclaredSubobject, ownerSchema.subobjects[1].id, 2, {},
             sceneRecord.Value().View())};
    CHECK(load(nested) == ErrorCode::CorruptData);
    // 같은 (소유 노드, SubobjectGuid) 두 번(형제 유일성).
    const test::graph::Node twice[] = {
        ownerNode,
        node(test::graph::NodeKindDeclaredSubobject, body, 1, {}, sceneRecord.Value().View()),
        node(test::graph::NodeKindDeclaredSubobject, body, 1, {}, sceneRecord.Value().View())};
    CHECK(load(twice) == ErrorCode::CorruptData);
    // 표 이름(arm)과 같은 이름의 객체 노드는 선언 subobject 생성과 겹친다(2a AlreadyExists).
    // 도달하도록 소유 노드의 root 필드가 그 노드(local ID 2)를 가리킨다.
    ArchiveWriter rootValue(allocator);
    REQUIRE(rootValue.WriteU32(2));
    RecordBuilder clashOwnerBuilder(allocator, ownerSchema.id, ownerSchema.version);
    REQUIRE(clashOwnerBuilder.AddField(ownerSchema.subobjectRootField, WireType::U32,
                                       rootValue.View()));
    auto clashOwner = clashOwnerBuilder.Build();
    REQUIRE(clashOwner);
    const test::graph::Node clash[] = {
        node(test::graph::NodeKindObject, ownerSchema.id, 0, {}, clashOwner.Value().View()),
        node(test::graph::NodeKindObject, GeneratedType<SubobjectScenePart>::Schema().id, 1, "arm",
             sceneRecord.Value().View())};
    CHECK(load(clash) == ErrorCode::AlreadyExists);

    // NodeTable 없이(writeNodeTable 거짓) 소유 객체와 선언 subobject를 함께 저장할 수 없다.
    RootRef<Object> owner = fixture.SpawnOwner();
    REQUIRE(!owner.Handle().IsNull());
    ObjectGraphSaveOptions options;
    options.externals = GraphExternalPolicy::Include;
    const ObjectHandle set[] = {owner.Handle()};
    auto saved = SaveObjectGraphSet(allocator, fixture.registry, fixture.access, set, options);
    CHECK(!saved && saved.Error() == ErrorCode::InvalidArgument);
}

TEST(DefaultSubobject_RecordIsDeterministic) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto owner = fixture.types.Acquire(TypeIdOf<SubobjectOwner>());
    auto scene = fixture.types.Acquire(TypeIdOf<SubobjectScenePart>());
    auto part = fixture.types.Acquire(TypeIdOf<SubobjectPart>());
    REQUIRE(owner && scene && part);
    // 소유 클래스 표와 같은 수의 레코드를 두 벌 대조로 만들고 타입 레코드에 게시한다(두 번째 조회는
    // 같은 byte).
    auto entries = AcquireSubobjectDefaults(owner.Value(), allocator);
    REQUIRE(entries);
    REQUIRE(entries.Value().Size() == 3);
    auto again = AcquireSubobjectDefaults(owner.Value(), allocator);
    REQUIRE(again);
    CHECK(entries.Value().Data() == again.Value().Data());
    auto sceneDefaults = AcquireClassDefaults(scene.Value(), allocator);
    auto partDefaults = AcquireClassDefaults(part.Value(), allocator);
    REQUIRE(sceneDefaults && partDefaults);
    const auto same = [](Span<const uint8> left, Span<const uint8> right) noexcept {
        return test::graph::SameBytes(left, right);
    };
    // body·arm은 hook이 덮어 클래스 레코드와 다르고, 덮지 않은 plain은 클래스 레코드와 같다.
    const auto editor = ClassDefaultsConfiguration::Editor;
    CHECK(!same(entries.Value()[0].Record(editor), sceneDefaults.Value()->Record(editor)));
    CHECK(!same(entries.Value()[1].Record(editor), sceneDefaults.Value()->Record(editor)));
    CHECK(same(entries.Value()[2].Record(editor), partDefaults.Value()->Record(editor)));
}

TEST(DefaultSubobject_RevertedHookValueIsSaved) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    RootRef<Object> owner = fixture.SpawnOwner();
    REQUIRE(!owner.Handle().IsNull());
    const Fixture::View before = fixture.Read(owner.Handle());
    // body를 클래스 기본값(0)으로 되돌린다 — subobject 기본값(1)과 다르므로 차이 쓰기가 남겨야 한다
    // (클래스 레코드를 기준으로 쓰면 생략되어 복원이 hook 값 1을 다시 준다).
    {
        auto body = fixture.registry.ResolveForWrite<SubobjectPart>(fixture.access, before.body);
        REQUIRE(body);
        body.Value().Get().Value()->count = 0;
    }

    ObjectGraphSaveOptions options;
    options.baseline = GraphBaseline::Editor;
    auto bytes =
        SaveObjectGraph(allocator, fixture.registry, fixture.access, owner.Handle(), options);
    REQUIRE(bytes);
    auto loaded = LoadObjectGraph(allocator, fixture.registry, fixture.types, fixture.access,
                                  bytes.Value().View());
    REQUIRE(loaded);
    const Fixture::View after = fixture.Read(loaded.Value().Handle());
    CHECK(fixture.CountOf(after.body) == 0);
    CHECK(fixture.CountOf(after.arm) == 2);
}

TEST(DefaultSubobject_NewClassSubobjectAppearsOnLoad) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    // 클래스에 plain이 생기기 전에 저장한 것처럼 body·arm 항목만 있는 그래프다.
    const TypeSchema& ownerSchema = GeneratedType<SubobjectOwner>::Schema();
    RecordBuilder ownerBuilder(allocator, ownerSchema.id, ownerSchema.version);
    RecordBuilder sceneBuilder(allocator, GeneratedType<SubobjectScenePart>::Schema().id,
                               GeneratedType<SubobjectScenePart>::Schema().version);
    auto ownerRecord = ownerBuilder.Build();
    auto sceneRecord = sceneBuilder.Build();
    REQUIRE(ownerRecord && sceneRecord);
    test::graph::Node nodes[] = {{ownerSchema.id, 0, {}, ownerRecord.Value().View()},
                                 {ownerSchema.subobjects[0].id, 1, {}, sceneRecord.Value().View()},
                                 {ownerSchema.subobjects[1].id, 1, {}, sceneRecord.Value().View()}};
    nodes[1].kind = test::graph::NodeKindDeclaredSubobject;
    nodes[2].kind = test::graph::NodeKindDeclaredSubobject;
    auto bytes = test::graph::Build(allocator, nodes);
    REQUIRE(bytes);
    auto loaded = LoadObjectGraph(allocator, fixture.registry, fixture.types, fixture.access,
                                  bytes.Value().View());
    REQUIRE(loaded);
    const Fixture::View after = fixture.Read(loaded.Value().Handle());
    // 그래프에 없던 plain도 만들어져 목록에 든다.
    CHECK(!after.plain.IsNull() && fixture.IsClassSubobject(after.plain));
    CHECK(after.parts == 3 && after.root == after.body);
}

// 노드 삭제 표지(Docs/Design/Prefab 13.5절 PF4b): 실행 중 더한 부품 노드를 표지하면 소유 목록에
// null로 남지 않고(선언 subobject 셋만), 선언 subobject 노드를 직접 표지하면 InvalidArgument다.
TEST(DefaultSubobject_SkipNodesDropsListElement) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    RootRef<Object> owner = fixture.SpawnOwner();
    REQUIRE(!owner.Handle().IsNull());
    auto extra = fixture.registry.NewObject<SubobjectPart>(
        fixture.access, TypeIdOf<SubobjectPart>(), owner.Handle(), "extra");
    REQUIRE(extra);
    {
        auto view =
            fixture.registry.ResolveForWrite<SubobjectOwner>(fixture.access, owner.Handle());
        REQUIRE(view);
        REQUIRE(fixture.registry.AddReference(fixture.access, owner.Handle(),
                                              view.Value().Get().Value()->parts,
                                              extra.Value().Handle()));
    }

    auto bytes = SaveObjectGraph(allocator, fixture.registry, fixture.access, owner.Handle());
    REQUIRE(bytes);
    // 노드 요약으로 더한 부품과 선언 subobject 노드 번호를 찾는다.
    usize count = 0;
    usize extraNode = MaxSize;
    usize declaredNode = MaxSize;
    {
        ObjectGraphStage stage(allocator, fixture.registry, fixture.types, fixture.access);
        ObjectGraphInput input;
        input.bytes = bytes.Value().View();
        REQUIRE(stage.Validate(input));
        count = stage.NodeCount();
        for (usize node = 1; node < count; ++node) {
            auto summary = stage.NodeSummary(node);
            REQUIRE(summary);
            if (summary.Value().declaredSubobject) {
                declaredNode = node;
            } else {
                extraNode = node;
            }
        }
    }

    REQUIRE(extraNode != MaxSize && declaredNode != MaxSize);
    Array<uint8> skip(allocator);
    REQUIRE(skip.TryResize(count));
    skip[declaredNode] = 1;
    ObjectGraphLoadOptions options;
    options.skipNodes = skip.View();
    CHECK(LoadObjectGraph(allocator, fixture.registry, fixture.types, fixture.access,
                          bytes.Value().View(), options)
              .Error() == ErrorCode::InvalidArgument);
    skip[declaredNode] = 0;
    skip[extraNode] = 1;
    auto loaded = LoadObjectGraph(allocator, fixture.registry, fixture.types, fixture.access,
                                  bytes.Value().View(), options);
    REQUIRE(loaded);
    const Fixture::View after = fixture.Read(loaded.Value().Handle());
    CHECK(after.parts == 3 && fixture.IsClassSubobject(after.lastPart));
    CHECK(!fixture.registry.FindChild(fixture.access, loaded.Value().Handle(), "extra"));
}

TEST(DefaultSubobject_CookedBaselineRoundTrip) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    RootRef<Object> owner = fixture.SpawnOwner();
    REQUIRE(!owner.Handle().IsNull());
    {
        auto arm = fixture.registry.ResolveForWrite<SubobjectPart>(
            fixture.access, fixture.Read(owner.Handle()).arm);
        REQUIRE(arm);
        arm.Value().Get().Value()->count = 9;
    }

    // Cooked 구성 기준(subobject 기본값 레코드의 cooked Record)으로도 값이 지켜진다.
    ObjectGraphSaveOptions options;
    options.baseline = GraphBaseline::Cooked;
    options.policy.excludedFlags = static_cast<uint32>(FieldFlags::EditorOnly);
    auto bytes =
        SaveObjectGraph(allocator, fixture.registry, fixture.access, owner.Handle(), options);
    REQUIRE(bytes);
    auto loaded = LoadObjectGraph(allocator, fixture.registry, fixture.types, fixture.access,
                                  bytes.Value().View());
    REQUIRE(loaded);
    const Fixture::View after = fixture.Read(loaded.Value().Handle());
    CHECK(fixture.CountOf(after.arm) == 9 && fixture.CountOf(after.body) == 1);
    CHECK(after.parts == 3 && after.root == after.body);
}

// NodeTable 없이 저장하면서 배열을 주면 선언 subobject의 id를 노드 순서로 받는다. 패키지처럼 노드
// 표를 밖에 두는 저장이 쓴다. 받은 id로 만든 노드 표로 읽으면 NodeTable로 읽은 것과 같다.
TEST(DefaultSubobject_IdsGoToTheCallerWithoutNodeTable) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    RootRef<Object> owner = fixture.SpawnOwner();
    REQUIRE(!owner.Handle().IsNull());
    const Fixture::View before = fixture.Read(owner.Handle());
    {
        auto arm = fixture.registry.ResolveForWrite<SubobjectPart>(fixture.access, before.arm);
        REQUIRE(arm);
        arm.Value().Get().Value()->count = 7;
    }

    const ObjectHandle set[] = {owner.Handle(), before.body, before.arm, before.plain};
    Array<Guid> ids(allocator);
    REQUIRE(ids.TryPushBack(Guid{9, 9}));
    ObjectGraphSaveOptions options;
    options.declaredSubobjects = &ids;
    auto saved = SaveObjectGraphSet(allocator, fixture.registry, fixture.access, set, options);
    REQUIRE(saved);
    const TypeSchema& ownerSchema = GeneratedType<SubobjectOwner>::Schema();
    REQUIRE(ids.Size() == 4 && saved.Value().Nodes().Size() == 4);
    CHECK(ids[0] == Guid{});
    for (usize index = 0; index < 3; ++index) {
        CHECK(ids[index + 1] == ownerSchema.subobjects[index].id);
    }

    // NodeTable을 함께 쓰는 저장도 같은 id를 준다.
    Array<Guid> withTable(allocator);
    ObjectGraphSaveOptions table;
    table.writeNodeTable = true;
    table.declaredSubobjects = &withTable;
    REQUIRE(SaveObjectGraphSet(allocator, fixture.registry, fixture.access, set, table));
    REQUIRE(withTable.Size() == 4);
    for (usize index = 0; index < 4; ++index) {
        CHECK(withTable[index] == ids[index]);
    }

    // 참조만 저장은 노드의 종류를 가리지 않으므로 함께 쓰지 못한다. 실패해도 앞의 값을 남기지
    // 않는다.
    ObjectGraphSaveOptions only = options;
    only.referencesOnly = true;
    CHECK(SaveObjectGraphSet(allocator, fixture.registry, fixture.access, set, only).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(ids.IsEmpty());

    GraphNodeDesc nodes[4];
    nodes[0].type = TypeIdOf<SubobjectOwner>();
    for (usize index = 0; index < 3; ++index) {
        nodes[index + 1].type = ownerSchema.subobjects[index].type;
        nodes[index + 1].outer = 1;
        // 이름은 지금 클래스가 정한다.
        nodes[index + 1].name = "stored";
        nodes[index + 1].subobjectId = withTable[index + 1];
    }

    const auto load = [&](Span<const GraphNodeDesc> described, RootRef<Object>& root) noexcept {
        ObjectGraphStage stage(allocator, fixture.registry, fixture.types, fixture.access);
        ObjectGraphInput input;
        input.bytes = saved.Value().Bytes();
        input.nodes = described;
        if (auto valid = stage.Validate(input); !valid) {
            return valid.Error();
        }

        ConstructionContext transaction(fixture.registry, fixture.access);
        if (auto created = stage.CreateObjects(transaction); !created) {
            return created.Error();
        }

        if (auto applied = stage.ApplyFields(transaction, {}); !applied) {
            return applied.Error();
        }

        auto committed = transaction.Commit();
        if (!committed) {
            return committed.Error();
        }

        root = Move(committed.Value());
        return ErrorCode::None;
    };
    RootRef<Object> loaded;
    REQUIRE(load(nodes, loaded) == ErrorCode::None);
    const Fixture::View after = fixture.Read(loaded.Handle());
    CHECK(after.parts == 3 && after.root == after.body);
    CHECK(fixture.IsClassSubobject(after.arm) && fixture.CountOf(after.arm) == 7);
    CHECK(fixture.CountOf(after.body) == 1);
    CHECK(!fixture.registry.FindChild(fixture.access, loaded.Handle(), "stored"));

    // 표에 적힌 타입이 Record의 타입과 다르면 손상이다.
    RootRef<Object> refused;
    nodes[1].type = TypeIdOf<SubobjectPart>();
    CHECK(load(nodes, refused) == ErrorCode::CorruptData);
    nodes[1].type = ownerSchema.subobjects[0].type;
    // 소유 노드가 선언 subobject다.
    nodes[2].outer = 2;
    CHECK(load(nodes, refused) == ErrorCode::CorruptData);
    nodes[2].outer = 0;
    CHECK(load(nodes, refused) == ErrorCode::CorruptData);
    nodes[2].outer = 1;
    // 클래스의 표에 없는 id다.
    nodes[2].subobjectId = Guid{9, 9};
    CHECK(load(nodes, refused) == ErrorCode::InvalidArgument);
}

} // namespace declared_subobject_graph_tests_file
