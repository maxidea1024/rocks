#include <Core/Memory/SystemAllocator.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <ReflectionTestFixtures/ClassFlagFixture.generated.h>
#include <TestSupport/Test.h>

// 노드 삭제 표지 시험이다(ObjectGraphLoadOptions::skipNodes — Docs/Design/Prefab/
// 10-Pf4Override.ko.md 13.5절 PF4b, P4-D5). 그래프: R(root, ClassFlagHolder — strong = H2, needed =
// H1),
// X(outer R), C(outer X), H1(outer R, needed = X: Required 단일 참조), H2(outer R, strong·weak = X,
// needed = R). X를 표지하면 X·C(Outer)만 빠지고 H1은 남는다(Required로 번지지 않는다 — needed
// null은 Required 검사가 RequiredMissing으로 진단한다). 건너뛰기 진단은 없다. 단계형 복원은 노드
// 1 표지를 받는다.
using namespace rocks;
using reflection_fixture::ClassFlagHolder;
using reflection_fixture::KindBase;
namespace skip_nodes_graph_tests_file {

namespace {

// 노드 번호다(저장 순서 — H2는 4번).
constexpr usize NodeR = 0;
constexpr usize NodeX = 1;
constexpr usize NodeC = 2;
constexpr usize NodeH1 = 3;
constexpr usize NodeH2 = 4;
constexpr usize NodeCount = 5;

// 건너뛰기·Required 진단을 센다.
class Diagnostics final : public FieldCodecHooks {
public:
    Result<void> Report(const FieldDiagnostic& diagnostic) noexcept override {
        skipped += diagnostic.kind == FieldDiagnosticKind::UnknownNodeSkipped ? 1 : 0;
        missing += diagnostic.kind == FieldDiagnosticKind::RequiredMissing ? 1 : 0;
        return Result<void>::Success();
    }

    uint32 skipped = 0;
    uint32 missing = 0;
};

struct Scene {
    Scene() noexcept : types(allocator), registry(allocator, types, {0x534b4e44ull, 1}) {
        ready = GeneratedType<KindBase>::Register(types).IsOk() &&
                GeneratedType<ClassFlagHolder>::Register(types).IsOk();
    }

    ~Scene() noexcept {
        source = RootRef<Object>();
        CHECK(registry.Shutdown(registry.OwnerAccess()));
        CHECK(types.Shutdown());
    }

    bool SetStrong(ObjectHandle owner, ObjectRef<Object> ClassFlagHolder::* member,
                   ObjectHandle target) noexcept {
        const ObjectAccessContext access = registry.OwnerAccess();
        auto borrowed = registry.ResolveForWrite<ClassFlagHolder>(access, owner);
        if (!borrowed) {
            return false;
        }

        auto pointer = borrowed.Value().Get();
        return pointer &&
               registry.SetReference(access, owner, pointer.Value()->*member, target).IsOk();
    }

    bool SetWeak(ObjectHandle owner, ObjectHandle target) noexcept {
        auto borrowed = registry.ResolveForWrite<ClassFlagHolder>(registry.OwnerAccess(), owner);
        if (!borrowed) {
            return false;
        }

        auto pointer = borrowed.Value().Get();
        if (!pointer) {
            return false;
        }

        pointer.Value()->weak = WeakObjectRef<Object>(target);
        return true;
    }

    ObjectRef<Object> ClassFlagHolder::* Strong() const noexcept {
        return &ClassFlagHolder::strong;
    }

    ObjectRef<Object> ClassFlagHolder::* Needed() const noexcept {
        return &ClassFlagHolder::needed;
    }

    // 위 그래프를 NodeTable 그래프로 저장한다.
    bool Save(Array<uint8>& bytes) noexcept {
        const ObjectAccessContext access = registry.OwnerAccess();
        ConstructionContext transaction(registry, access);
        const TypeId type = TypeIdOf<ClassFlagHolder>();
        auto root = transaction.Create<ClassFlagHolder>(type);
        if (!root) {
            return false;
        }

        auto x = transaction.Create<ClassFlagHolder>(type, root.Value(), "X");
        auto c = x ? transaction.Create<ClassFlagHolder>(type, x.Value(), "C")
                   : Result<ObjectHandle>::Failure(x.Error());
        auto h1 = transaction.Create<ClassFlagHolder>(type, root.Value(), "H1");
        auto h2 = transaction.Create<ClassFlagHolder>(type, root.Value(), "H2");
        if (!x || !c || !h1 || !h2) {
            return false;
        }

        auto committed = transaction.Commit();
        if (!committed) {
            return false;
        }

        source = Move(committed.Value());
        const ObjectHandle r = source.Handle();
        if (!SetStrong(r, Strong(), h2.Value()) || !SetStrong(r, Needed(), h1.Value()) ||
            !SetStrong(x.Value(), Needed(), r) || !SetStrong(c.Value(), Needed(), r) ||
            !SetStrong(h1.Value(), Needed(), x.Value()) ||
            !SetStrong(h2.Value(), Strong(), x.Value()) || !SetWeak(h2.Value(), x.Value()) ||
            !SetStrong(h2.Value(), Needed(), r)) {
            return false;
        }

        ObjectGraphSaveOptions options;
        options.writeNodeTable = true;
        const ObjectHandle nodes[] = {r, x.Value(), c.Value(), h1.Value(), h2.Value()};
        auto saved = SaveObjectGraphSet(allocator, registry, access, nodes, options);
        if (!saved) {
            return false;
        }

        bytes = saved.Value().TakeBytes();
        return true;
    }

    // 두 outermost 객체 A(자식 Ac)와 B(strong = Ac, needed = B)를 NodeTable 그래프로 저장한다(노드
    // A, Ac, B).
    bool SaveTwoRoots(Array<uint8>& bytes) noexcept {
        const ObjectAccessContext access = registry.OwnerAccess();
        const TypeId type = TypeIdOf<ClassFlagHolder>();
        auto a = registry.NewObject<ClassFlagHolder>(access, type, {}, {});
        auto b = registry.NewObject<ClassFlagHolder>(access, type, {}, {});
        if (!a || !b) {
            return false;
        }

        auto ac = registry.NewObject<ClassFlagHolder>(access, type, a.Value().Handle(), "Ac");
        if (!ac) {
            return false;
        }

        const ObjectHandle first = a.Value().Handle();
        const ObjectHandle child = ac.Value().Handle();
        const ObjectHandle second = b.Value().Handle();
        if (!SetStrong(first, Needed(), first) || !SetStrong(child, Needed(), first) ||
            !SetStrong(second, Strong(), child) || !SetStrong(second, Needed(), second)) {
            return false;
        }

        ObjectGraphSaveOptions options;
        options.writeNodeTable = true;
        const ObjectHandle nodes[] = {first, child, second};
        auto saved = SaveObjectGraphSet(allocator, registry, access, nodes, options);
        if (!saved) {
            return false;
        }

        bytes = saved.Value().TakeBytes();
        return true;
    }

    // handle 객체의 참조 값 사본이다(ok = 읽음).
    struct Links {
        bool ok = false;
        ObjectHandle strong;
        ObjectHandle weak;
        ObjectHandle needed;
    };

    Links Read(ObjectHandle handle) noexcept {
        Links links;
        auto resolved = registry.Resolve<ClassFlagHolder>(registry.OwnerAccess(), handle);
        if (!resolved) {
            return links;
        }

        auto pointer = resolved.Value().Get();
        if (!pointer) {
            return links;
        }

        links.ok = true;
        links.strong = pointer.Value()->strong.Handle();
        links.weak = pointer.Value()->weak.Handle();
        links.needed = pointer.Value()->needed.Handle();
        return links;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ObjectRegistry registry;
    RootRef<Object> source;
    bool ready = false;
};

} // namespace

TEST(ObjectGraph_SkipNodesOuterCascadeOnly) {
    Scene scene;
    REQUIRE(scene.ready);
    Array<uint8> bytes(scene.allocator);
    REQUIRE(scene.Save(bytes));
    const ObjectAccessContext access = scene.registry.OwnerAccess();
    uint8 skip[NodeCount] = {};

    // 길이가 노드 수와 다르면, 편의 복원의 노드 1 표지는 InvalidArgument다.
    {
        ObjectGraphLoadOptions options;
        options.skipNodes = Span<const uint8>(skip, NodeCount - 1);
        CHECK(LoadObjectGraph(scene.allocator, scene.registry, scene.types, access, bytes.View(),
                              options)
                  .Error() == ErrorCode::InvalidArgument);
        skip[NodeR] = 1;
        options.skipNodes = skip;
        CHECK(LoadObjectGraph(scene.allocator, scene.registry, scene.types, access, bytes.View(),
                              options)
                  .Error() == ErrorCode::InvalidArgument);
        skip[NodeR] = 0;
    }

    // X 표지: X·C만 빠진다. H1은 남고 needed는 null(RequiredMissing 하나), H2의 strong·weak는
    // null이며 건너뛰기 진단은 없다.
    skip[NodeX] = 1;
    Diagnostics diagnostics;
    ObjectGraphLoadOptions options;
    options.skipNodes = skip;
    options.hooks = &diagnostics;
    auto loaded = LoadObjectGraph(scene.allocator, scene.registry, scene.types, access,
                                  bytes.View(), options);
    REQUIRE(loaded);
    CHECK(diagnostics.skipped == 0 && diagnostics.missing == 1);
    const ObjectHandle root = loaded.Value().Handle();
    CHECK(!scene.registry.FindChild(access, root, "X"));
    auto h1 = scene.registry.FindChild(access, root, "H1");
    auto h2 = scene.registry.FindChild(access, root, "H2");
    REQUIRE(h1 && h2);
    const Scene::Links first = scene.Read(h1.Value());
    REQUIRE(first.ok);
    CHECK(first.needed.IsNull());
    const Scene::Links second = scene.Read(h2.Value());
    REQUIRE(second.ok);
    CHECK(second.strong.IsNull() && second.weak.IsNull());
    CHECK(second.needed == root);
    // 루트는 그대로 H2를 가리킨다.
    const Scene::Links top = scene.Read(root);
    REQUIRE(top.ok);
    CHECK(top.strong == h2.Value());

    // H1도 표지하면 H1은 없고 R의 needed가 null이다(RequiredMissing 하나 — 삭제는 R로 번지지
    // 않는다). 선언 subobject가 없는 그래프라 C 같은 Outer 자손을 직접 표지해도 된다(합집합).
    skip[NodeH1] = 1;
    skip[NodeC] = 1;
    Diagnostics clean;
    options.hooks = &clean;
    auto pruned = LoadObjectGraph(scene.allocator, scene.registry, scene.types, access,
                                  bytes.View(), options);
    REQUIRE(pruned);
    CHECK(clean.skipped == 0 && clean.missing == 1);
    CHECK(!scene.registry.FindChild(access, pruned.Value().Handle(), "H1"));
    CHECK(scene.registry.FindChild(access, pruned.Value().Handle(), "H2"));
}

// 단계형 복원은 노드 1 표지를 받는다: 노드 1과 그 Outer 자손은 만들지 않고(Nodes() 자리 null,
// 요약은 skipped·removed), 그것을 가리키던 값은 null이며 남은 노드를 root로 Commit한다.
TEST(ObjectGraph_SkipFirstNodeStaged) {
    Scene scene;
    REQUIRE(scene.ready);
    Array<uint8> bytes(scene.allocator);
    REQUIRE(scene.SaveTwoRoots(bytes));
    const ObjectAccessContext access = scene.registry.OwnerAccess();
    const uint8 skip[] = {1, 0, 0};
    ObjectGraphLoadOptions options;
    options.skipNodes = skip;
    ObjectGraphStage stage(scene.allocator, scene.registry, scene.types, access, options);
    ObjectGraphInput input;
    input.bytes = bytes.View();
    REQUIRE(stage.Validate(input));
    for (usize node = 0; node < 2; ++node) {
        auto summary = stage.NodeSummary(node);
        REQUIRE(summary);
        CHECK(summary.Value().skipped && summary.Value().removed);
    }

    auto kept = stage.NodeSummary(2);
    REQUIRE(kept);
    CHECK(!kept.Value().skipped && !kept.Value().removed);
    ConstructionContext transaction(scene.registry, access);
    REQUIRE(stage.CreateObjects(transaction));
    REQUIRE(stage.ApplyFields(transaction));
    REQUIRE(stage.CheckRequired(transaction));
    CHECK(stage.Nodes()[0].IsNull() && stage.Nodes()[1].IsNull() && !stage.Nodes()[2].IsNull());
    const ObjectHandle roots[] = {stage.Nodes()[2]};
    RootRef<Object> held[1];
    REQUIRE(transaction.Commit(roots, held));
    // 이벤트 바인딩은 노드 1이 null이어도 된다(처음 만든 노드로 게시 여부를 본다).
    CHECK(stage.BindEvents());
    const Scene::Links survivor = scene.Read(held[0].Handle());
    REQUIRE(survivor.ok);
    CHECK(survivor.strong.IsNull());
    CHECK(survivor.needed == held[0].Handle());
}

// 노드 요약의 removedReferences는 남은 노드 값 중 삭제 노드(표지와 Outer 자손)를 가리키는 참조
// 수다: X 표지면 H1(needed) 하나, H2(strong·weak) 둘, R(H2·H1만 가리킨다)과 삭제된 X·C는 0이다.
TEST(ObjectGraph_SkipNodesCountsRemovedReferences) {
    Scene scene;
    REQUIRE(scene.ready);
    Array<uint8> bytes(scene.allocator);
    REQUIRE(scene.Save(bytes));
    const ObjectAccessContext access = scene.registry.OwnerAccess();
    uint8 skip[NodeCount] = {};
    skip[NodeX] = 1;
    ObjectGraphLoadOptions options;
    options.skipNodes = skip;
    ObjectGraphStage stage(scene.allocator, scene.registry, scene.types, access, options);
    ObjectGraphInput input;
    input.bytes = bytes.View();
    REQUIRE(stage.Validate(input));
    const uint32 expected[NodeCount] = {0, 0, 0, 1, 2};
    for (usize node = 0; node < NodeCount; ++node) {
        auto summary = stage.NodeSummary(node);
        REQUIRE(summary);
        CHECK(summary.Value().removedReferences == expected[node]);
    }

    // 표지가 없으면 모두 0이다.
    ObjectGraphStage plain(scene.allocator, scene.registry, scene.types, access, {});
    REQUIRE(plain.Validate(input));
    auto h2 = plain.NodeSummary(NodeH2);
    REQUIRE(h2);
    CHECK(h2.Value().removedReferences == 0);
}

} // namespace skip_nodes_graph_tests_file
