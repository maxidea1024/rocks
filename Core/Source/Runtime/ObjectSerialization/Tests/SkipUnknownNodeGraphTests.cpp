#include <Core/Memory/SystemAllocator.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <ReflectionTestFixtures/ClassFlagFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <TestSupport/Test.h>

// 모르는 노드 타입 건너뛰기 시험이다(ObjectGraphLoadOptions::skipUnknownNodeTypes —
// Docs/Design/LevelPackage 2.5절 LP9). 모든 fixture 타입을 등록한 Registry로 저장하고 WithinOuter를
// 등록하지 않은 Registry로 읽는다. 그래프: R(root, ClassFlagHolder — strong = H2, needed = H2),
// X(WithinOuter — outer R, 모르는 타입), C(ClassFlagHolder — outer X), H1(ClassFlagHolder — outer
// R, needed = X: Required 단일 참조), H2(ClassFlagHolder — outer R, strong·weak = X, needed = R).
// 켜면 X(타입)·C(Outer)·H1(Required 대상)을 건너뛰어 진단 셋이고, H2의 strong·weak는 null, R·H2는
// 그대로다. 끄면 NotFound, hooks 없이 켜면 InvalidArgument, 루트가 모르는 타입이면 NotFound다.
using namespace rocks;
using reflection_fixture::ClassFlagHolder;
using reflection_fixture::KindBase;
using reflection_fixture::WithinOuter;
namespace skip_unknown_node_graph_tests_file {

namespace {

// 건너뛰기 진단을 이유별로 센다.
class SkipDiagnostics final : public FieldCodecHooks {
public:
    Result<void> Report(const FieldDiagnostic& diagnostic) noexcept override {
        if (diagnostic.kind == FieldDiagnosticKind::UnknownNodeSkipped) {
            byType += diagnostic.value == UnknownNodeSkippedType ? 1 : 0;
            byOuter += diagnostic.value == UnknownNodeSkippedOuter ? 1 : 0;
            byRequired += diagnostic.value == UnknownNodeSkippedRequiredTarget ? 1 : 0;
            if (diagnostic.value == UnknownNodeSkippedType) {
                unknownType = diagnostic.objectType;
                unknownIndex = diagnostic.objectIndex;
            }
        }

        missing += diagnostic.kind == FieldDiagnosticKind::RequiredMissing ? 1 : 0;
        return Result<void>::Success();
    }

    uint32 byType = 0;
    uint32 byOuter = 0;
    uint32 byRequired = 0;
    uint32 missing = 0;
    TypeId unknownType{};
    uint32 unknownIndex = 0;
};

struct SkipScene {
    SkipScene() noexcept
        : sourceTypes(allocator), registration(sourceTypes, allocator), targetTypes(allocator),
          source(allocator, sourceTypes, {0x534b4950ull, 1}),
          target(allocator, targetTypes, {0x534b4950ull, 2}) {
        ready = generated::ReflectionTestFixtures::RegisterModuleTypes(registration).IsOk() &&
                GeneratedType<KindBase>::Register(targetTypes).IsOk() &&
                GeneratedType<ClassFlagHolder>::Register(targetTypes).IsOk();
    }

    ~SkipScene() noexcept {
        rootRef = RootRef<Object>();
        CHECK(source.Shutdown(source.OwnerAccess()));
        CHECK(target.Shutdown(target.OwnerAccess()));
        CHECK(registration.Unregister());
        CHECK(sourceTypes.Shutdown());
        CHECK(targetTypes.Shutdown());
    }

    // owner의 강한 참조 필드 member를 target으로 둔다(owner Borrow를 쥔 채).
    bool SetStrong(ObjectHandle owner, ObjectRef<Object> ClassFlagHolder::* member,
                   ObjectHandle target) noexcept {
        const ObjectAccessContext access = source.OwnerAccess();
        auto borrowed = source.ResolveForWrite<ClassFlagHolder>(access, owner);
        if (!borrowed) {
            return false;
        }

        auto pointer = borrowed.Value().Get();
        return pointer &&
               source.SetReference(access, owner, pointer.Value()->*member, target).IsOk();
    }

    bool SetWeak(ObjectHandle owner, ObjectHandle target) noexcept {
        auto borrowed = source.ResolveForWrite<ClassFlagHolder>(source.OwnerAccess(), owner);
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

    // 위 그래프를 만들어 NodeTable 그래프로 저장한다. unknownRoot면 루트가 WithinOuter 하나다.
    bool Save(Array<uint8>& bytes, bool unknownRoot = false) noexcept {
        const ObjectAccessContext access = source.OwnerAccess();
        ConstructionContext transaction(source, access);
        if (unknownRoot) {
            auto root = transaction.Create<WithinOuter>(TypeIdOf<WithinOuter>());
            auto committed =
                root ? transaction.Commit() : Result<RootRef<Object>>::Failure(root.Error());
            if (!committed) {
                return false;
            }

            ObjectGraphSaveOptions options;
            options.writeNodeTable = true;
            const ObjectHandle nodes[] = {committed.Value().Handle()};
            auto saved = SaveObjectGraphSet(allocator, source, access, nodes, options);
            if (!saved) {
                return false;
            }

            bytes = saved.Value().TakeBytes();
            return true;
        }

        auto root = transaction.Create<ClassFlagHolder>(TypeIdOf<ClassFlagHolder>());
        if (!root) {
            return false;
        }

        auto x = transaction.Create<WithinOuter>(TypeIdOf<WithinOuter>(), root.Value(), "X");
        auto c =
            x ? transaction.Create<ClassFlagHolder>(TypeIdOf<ClassFlagHolder>(), x.Value(), "C")
              : Result<ObjectHandle>::Failure(x.Error());
        auto h1 =
            transaction.Create<ClassFlagHolder>(TypeIdOf<ClassFlagHolder>(), root.Value(), "H1");
        auto h2 =
            transaction.Create<ClassFlagHolder>(TypeIdOf<ClassFlagHolder>(), root.Value(), "H2");
        if (!x || !c || !h1 || !h2) {
            return false;
        }

        auto committed = transaction.Commit();
        if (!committed) {
            return false;
        }

        rootRef = Move(committed.Value());
        const ObjectHandle r = rootRef.Handle();
        if (!SetStrong(r, &ClassFlagHolder::strong, h2.Value()) ||
            !SetStrong(r, &ClassFlagHolder::needed, h2.Value()) ||
            !SetStrong(c.Value(), &ClassFlagHolder::needed, r) ||
            !SetStrong(h1.Value(), &ClassFlagHolder::needed, x.Value()) ||
            !SetStrong(h2.Value(), &ClassFlagHolder::strong, x.Value()) ||
            !SetWeak(h2.Value(), x.Value()) ||
            !SetStrong(h2.Value(), &ClassFlagHolder::needed, r)) {
            return false;
        }

        ObjectGraphSaveOptions options;
        options.writeNodeTable = true;
        const ObjectHandle nodes[] = {r, x.Value(), c.Value(), h1.Value(), h2.Value()};
        auto saved = SaveObjectGraphSet(allocator, source, access, nodes, options);
        if (!saved) {
            return false;
        }

        bytes = saved.Value().TakeBytes();
        return true;
    }

    SystemAllocator allocator;
    TypeRegistry sourceTypes;
    ModuleRegistration registration;
    TypeRegistry targetTypes;
    ObjectRegistry source;
    ObjectRegistry target;
    RootRef<Object> rootRef;
    bool ready = false;
};

} // namespace

TEST(GraphSkipUnknown_SkipsTypeOuterAndRequiredTarget) {
    SkipScene scene;
    REQUIRE(scene.ready);
    Array<uint8> bytes(scene.allocator);
    REQUIRE(scene.Save(bytes));
    const ObjectAccessContext access = scene.target.OwnerAccess();

    // 끄면 NotFound, hooks 없이 켜면 InvalidArgument다.
    {
        ObjectGraphLoadOptions options;
        CHECK(LoadObjectGraph(scene.allocator, scene.target, scene.targetTypes, access,
                              bytes.View(), options)
                  .Error() == ErrorCode::NotFound);
        options.skipUnknownNodeTypes = true;
        CHECK(LoadObjectGraph(scene.allocator, scene.target, scene.targetTypes, access,
                              bytes.View(), options)
                  .Error() == ErrorCode::InvalidArgument);
    }

    SkipDiagnostics diagnostics;
    ObjectGraphLoadOptions options;
    options.skipUnknownNodeTypes = true;
    options.hooks = &diagnostics;
    auto loaded = LoadObjectGraph(scene.allocator, scene.target, scene.targetTypes, access,
                                  bytes.View(), options);
    REQUIRE(loaded);
    CHECK(diagnostics.byType == 1 && diagnostics.byOuter == 1 && diagnostics.byRequired == 1);
    CHECK(diagnostics.unknownType == TypeIdOf<WithinOuter>() && diagnostics.unknownIndex == 1);

    // R은 그대로 H2를 가리키고, H2의 strong·weak는 null, needed는 R이다.
    ObjectHandle h2{};
    {
        auto root = scene.target.Resolve<ClassFlagHolder>(access, loaded.Value().Handle());
        REQUIRE(root);
        h2 = root.Value().Get().Value()->strong.Handle();
        CHECK(!h2.IsNull() && root.Value().Get().Value()->needed.Handle() == h2);
    }

    auto holder = scene.target.Resolve<ClassFlagHolder>(access, h2);
    REQUIRE(holder);
    CHECK(holder.Value().Get().Value()->strong.Handle().IsNull());
    CHECK(holder.Value().Get().Value()->weak.Handle().IsNull());
    CHECK(holder.Value().Get().Value()->needed.Handle() == loaded.Value().Handle());
    // 건너뛴 H1·X·C는 없다.
    CHECK(!scene.target.FindChild(access, loaded.Value().Handle(), "H1"));
    CHECK(!scene.target.FindChild(access, loaded.Value().Handle(), "X"));
}

// 루트가 모르는 타입이면 건너뛸 수 없다(NotFound).
TEST(GraphSkipUnknown_RootCannotBeSkipped) {
    SkipScene scene;
    REQUIRE(scene.ready);
    Array<uint8> bytes(scene.allocator);
    REQUIRE(scene.Save(bytes, true));
    SkipDiagnostics diagnostics;
    ObjectGraphLoadOptions options;
    options.skipUnknownNodeTypes = true;
    options.hooks = &diagnostics;
    CHECK(LoadObjectGraph(scene.allocator, scene.target, scene.targetTypes,
                          scene.target.OwnerAccess(), bytes.View(), options)
              .Error() == ErrorCode::NotFound);
}

// 삭제 표지와 함께(Docs/Design/Prefab 13.5절 PF4b): R이 Required로 가리키는 H2를 삭제하면 LP9가
// 켜져 있어도 R로 번지지 않는다(번지면 루트라 NotFound) — R의 needed는 null로 RequiredMissing
// 하나이고, LP9 진단은 그대로 셋이며 삭제한 H2는 진단하지 않는다.
TEST(GraphSkipUnknown_RemovedTargetDoesNotCascade) {
    SkipScene scene;
    REQUIRE(scene.ready);
    Array<uint8> bytes(scene.allocator);
    REQUIRE(scene.Save(bytes));
    const uint8 skip[] = {0, 0, 0, 0, 1};
    SkipDiagnostics diagnostics;
    ObjectGraphLoadOptions options;
    options.skipUnknownNodeTypes = true;
    options.skipNodes = skip;
    options.hooks = &diagnostics;
    auto loaded = LoadObjectGraph(scene.allocator, scene.target, scene.targetTypes,
                                  scene.target.OwnerAccess(), bytes.View(), options);
    REQUIRE(loaded);
    CHECK(diagnostics.byType == 1 && diagnostics.byOuter == 1 && diagnostics.byRequired == 1);
    CHECK(diagnostics.missing == 1);
    auto root =
        scene.target.Resolve<ClassFlagHolder>(scene.target.OwnerAccess(), loaded.Value().Handle());
    REQUIRE(root);
    CHECK(root.Value().Get().Value()->strong.Handle().IsNull());
    CHECK(root.Value().Get().Value()->needed.Handle().IsNull());
}

} // namespace skip_unknown_node_graph_tests_file
