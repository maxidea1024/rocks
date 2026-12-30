#include "ControlRigAssetTestScene.h"

#include <Base/InitializerList.h>
#include <ControlRig/ControlRigData.h>
#include <ControlRig/ControlRigInstance.h>
#include <ControlRig/ControlRigModuleRigs.h>
#include <ControlRigTools/ControlRigTypeHooks.h>
#include <TestSupport/NFailAllocator.h>

// 조립 rig의 컴파일, 쿠킹, 실행 자료의 시험이다(Docs/Design/ControlRig 18.5·18.6절). 목록의 규칙은
// ControlRig 모듈의 ControlRigModuleListTests가 하나씩 본다.
namespace control_rig_module_asset_tests {

using namespace rocks;
using namespace rocks::rig_tools_test;

inline constexpr uint64 LimbPackageId = 0x9230;

// rig는 조립 rig이고 limb는 모듈 rig다. limb에는 기본 커넥터 base, 그것을 따르는 피벗 hip, 공개
// 변수 speed가 있고, Forward에서 speed를 log에 적는다. rig에는 본 root와 변수 pace가 있다.
struct ModularScene final : AssetScene {
    ModularScene() noexcept {
        ready = ready && Create<ControlRig>(LimbPackageId, limb);
        if (!ready) {
            return;
        }

        ControlRig& module = RigOf(limb);
        ControlRigConnector base(env.allocator);
        base.name = env.N("base");
        base.isPrimary = true;
        CHECK(module.connectors.TryPushBack(Move(base)));
        ControlRigElement hip(env.allocator);
        hip.kind = RigElementKind::Pivot;
        hip.name = env.N("hip");
        ControlRigParent parent;
        parent.kind = RigElementKind::Connector;
        parent.name = env.N("base");
        CHECK(hip.parents.TryPushBack(parent));
        CHECK(module.elements.TryPushBack(Move(hip)));
        PutLimbGraph(1.0);

        AddBone("root");
        CompileScene content(env);
        content.AddVariable("pace", RigValueType::Float);
        Put(content);
    }

    // speed의 기본값을 정한다.
    void PutLimbGraph(double speed) noexcept {
        CompileScene content(env);
        content.AddVariable("speed", RigValueType::Float, false, Span<const double>(&speed, 1));
        content.variables[1].isPublic = true;
        (void)content.Log(content.Get("speed", RigValueType::Float), "Value");
        PutInto(limb, content);
    }

    // 모듈을 더하고 기본 커넥터를 root에 잇는다.
    uint32 AddModule(StringView name, ObjectHandle target) noexcept {
        uint32 entry = 0;
        CHECK(asset_test::WithBorrow<ControlRig>(
            Registry(), rig.object, [&](ControlRig& owner) noexcept {
                auto added =
                    Registry().AddElement(Registry().OwnerAccess(), rig.object, owner.modules);
                if (!added) {
                    return false;
                }

                entry = static_cast<uint32>(added.Value());
                ControlRigModuleEntry& module = owner.modules[entry];
                module.name = env.N(name);
                ControlRigModuleConnection connection(env.allocator);
                connection.connector = env.N("base");
                ControlRigTarget root;
                root.kind = RigElementKind::Bone;
                root.name = env.N("root");
                CHECK(connection.targets.TryPushBack(root));
                CHECK(module.connections.TryPushBack(Move(connection)));
                return Registry()
                    .SetElementReference(Registry().OwnerAccess(), rig.object, owner.modules, entry,
                                         module.rig, target)
                    .IsOk();
            }));
        return entry;
    }

    ControlRigModuleEntry& Module(uint32 entry) noexcept {
        return Rig().modules[entry];
    }

    void Give(uint32 entry, StringView variable, double value) noexcept {
        ControlRigModuleValue given(env.allocator);
        given.variable = env.N(variable);
        CHECK(given.value.numbers.TryPushBack(value));
        CHECK(Module(entry).values.TryPushBack(Move(given)));
    }

    void Bind(uint32 entry, StringView variable, StringView source) noexcept {
        ControlRigModuleBinding binding;
        binding.variable = env.N(variable);
        binding.sourceVariable = env.N(source);
        CHECK(Module(entry).bindings.TryPushBack(binding));
    }

    Result<void> UpdateLimb() noexcept {
        diagnostics.items.Clear();
        return UpdateControlRigProgram(Registry(), Registry().OwnerAccess(), limb.object,
                                       env.documentNodes, env.allocator, diagnostics);
    }

    // 게임이 로드할 때처럼 읽는다.
    ErrorCode Read(ObjectRegistry& registry, const ControlRig& source,
                   ControlRigData& out) noexcept {
        ControlRigModuleRigs modules(env.allocator);
        if (auto opened = modules.Open(registry, registry.OwnerAccess(), source); !opened) {
            return opened.Error();
        }

        return ReadControlRigData(source, env.names, out, env.nodes, &modules).Error();
    }

    // 진단이 code 하나뿐이고 모듈 module의 것이다.
    bool HasOnly(Code code, nodegraph::GraphDiagnosticSeverity severity,
                 StringView module) noexcept {
        const auto& items = diagnostics.items;
        return items.Size() == 1 && items[0].code == static_cast<uint32>(code) &&
               items[0].severity == severity &&
               items[0].pin == (module.IsEmpty() ? Name() : env.N(module));
    }

    TestPackage limb;
};

constexpr auto Error = nodegraph::GraphDiagnosticSeverity::Error;
constexpr auto Warning = nodegraph::GraphDiagnosticSeverity::Warning;

TEST(ControlRigModuleAsset_BecomesTheDataOfARig) {
    ModularScene scene;
    REQUIRE(scene.ready);
    const uint32 left = scene.AddModule("leg_l", scene.limb.object);
    const uint32 right = scene.AddModule("leg_r", scene.limb.object);
    scene.Give(left, "speed", 4.0);
    scene.Bind(right, "speed", "pace");
    REQUIRE(scene.Update());
    CHECK(scene.diagnostics.items.IsEmpty());

    // 모듈 rig를 아직 컴파일하지 않았다.
    ControlRigData data(scene.env.allocator);
    CHECK(scene.Read(scene.Registry(), scene.Rig(), data) == ErrorCode::InvalidArgument);
    CHECK(!data.program && data.modules.IsEmpty());
    REQUIRE(scene.UpdateLimb());
    REQUIRE(scene.Read(scene.Registry(), scene.Rig(), data) == ErrorCode::None);
    // 새 문서에 늘 있는 Forward는 세지 않는다.
    CHECK(data.program->Events().IsEmpty());
    REQUIRE(data.modules.Size() == 2);
    const ControlRigModuleRig& limb = *data.modules[0].rig;
    CHECK(data.modules[1].rig.Get() == &limb);
    REQUIRE(limb.program);
    CHECK(limb.program->FindEvent(RigEvent::Forward) != RigProgram::NoIndex);

    // log, pace, leg_l/log, leg_l/speed, leg_r/log, leg_r/speed다.
    CHECK(data.VariableCount() == 6);
    CHECK(data.FindVariable(scene.env.N("pace")) == 1);
    CHECK(data.FindVariable(scene.env.N("leg_l/speed")) == 3);
    CHECK(data.FindVariable(scene.env.N("leg_r/log")) == 4);
    CHECK(data.FindVariable(scene.env.N("speed")) == RigProgram::NoIndex);
    for (uint32 variable = 0; variable < data.VariableCount(); ++variable) {
        CHECK(data.FindVariable(data.Variable(variable).name) == variable);
    }

    CHECK(data.Variable(3).isPublic && !data.Variable(3).isArray && data.Variable(4).isArray);

    // 모듈 rig들을 주지 않으면 찾지 못한 것이다.
    ControlRigData none(scene.env.allocator);
    CHECK(ReadControlRigData(scene.Rig(), scene.env.names, none, scene.env.nodes).Error() ==
          ErrorCode::InvalidArgument);
    // 모듈 rig는 혼자서도 읽는다.
    ControlRigData alone(scene.env.allocator);
    CHECK(ReadControlRigData(scene.RigOf(scene.limb), scene.env.names, alone, scene.env.nodes));
    CHECK(alone.modules.IsEmpty() && alone.VariableCount() == 2);
    CHECK(RigPlayer(scene.env, scene.RigOf(scene.limb)).FirstLog() == 1.0);
}

// 에셋에 적은 값, 받는 변수, 이은 곳이 그대로 돈다.
TEST(ControlRigModuleAsset_RunsWhatTheAssetSays) {
    ModularScene scene;
    REQUIRE(scene.ready);
    scene.Rig().elements[0].transform.translation = Vec3d(3.0, 0.0, 0.0);
    ControlRig& limb = scene.RigOf(scene.limb);
    limb.elements[0].transform.translation = Vec3d(0.0, 2.0, 0.0);
    const uint32 left = scene.AddModule("leg_l", scene.limb.object);
    const uint32 right = scene.AddModule("leg_r", scene.limb.object);
    (void)scene.AddModule("leg_m", scene.limb.object);
    scene.Give(left, "speed", 4.0);
    scene.Bind(right, "speed", "pace");
    REQUIRE(scene.Update() && scene.UpdateLimb());
    auto data = SharedPtr<ControlRigData>::TryMake(scene.env.allocator, scene.env.allocator);
    REQUIRE(data);
    REQUIRE(scene.Read(scene.Registry(), scene.Rig(), *data.Value()) == ErrorCode::None);
    ControlRigInstance instance(scene.env.allocator);
    REQUIRE(instance.Bind(SharedPtr<const ControlRigData>(Move(data.Value())),
                          SharedPtr<const ControlRigBones>()));
    instance.Variable(instance.FindVariable(scene.env.N("pace"))).Get<double>() = 6.0;
    const RigExecuteResult ran = instance.Execute(RigEvent::Forward, RigExecuteInput{});
    CHECK(ran.isComplete && ran.failureCount == 0);
    const auto logged = [&](StringView variable) noexcept {
        const Span<const double> values =
            instance.Variable(instance.FindVariable(scene.env.N(variable))).Values<double>();
        return values.Size() == 1 ? values[0] : -1.0;
    };
    CHECK(logged("leg_l/log") == 4.0 && logged("leg_r/log") == 6.0 && logged("leg_m/log") == 1.0);
    const uint32 hip =
        instance.Hierarchy().Find(RigElementKey{RigElementKind::Pivot, scene.env.N("leg_r/hip")});
    REQUIRE(hip != RigHierarchy::NoElement && instance.Hierarchy().ElementCount() == 4);
    CHECK(instance.Hierarchy().ModuleOf(hip) == 1);
    CHECK(instance.Hierarchy().Transform(hip, RigSpace::Global).translation ==
          Vec3d(3.0, 2.0, 0.0));

    // 혼자 돌면 커넥터에 적은 미리 보기의 요소를 따른다.
    ControlRigElement bone(scene.env.allocator);
    bone.name = scene.env.N("thigh");
    bone.isFromSkeleton = true;
    bone.transform.translation = Vec3d(0.0, 0.0, 9.0);
    REQUIRE(limb.elements.TryInsert(Move(bone), 0));
    ControlRigTarget preview;
    preview.kind = RigElementKind::Bone;
    preview.name = scene.env.N("thigh");
    CHECK(limb.connectors[0].previewTargets.TryPushBack(preview));
    REQUIRE(scene.UpdateLimb());
    auto alone = SharedPtr<ControlRigData>::TryMake(scene.env.allocator, scene.env.allocator);
    REQUIRE(alone);
    REQUIRE(ReadControlRigData(limb, scene.env.names, *alone.Value(), scene.env.nodes));
    const RigConnections& connections = alone.Value()->connections;
    CHECK(connections.Targets(scene.env.N("base")).Size() == 1);
    ControlRigInstance single(scene.env.allocator);
    REQUIRE(single.Bind(SharedPtr<const ControlRigData>(Move(alone.Value())),
                        SharedPtr<const ControlRigBones>()));
    CHECK(single.Execute(RigEvent::Forward, RigExecuteInput{}).isComplete);
    const uint32 followed =
        single.Hierarchy().Find(RigElementKey{RigElementKind::Pivot, scene.env.N("hip")});
    REQUIRE(followed != RigHierarchy::NoElement);
    CHECK(single.Hierarchy().Transform(followed, RigSpace::Global).translation ==
          Vec3d(0.0, 2.0, 9.0));
}

TEST(ControlRigModuleAsset_CookedRigsReadTheSame) {
    ModularScene scene;
    REQUIRE(scene.ready);
    scene.Give(scene.AddModule("leg_l", scene.limb.object), "speed", 4.0);
    (void)scene.AddModule("leg_r", scene.limb.object);
    REQUIRE(scene.Update() && scene.UpdateLimb());
    ControlRigData edited(scene.env.allocator);
    REQUIRE(scene.Read(scene.Registry(), scene.Rig(), edited) == ErrorCode::None);
    CookedFile limb(scene.env.allocator);
    CookedFile rig(scene.env.allocator);
    REQUIRE(scene.Cook(scene.limb, LimbPackageId, limb) && scene.Cook(rig));

    ObjectRegistry& target = *scene.assets.target;
    Array<uint8> files[2] = {asset_test::Copy(scene.env.allocator, limb.sink.Bytes()),
                             asset_test::Copy(scene.env.allocator, rig.sink.Bytes())};
    RootRef<Object> roots[2];
    ObjectHandle handles[2];
    REQUIRE(asset_test::LoadAll(scene.assets, target, files, PackageKind::Cooked, nullptr, roots,
                                handles));
    auto found = target.FindObject(target.OwnerAccess(), handles[1], StringView());
    REQUIRE(found);
    const ControlRig* const loaded = asset_test::Pointer<ControlRig>(target, found.Value());
    REQUIRE(loaded != nullptr);
    ControlRigData cooked(scene.env.allocator);
    REQUIRE(scene.Read(target, *loaded, cooked) == ErrorCode::None);
    REQUIRE(cooked.modules.Size() == 2 && cooked.VariableCount() == edited.VariableCount());
    CHECK(cooked.modules[0].rig.Get() == cooked.modules[1].rig.Get());
    for (uint32 index = 0; index < 2; ++index) {
        const ControlRigModuleData& left = edited.modules[index];
        const ControlRigModuleData& right = cooked.modules[index];
        CHECK(left.name == right.name && left.rig->asset == right.rig->asset);
        CHECK(left.firstVariable == right.firstVariable);
        REQUIRE(left.elementNames.Size() == 1 && right.elementNames.Size() == 1);
        CHECK(left.elementNames[0] == right.elementNames[0]);
        CHECK(right.connections.Targets(scene.env.N("base")).Size() == 1);
        CHECK(left.values.Size() == right.values.Size());
    }

    REQUIRE(cooked.modules[0].values.Size() == 1);
    CHECK(cooked.modules[0].values[0].value.Values<double>()[0] == 4.0);
}

TEST(ControlRigModuleAsset_ReportsItsModules) {
    ModularScene scene;
    REQUIRE(scene.ready);
    const uint32 leg = scene.AddModule("leg", scene.limb.object);
    REQUIRE(scene.Update());
    CHECK(scene.diagnostics.items.IsEmpty());

    // 경고면 그 항목만 쓰지 않고 컴파일한다.
    scene.Give(leg, "height", 1.0);
    REQUIRE(scene.Update());
    CHECK(scene.HasOnly(Code::InvalidModule, Warning, "leg"));
    CHECK(!scene.Rig().program.IsEmpty());
    CookedFile warned(scene.env.allocator);
    CHECK(scene.Cook(warned));

    // 모듈 rig만 고쳐도 이 rig를 다시 검사한다.
    CompileScene renamed(scene.env);
    renamed.AddVariable("height", RigValueType::Float);
    renamed.variables[1].isPublic = true;
    scene.PutInto(scene.limb, renamed);
    REQUIRE(scene.Update());
    CHECK(scene.diagnostics.items.IsEmpty());
    scene.RigOf(scene.limb).connectors[0].isPrimary = false;
    CHECK(scene.Update().Error() == ErrorCode::InvalidArgument);
    CHECK(scene.HasOnly(Code::InvalidModule, Error, "leg"));
    CHECK(scene.Rig().program.IsEmpty() && scene.CookFails(Code::InvalidModule));

    // 자기 자신이다.
    scene.RigOf(scene.limb).connectors[0].isPrimary = true;
    (void)scene.AddModule("self", scene.rig.object);
    CHECK(scene.Update().Error() == ErrorCode::InvalidArgument);
    CHECK(scene.HasOnly(Code::InvalidModule, Error, "self"));
    CHECK(scene.CookFails(Code::InvalidModule));
}

// 편집기는 모듈 목록의 잘못을 로그 대신 받는다.
TEST(ControlRigModuleAsset_GivesProblemsToTheCaller) {
    using Kind = ControlRigModuleProblem::Kind;
    ModularScene scene;
    REQUIRE(scene.ready);
    const uint32 leg = scene.AddModule("leg", scene.limb.object);
    scene.Give(leg, "height", 1.0);
    REQUIRE(scene.UpdateLimb());
    REQUIRE(scene.Update());

    Array<ControlRigModuleProblem> problems(scene.env.allocator);
    ControlRigData data(scene.env.allocator);
    const auto read = [&]() noexcept {
        ControlRigModuleRigs modules(scene.env.allocator);
        CHECK(modules.Open(scene.Registry(), scene.Registry().OwnerAccess(), scene.Rig()));
        return ReadControlRigData(scene.Rig(), scene.env.names, data, scene.env.nodes, &modules,
                                  &problems)
            .Error();
    };
    // 경고는 남고 읽힌다.
    REQUIRE(read() == ErrorCode::None && problems.Size() == 1);
    const ControlRigModuleProblem expected{Kind::UnknownValue, leg, 0, scene.env.N("height")};
    CHECK(problems[0] == expected);
    CHECK(data.modules.Size() == 1 && data.modules[0].values.IsEmpty());

    // 앞의 것은 지운다. 오류여도 받고, 읽은 자료는 그대로다.
    scene.Module(leg).values.Clear();
    scene.Module(leg).name = scene.env.N("a/b");
    REQUIRE(read() == ErrorCode::InvalidArgument && problems.Size() == 1);
    CHECK(problems[0].kind == Kind::InvalidName && problems[0].module == leg);
    CHECK(data.modules.Size() == 1 && data.modules[0].name == scene.env.N("leg"));
}

TEST(ControlRigModuleAsset_RunsNoEventsOfItsOwn) {
    ModularScene scene;
    REQUIRE(scene.ready);
    (void)scene.AddModule("leg", scene.limb.object);
    CompileScene content(scene.env);
    (void)content.Log(1.0);
    scene.Put(content);
    CHECK(scene.Update().Error() == ErrorCode::InvalidArgument);
    REQUIRE(scene.diagnostics.items.Size() == 1);
    CHECK(scene.diagnostics.items[0].code == static_cast<uint32>(Code::ModularRigHasEvents));
    CHECK(scene.diagnostics.items[0].node != Guid{});
    CHECK(scene.Rig().program.IsEmpty() && scene.CookFails(Code::ModularRigHasEvents));
}

TEST(ControlRigModuleAsset_NamesCannotHoldASeparator) {
    ModularScene scene;
    REQUIRE(scene.ready);
    ControlRig& limb = scene.RigOf(scene.limb);
    const auto fails = [&](Name& name, StringView text, StringView kept) noexcept {
        name = scene.env.N(text);
        const bool failed = scene.UpdateLimb().Error() == ErrorCode::InvalidArgument &&
                            scene.HasOnly(Code::InvalidName, Error, text) && limb.program.IsEmpty();
        name = scene.env.N(kept);
        return failed;
    };
    CHECK(fails(limb.elements[0].name, "left/hip", "hip"));
    // 이름이 바뀌어 그 변수를 읽는 노드도 틀리지만, 변수를 먼저 보고 멈춘다.
    CHECK(fails(limb.variables[1].name, "left/speed", "speed"));
    REQUIRE(scene.UpdateLimb());

    ControlRigConnector aim(scene.env.allocator);
    aim.name = scene.env.N("aim");
    CHECK(limb.connectors.TryPushBack(Move(aim)));
    CHECK(fails(limb.connectors[1].name, "left/aim", "aim"));

    // 메시의 본의 이름은 고칠 수 없다.
    ControlRigElement bone(scene.env.allocator);
    bone.name = scene.env.N("left/bone");
    bone.isFromSkeleton = true;
    CHECK(limb.elements.TryPushBack(Move(bone)));
    CHECK(scene.UpdateLimb());

    CompileScene content(scene.env);
    (void)content.Add(ControlRigNamedEventNodeKey, scene.env.EventName("left/reach"));
    scene.PutInto(scene.limb, content);
    CHECK(scene.UpdateLimb().Error() == ErrorCode::InvalidArgument);
    REQUIRE(scene.diagnostics.items.Size() == 1);
    CHECK(scene.diagnostics.items[0].code == static_cast<uint32>(Code::InvalidName));
}

// 커넥터는 요소처럼 핀에 적는다. 있는 것이면 알리지 않는다.
TEST(ControlRigModuleAsset_PinsCanNameConnectors) {
    ModularScene scene;
    REQUIRE(scene.ready);
    for (const StringView name : {"base", "wing"}) {
        CompileScene content(scene.env);
        const Guid node = content.Step("Test.Place");
        content.SetElement(node, "Item", RigElementKind::Connector, name);
        scene.PutInto(scene.limb, content);
        CHECK(scene.UpdateLimb());
        const auto& items = scene.diagnostics.items;
        if (name == StringView("base")) {
            CHECK(items.IsEmpty());
        } else {
            REQUIRE(items.Size() == 1);
            CHECK(items[0].code == static_cast<uint32>(Code::UnknownElement) &&
                  items[0].severity == Warning && items[0].node == node);
        }
    }
}

TEST(ControlRigModuleAsset_ModuleRigsAreBuildDependencies) {
    ModularScene scene;
    REQUIRE(scene.ready);
    (void)scene.AddModule("leg_l", scene.limb.object);
    (void)scene.AddModule("leg_r", scene.limb.object);
    (void)scene.AddModule("empty", ObjectHandle());
    (void)scene.AddModule("self", scene.rig.object);
    AssetTypeHookTable table(scene.env.allocator, scene.assets.types);
    Array<AssetTypeHookRegistration> tokens(scene.env.allocator);
    REQUIRE(RegisterControlRigTypeHooks(nullptr, table, tokens));
    AssetDependencySink sink(scene.env.allocator);
    REQUIRE(table.CollectBuildDependencies(scene.Registry(), scene.Registry().OwnerAccess(),
                                           scene.rig.object, GeneratedType<ControlRig>::Id(),
                                           asset_test::FixedId(RigPackageId), sink));
    REQUIRE(sink.Dependencies().Size() == 1);
    CHECK(sink.Dependencies()[0].asset == asset_test::FixedId(LimbPackageId));
}

TEST(ControlRigModuleAsset_AllocationFailuresAreReported) {
    ModularScene scene;
    REQUIRE(scene.ready);
    const uint32 leg = scene.AddModule("leg", scene.limb.object);
    scene.Bind(leg, "speed", "pace");
    CookedFile expected(scene.env.allocator);
    REQUIRE(scene.Cook(expected));
    test::NFailAllocator failing(scene.env.allocator);
    failing.DisableFailure();
    scene.cookAllocator = &failing;
    {
        CookedFile out(scene.env.allocator);
        REQUIRE(scene.Cook(out));
    }

    const uint64 attempts = failing.Attempts();
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        failing.FailOnAttempt(attempt);
        CookedFile out(scene.env.allocator);
        const auto cooked = scene.Cook(out);
        const bool isExpected = cooked
                                    ? asset_test::SameBytes(out.sink.Bytes(), expected.sink.Bytes())
                                    : cooked.Error() == ErrorCode::OutOfMemory;
        REQUIRE(isExpected);
    }
}

} // namespace control_rig_module_asset_tests
