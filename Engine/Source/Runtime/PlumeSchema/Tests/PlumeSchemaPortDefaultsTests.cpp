#include <Base/Compiler.h>

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Core/Memory/SystemAllocator.h>
#include <Meta/GeneratedType.h>
#include <ObjectSerialization/StructRecord.h>
#include <Plume/PlumeDataPort.generated.h>
#include <Plume/PlumeEmitterVersion.generated.h>
#include <Plume/PlumeScriptVersion.generated.h>
#include <Plume/PlumeSystem.generated.h>
#include <PlumeSchema/PlumeCallNodeProperties.generated.h>
#include <PlumeSchema/PlumeCustomCodeNodeProperties.generated.h>
#include <PlumeSchema/PlumeInputNodeProperties.generated.h>
#include <PlumeSchema/PlumeNodeKind.h>
#include <PlumeSchema/PlumePortDefaults.h>
#include <PlumeSchema/PlumeSchemaModule.h>
#include <PlumeTestFixtures/PlumeFixtureOtherPort.generated.h>
#include <PlumeTestFixtures/PlumeFixturePort.generated.h>
#include <PlumeTestFixtures/PlumeFixturePorts.h>
#include <TestSupport/Test.h>

// PU8a 기본 포트 객체 표 시험이다(Docs/Design/Plume/09-DataPorts/09.7-Pu8aPortFoundation.ko.md
// 9.7.4·9.7.5·9.7.7절): 표 검사(진단 종류마다·하위 그래프 노드·정상 표)와 저장 왕복(그래프 주인
// 셋의 portDefaults, 시스템 포트 User 객체, Call 노드 functionVersion·specifiers).
namespace plume_schema_port_defaults_tests_file {

using namespace rocks;

#if ROCKS_WITH_EDITOR_DATA

namespace {

constexpr uint64 PortSystemPackageId = 0x9180;

Guid NodeId(uint64 value) noexcept {
    return Guid{0x504C554D45504454ull, value};
}

struct PortScene {
    PortScene() noexcept {
        (void)PlumeEnsureFixturePorts();
        ready = env.Ready() && RegisterPlumeSchemaTypes(env.modules).IsOk() &&
                RegisterPlumeTestFixturesTypes(env.modules).IsOk();
    }

    ObjectRegistry& Source() noexcept {
        return *env.source;
    }

    Name Of(StringView text) noexcept {
        auto name = env.names.TryIntern(text);
        return name ? name.Value() : Name{};
    }

    ObjectHandle NewSystem() noexcept {
        ObjectRegistry& registry = Source();
        auto made = NewPackage(registry, registry.OwnerAccess(),
                               asset_test::FixedId(PortSystemPackageId), PackageKind::Editor);
        if (!made) {
            return ObjectHandle{};
        }

        package = made.Value().Handle();
        packageRoot = Move(made.Value());
        return asset_test::Make<Asset>(registry, TypeIdOf<PlumeSystem>(), package, "");
    }

    template <class T>
    ObjectHandle NewInner(ObjectHandle outer, StringView name) noexcept {
        return asset_test::Make<Object>(Source(), TypeIdOf<T>(), outer, name);
    }

    template <class T>
    T* At(ObjectHandle handle) noexcept {
        return asset_test::Pointer<T>(Source(), handle);
    }

    template <class S>
    Array<uint8> Save(const S& value) noexcept {
        auto lease = env.types.AcquireValueType(GeneratedType<S>::Id(), TypeKind::Struct);
        if (!lease) {
            return Array<uint8>(env.allocator);
        }

        auto saved = SaveStructRecord(env.allocator, Source(), Source().OwnerAccess(),
                                      lease.Value(), &value);
        return saved ? Move(saved.Value()) : Array<uint8>(env.allocator);
    }

    // owner의 표에 원소 {node, port}를 더한다.
    template <class Owner>
    bool AddDefault(ObjectHandle owner, Guid node, ObjectHandle port) noexcept {
        ObjectRegistry& registry = Source();
        const auto access = registry.OwnerAccess();
        return asset_test::WithBorrow<Owner>(registry, owner, [&](Owner& value) noexcept {
            auto added = registry.AddElement(access, owner, value.portDefaults);
            if (!added) {
                return false;
            }

            PlumeGraphPortDefault& entry = value.portDefaults[added.Value()];
            entry.node = node;
            return port.IsNull() || registry
                                        .SetElementReference(access, owner, value.portDefaults,
                                                             added.Value(), entry.port, port)
                                        .IsOk();
        });
    }

    ObjectHandle RoundTrip() noexcept {
        Array<uint8> files[1] = {
            asset_test::Write(env.allocator, Source(), package, asset_test::EditorOptions())};
        if (files[0].IsEmpty()) {
            return ObjectHandle{};
        }

        ObjectHandle handles[1];
        if (!asset_test::LoadAll(env, *env.target, files, PackageKind::Editor, nullptr,
                                 Span<RootRef<Object>>(&loadedRoot, 1), handles)) {
            return ObjectHandle{};
        }

        loadedPackage = handles[0];
        auto found = env.target->FindObject(env.target->OwnerAccess(), handles[0], StringView());
        return found ? found.Value() : ObjectHandle{};
    }

    template <class T>
    T* Loaded(ObjectHandle handle) noexcept {
        return asset_test::Pointer<T>(*env.target, handle);
    }

    ObjectHandle LoadedInner(StringView path) noexcept {
        auto found = env.target->FindObject(env.target->OwnerAccess(), loadedPackage, path);
        return found ? found.Value() : ObjectHandle{};
    }

    asset_test::AssetEnv env;
    ObjectHandle package;
    RootRef<Package> packageRoot;
    ObjectHandle loadedPackage;
    RootRef<Object> loadedRoot;
    bool ready = false;
};

// 시험 그래프 노드를 graph에 더한다.
bool AddNode(PortScene& scene, nodegraph::Graph& graph, Guid id, PlumeNodeKind kind,
             Array<uint8> properties) noexcept {
    nodegraph::GraphNode node(scene.env.allocator);
    node.id = id;
    node.type = scene.Of(PlumeNodeTypeName(kind));
    node.typeSchemaVersion = 1;
    node.properties.bytes = Move(properties);
    return !node.properties.bytes.IsEmpty() && graph.nodes.TryPushBack(Move(node)).IsOk();
}

bool AddInput(PortScene& scene, nodegraph::Graph& graph, Guid id, StringView type) noexcept {
    PlumeInputNodeProperties properties(scene.Source().ObjectAllocator());
    properties.name = scene.Of("Port");
    properties.type = scene.Of(type);
    return AddNode(scene, graph, id, PlumeNodeKind::Input, scene.Save(properties));
}

// 문서: 주 그래프(포트 Input 셋·float Input·dataPort Input·사용자 코드)와 하위 그래프(포트 Input).
bool BuildGraph(PortScene& scene, nodegraph::GraphDocument& document) noexcept {
    document.domain = scene.Of(PlumeSchemaDomainName);
    document.mainGraph = NodeId(100);
    nodegraph::Graph main(scene.env.allocator);
    main.id = NodeId(100);
    nodegraph::Graph collapsed(scene.env.allocator);
    collapsed.id = NodeId(101);
    collapsed.role = nodegraph::GraphRole::Collapsed;
    PlumeCustomCodeNodeProperties code(scene.Source().ObjectAllocator());
    const bool built =
        AddInput(scene, main, NodeId(1), "PlumeFixturePort") &&
        AddInput(scene, main, NodeId(2), "float") && AddInput(scene, main, NodeId(3), "dataPort") &&
        AddInput(scene, main, NodeId(4), "PlumeFixturePort") &&
        AddInput(scene, main, NodeId(5), "PlumeFixturePort") &&
        AddNode(scene, main, NodeId(6), PlumeNodeKind::CustomCode, scene.Save(code)) &&
        AddInput(scene, collapsed, NodeId(7), "PlumeFixturePort");
    return built && document.graphs.TryPushBack(Move(main)).IsOk() &&
           document.graphs.TryPushBack(Move(collapsed)).IsOk();
}

} // namespace

TEST(Plume_PortDefaultsCheck) {
    PortScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle system = scene.NewSystem();
    REQUIRE(!system.IsNull());
    const ObjectHandle portA = scene.NewInner<PlumeFixturePort>(system, "PortA");
    const ObjectHandle portB = scene.NewInner<PlumeFixtureOtherPort>(system, "PortB");
    REQUIRE((!portA.IsNull() && !portB.IsNull()));
    REQUIRE(BuildGraph(scene, scene.At<PlumeSystem>(system)->graph));

    // 정상 원소 둘(주 그래프·하위 그래프 노드) 뒤에 진단 종류마다 하나.
    REQUIRE(scene.AddDefault<PlumeSystem>(system, NodeId(1), portA));
    REQUIRE(scene.AddDefault<PlumeSystem>(system, NodeId(7), portA));
    REQUIRE(scene.AddDefault<PlumeSystem>(system, NodeId(99), portA));
    REQUIRE(scene.AddDefault<PlumeSystem>(system, NodeId(6), portA));
    REQUIRE(scene.AddDefault<PlumeSystem>(system, NodeId(2), portA));
    REQUIRE(scene.AddDefault<PlumeSystem>(system, NodeId(3), portA));
    REQUIRE(scene.AddDefault<PlumeSystem>(system, NodeId(1), portA));
    REQUIRE(scene.AddDefault<PlumeSystem>(system, NodeId(4), ObjectHandle{}));
    REQUIRE(scene.AddDefault<PlumeSystem>(system, NodeId(5), portB));

    const PlumeSystem* value = scene.At<PlumeSystem>(system);
    REQUIRE(value != nullptr);
    Array<PlumePortDefaultIssue> issues(scene.env.allocator);
    REQUIRE(PlumeCheckPortDefaults(value->graph, value->portDefaults, scene.Source(), issues));
    const PlumePortDefaultIssueKind expected[] = {
        PlumePortDefaultIssueKind::NodeMissing,  PlumePortDefaultIssueKind::NotInput,
        PlumePortDefaultIssueKind::NotPortType,  PlumePortDefaultIssueKind::NotPortType,
        PlumePortDefaultIssueKind::Duplicate,    PlumePortDefaultIssueKind::Null,
        PlumePortDefaultIssueKind::ClassMismatch};
    REQUIRE(issues.Size() == 7);
    for (usize index = 0; index < issues.Size(); ++index) {
        CHECK(issues[index].index == index + 2);
        CHECK(issues[index].kind == expected[index]);
        CHECK(issues[index].node == value->portDefaults[index + 2].node);
    }

    // 정상 표는 진단이 없다(새 시스템에 앞 두 원소만).
    PortScene clean;
    REQUIRE(clean.ready);
    const ObjectHandle cleanSystem = clean.NewSystem();
    const ObjectHandle cleanPort = clean.NewInner<PlumeFixturePort>(cleanSystem, "PortA");
    REQUIRE((!cleanSystem.IsNull() && !cleanPort.IsNull()));
    REQUIRE(BuildGraph(clean, clean.At<PlumeSystem>(cleanSystem)->graph));
    REQUIRE(clean.AddDefault<PlumeSystem>(cleanSystem, NodeId(1), cleanPort));
    REQUIRE(clean.AddDefault<PlumeSystem>(cleanSystem, NodeId(7), cleanPort));
    const PlumeSystem* cleanValue = clean.At<PlumeSystem>(cleanSystem);
    Array<PlumePortDefaultIssue> none(clean.env.allocator);
    REQUIRE(
        PlumeCheckPortDefaults(cleanValue->graph, cleanValue->portDefaults, clean.Source(), none));
    CHECK(none.IsEmpty());
}

TEST(Plume_PortDefaultsRoundTrip) {
    PortScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle system = scene.NewSystem();
    REQUIRE(!system.IsNull());
    const ObjectHandle portA = scene.NewInner<PlumeFixturePort>(system, "PortA");
    const ObjectHandle user = scene.NewInner<PlumeFixturePort>(system, "UserPort");
    const ObjectHandle emitterVersion = scene.NewInner<PlumeEmitterVersion>(system, "Emitter");
    const ObjectHandle scriptVersion = scene.NewInner<PlumeScriptVersion>(system, "Script");
    REQUIRE(
        (!portA.IsNull() && !user.IsNull() && !emitterVersion.IsNull() && !scriptVersion.IsNull()));
    const ObjectHandle emitterPort = scene.NewInner<PlumeFixturePort>(emitterVersion, "Port");
    const ObjectHandle scriptPort = scene.NewInner<PlumeFixtureOtherPort>(scriptVersion, "Port");
    REQUIRE((!emitterPort.IsNull() && !scriptPort.IsNull()));
    scene.At<PlumeFixturePort>(portA)->scale = 3.5f;
    scene.At<PlumeFixturePort>(user)->scale = 0.25f;
    scene.At<PlumeFixturePort>(emitterPort)->scale = 8.0f;

    // 시스템 그래프에 포트 함수 호출 노드(판·specifier)를 더한다.
    PlumeSystem* value = scene.At<PlumeSystem>(system);
    REQUIRE(BuildGraph(scene, value->graph));
    PlumeCallNodeProperties call(scene.Source().ObjectAllocator());
    call.portType = scene.Of("PlumeFixturePort");
    call.function = scene.Of("Tagged");
    call.functionVersion = 3;
    PlumePortSpecifierValue mode;
    mode.key = scene.Of("Mode");
    mode.value = scene.Of("Step");
    REQUIRE(call.specifiers.TryPushBack(mode));
    REQUIRE(
        AddNode(scene, value->graph.graphs[0], NodeId(8), PlumeNodeKind::Call, scene.Save(call)));

    REQUIRE(scene.AddDefault<PlumeSystem>(system, NodeId(1), portA));
    REQUIRE(scene.AddDefault<PlumeSystem>(system, NodeId(7), portA));
    REQUIRE(scene.AddDefault<PlumeEmitterVersion>(emitterVersion, NodeId(1), emitterPort));
    REQUIRE(scene.AddDefault<PlumeScriptVersion>(scriptVersion, NodeId(2), scriptPort));
    REQUIRE(asset_test::WithBorrow<PlumeSystem>(
        scene.Source(), system, [&](PlumeSystem& owner) noexcept {
            return scene.Source()
                .AddReference(scene.Source().OwnerAccess(), system, owner.userParameterObjects,
                              user)
                .IsOk();
        }));

    const ObjectHandle loaded = scene.RoundTrip();
    REQUIRE(!loaded.IsNull());
    const PlumeSystem* copy = scene.Loaded<PlumeSystem>(loaded);
    REQUIRE(copy != nullptr);
    REQUIRE(copy->portDefaults.Size() == 2);
    CHECK(copy->portDefaults[0].node == NodeId(1));
    CHECK(copy->portDefaults[1].node == NodeId(7));
    CHECK(copy->portDefaults[0].port.Handle() == scene.LoadedInner("PortA"));
    CHECK(copy->portDefaults[1].port.Handle() == scene.LoadedInner("PortA"));
    const PlumeFixturePort* loadedPort =
        scene.Loaded<PlumeFixturePort>(copy->portDefaults[0].port.Handle());
    REQUIRE(loadedPort != nullptr);
    CHECK(loadedPort->scale == 3.5f);
    REQUIRE(copy->userParameterObjects.Size() == 1);
    const PlumeFixturePort* loadedUser =
        scene.Loaded<PlumeFixturePort>(copy->userParameterObjects[0]);
    REQUIRE(loadedUser != nullptr);
    CHECK(loadedUser->scale == 0.25f);

    // 표 검사는 읽은 그래프와도 맞는다.
    Array<PlumePortDefaultIssue> issues(scene.env.allocator);
    REQUIRE(PlumeCheckPortDefaults(copy->graph, copy->portDefaults, *scene.env.target, issues));
    CHECK(issues.IsEmpty());

    // 이미터·스크립트 판의 표(class 보존).
    const PlumeEmitterVersion* emitter =
        scene.Loaded<PlumeEmitterVersion>(scene.LoadedInner("Emitter"));
    const PlumeScriptVersion* script =
        scene.Loaded<PlumeScriptVersion>(scene.LoadedInner("Script"));
    REQUIRE((emitter != nullptr && script != nullptr));
    REQUIRE(emitter->portDefaults.Size() == 1);
    CHECK(emitter->portDefaults[0].node == NodeId(1));
    const PlumeFixturePort* emitterLoaded =
        scene.Loaded<PlumeFixturePort>(emitter->portDefaults[0].port.Handle());
    REQUIRE(emitterLoaded != nullptr);
    CHECK(emitterLoaded->scale == 8.0f);
    REQUIRE(script->portDefaults.Size() == 1);
    CHECK(script->portDefaults[0].node == NodeId(2));
    CHECK(scene.Loaded<PlumeFixtureOtherPort>(script->portDefaults[0].port.Handle()) != nullptr);
    CHECK(scene.Loaded<PlumeFixturePort>(script->portDefaults[0].port.Handle()) == nullptr);

    // Call 노드 functionVersion·specifiers.
    const nodegraph::GraphNode* node = nullptr;
    for (const nodegraph::GraphNode& candidate : copy->graph.graphs[0].nodes) {
        if (candidate.id == NodeId(8)) {
            node = &candidate;
        }
    }

    REQUIRE(node != nullptr);
    auto lease = scene.env.types.AcquireValueType(GeneratedType<PlumeCallNodeProperties>::Id(),
                                                  TypeKind::Struct);
    REQUIRE(lease);
    PlumeCallNodeProperties loadedCall(scene.env.target->ObjectAllocator());
    REQUIRE(LoadStructRecord(scene.env.allocator, *scene.env.target,
                             scene.env.target->OwnerAccess(), node->properties.bytes.View(),
                             lease.Value(), &loadedCall));
    CHECK(loadedCall.functionVersion == 3);
    REQUIRE(loadedCall.specifiers.Size() == 1);
    CHECK(loadedCall.specifiers[0].key == scene.Of("Mode"));
    CHECK(loadedCall.specifiers[0].value == scene.Of("Step"));
}

#endif

} // namespace plume_schema_port_defaults_tests_file
