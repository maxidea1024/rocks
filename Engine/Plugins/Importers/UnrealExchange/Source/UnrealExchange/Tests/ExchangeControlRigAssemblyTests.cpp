#include "ExchangeRigGraphTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <ControlRig/ControlRigData.h>
#include <ControlRig/ControlRigInstance.h>
#include <ControlRig/ControlRigModuleRigs.h>
#include <ControlRigTools/ControlRigAssetCompiler.h>
#include <TestSupport/NFailAllocator.h>

// 교환 조립 rig의 모듈, 값, 이음, 연결을 옮기는 시험이다(Docs/Design/UnrealExchange 28.12절).
using namespace rocks;
using namespace rocks::exchange_test;
namespace exchange_control_rig_assembly_tests_file {

namespace {

using Row = ExchangeControlRigRow;

constexpr AssetId LimbId{Guid{0x4b, 0x21}};
constexpr StringView LimbPath = "/Game/A/Limb.Limb";

constexpr StringView Elements = R"([
  {"type": "Bone", "name": "root", "imported": true},
  {"type": "Bone", "name": "Arm/made", "imported": false}])";

constexpr StringView Variables = R"([
  {"name": "pace", "type": "double", "typeObject": "", "isArray": false, "isPublic": true,
    "value": 6},
  {"name": "Shared", "type": "FItem", "typeObject": "/Script/Test.Item", "isArray": false,
    "isPublic": false, "value": {"Weight": 8, "Count": 9}}])";

// Arm은 값 하나의 칸만 덮어쓰고, Hand는 Arm의 자식이고, Foot은 조립 rig의 변수를 받는다.
constexpr StringView Modules = R"([
  {"name": "Arm", "parent": "", "rig": {"objectPath": "/Game/A/Limb.Limb"},
    "overrides": [{"name": "Settings", "type": "FItem", "typeObject": "/Script/Test.Item",
      "isArray": false, "isPublic": true, "paths": ["Settings->Weight"],
      "value": {"Weight": 7, "Count": 99}}],
    "bindings": []},
  {"name": "Hand", "parent": "Arm", "rig": {"objectPath": "/Game/A/Limb.Limb"},
    "overrides": [{"name": "Speed", "type": "double", "typeObject": "", "isArray": false,
      "isPublic": true, "paths": ["Speed"], "value": 4}],
    "bindings": [{"variable": "Settings", "type": "FItem", "typeObject": "/Script/Test.Item",
      "isArray": false, "isPublic": true, "source": "Arm/Settings"}]},
  {"name": "Foot", "parent": "", "rig": {"objectPath": "/Game/A/Limb.Limb"},
    "overrides": [],
    "bindings": [
      {"variable": "Settings", "type": "FItem", "typeObject": "/Script/Test.Item",
        "isArray": false, "isPublic": true, "source": "Shared"},
      {"variable": "Speed", "type": "double", "typeObject": "", "isArray": false,
        "isPublic": true, "source": "pace"}]}])";

constexpr StringView Connections = R"([
  {"connector": {"type": "Connector", "name": "Arm/Root"}, "isPostConstruction": false,
    "targets": [{"type": "Bone", "name": "root"}]},
  {"connector": {"type": "Connector", "name": "Hand/Root"}, "isPostConstruction": false,
    "targets": [{"type": "Bone", "name": "root"}]},
  {"connector": {"type": "Connector", "name": "Foot/Root"}, "isPostConstruction": false,
    "targets": [{"type": "Bone", "name": "root"}, {"type": "Bone", "name": "Arm/made"}]}])";

ControlRigText Assembly() noexcept {
    return {.elements = Elements,
            .variables = Variables,
            .types = RigGraphTypes,
            .rigType = "ModularRig",
            .modules = Modules,
            .connections = Connections};
}

// 모듈 rig 하나를 아는 조립 rig의 변환이다.
struct AssemblyAttempt {
    explicit AssemblyAttempt(ControlRigImportScene& scene, Span<const JsonEdit> edits = {}) noexcept
        : AssemblyAttempt(scene, Assembly(), edits) {
    }

    AssemblyAttempt(ControlRigImportScene& scene, const ControlRigText& text,
                    Span<const JsonEdit> edits) noexcept
        : first(scene, text, edits), rig(scene.allocator) {
        // 참조를 더한 뒤 다시 변환한다.
        isReady = first.ready && first.AddReference(scene, LimbPath, LimbId);
        error = isReady ? rig.Build(first.input, failure).Error() : ErrorCode::InvalidArgument;
    }

    bool Clean() const noexcept {
        return isReady && error == ErrorCode::None && rig.Warnings().IsEmpty();
    }

    // 경고가 key의 것 하나뿐이다.
    bool Warned(StringView key, AssetDiagnosticCode code) const noexcept {
        return isReady && error == ErrorCode::None && rig.Warnings().Size() == 1 &&
               rig.Warnings()[0].key == key && rig.Warnings()[0].code == code &&
               rig.Warnings()[0].detail == static_cast<uint64>(Row::Modules);
    }

    bool Rejected() const noexcept {
        return isReady && error == ErrorCode::CorruptData &&
               failure.code == AssetDiagnosticCode::CorruptBundle &&
               failure.detail == static_cast<uint64>(Row::Modules);
    }

    void Print() const noexcept {
        printf("  %s\n", ErrorCodeName(error));
        for (const ExchangeSettingWarning& warning : rig.Warnings()) {
            printf("  %s: %.*s\n", AssetDiagnosticName(warning.code),
                   static_cast<int>(warning.key.ByteCount()), warning.key.Data());
        }
    }

    ControlRigAttempt first;
    ExchangeControlRig rig;
    ExchangeMeshFailure failure;
    ErrorCode error = ErrorCode::InvalidArgument;
    bool isReady = false;
};

// 모듈 rig와 그것을 끼울 조립 rig의 에셋이다. 모듈 rig는 Forward에서 Speed와 Settings의 두 칸을
// 적는다.
struct AssemblyScene : RigGraphScene {
    AssemblyScene() noexcept {
        ready = ready && Create(0x4353, limbRoot, limb);
        if (!ready) {
            return;
        }

        text.Variable("Speed", "double", "1");
        text.Variable("Settings", "FItem", R"({"Weight": 2, "Count": 3})");
        text.Event();
        text.Get("GetSpeed", "Speed", "double");
        text.Log("GetSpeed.Value");
        text.Get("GetSettings", "Settings", "FItem");
        text.Log("GetSettings.Value.Weight");
        text.Log("GetSettings.Value.Count");
        elements = R"([{"type": "Connector", "name": "Root", "rules": [],
                        "settings": {"Type": "Primary"}}])";
        rigType = "RigModule";
        const ObjectHandle assembly = rig;
        rig = limb;
        ready = Import() && attempt->Clean();
        ready = ready && Update(limb);
        rig = assembly;
    }

    bool Update(ObjectHandle asset) noexcept {
        diagnostics.items.Clear();
        const bool isUpdated = UpdateControlRigProgram(Registry(), Access(), asset, documentNodes,
                                                       allocator, diagnostics)
                                   .IsOk();
        PrintDiagnostics();
        return isUpdated && diagnostics.items.IsEmpty();
    }

    RootRef<Object> limbRoot;
    ObjectHandle limb;
};

bool IsBinding(const ControlRigModuleBinding& binding, Name variable, Name module,
               Name source) noexcept {
    return binding.variable == variable && binding.sourceModule == module &&
           binding.sourceVariable == source;
}

} // namespace

TEST(UnrealExchangeControlRig_ConvertsAssemblies) {
    ControlRigImportScene scene;
    REQUIRE(scene.ready);
    // 바탕의 요소와, 만들고 난 뒤의 커넥터가 가리키는 앞 모듈의 요소가 모두 남는다. 커넥터가 모듈
    // rig에 하나만 잇는 것인지는 컴파일할 때 본다.
    AssemblyAttempt attempt(scene);
    if (!attempt.Clean()) {
        attempt.Print();
    }

    REQUIRE(attempt.Clean() && attempt.rig.Modules().Size() == 3);
    const ExchangeControlRigModule& arm = attempt.rig.Modules()[0];
    CHECK(arm.name == scene.Text("Arm") && arm.parent.IsNone() && arm.rig == LimbId &&
          arm.bindings.IsEmpty());
    // 덮어쓴 칸만 적는다.
    REQUIRE(arm.values.Size() == 1);
    CHECK(arm.values[0].variable == scene.Text("Settings.Weight") &&
          arm.values[0].type == RigValueType::Float && !arm.values[0].isArray &&
          HasNumbers(arm.values[0].value.numbers.View(), 7.0));

    const ExchangeControlRigModule& hand = attempt.rig.Modules()[1];
    CHECK(hand.parent == scene.Text("Arm"));
    REQUIRE(hand.values.Size() == 1 && hand.bindings.Size() == 2);
    CHECK(hand.values[0].variable == scene.Text("Speed") &&
          HasNumbers(hand.values[0].value.numbers.View(), 4.0));
    CHECK(IsBinding(hand.bindings[0], scene.Text("Settings.Weight"), scene.Text("Arm"),
                    scene.Text("Settings.Weight")) &&
          IsBinding(hand.bindings[1], scene.Text("Settings.Count"), scene.Text("Arm"),
                    scene.Text("Settings.Count")));

    const ExchangeControlRigModule& foot = attempt.rig.Modules()[2];
    REQUIRE(foot.bindings.Size() == 3 && foot.connections.Size() == 1);
    CHECK(IsBinding(foot.bindings[0], scene.Text("Settings.Weight"), Name(),
                    scene.Text("Shared.Weight")) &&
          IsBinding(foot.bindings[2], scene.Text("Speed"), Name(), scene.Text("pace")));
    const ControlRigModuleConnection& connection = foot.connections[0];
    REQUIRE(connection.connector == scene.Text("Root") && connection.targets.Size() == 2);
    CHECK(connection.targets[0].kind == RigElementKind::Bone &&
          connection.targets[0].name == scene.Text("root") &&
          connection.targets[1].name == scene.Text("Arm/made"));
}

// 옮긴 조립 rig를 컴파일해 돌리면 덮어쓴 값과 이은 값이 모듈에 간다.
TEST(UnrealExchangeControlRig_RunsAssemblies) {
    AssemblyScene scene;
    REQUIRE(scene.ready);
    const JsonEdit edit{"data.connections.2.targets.1", ""};
    // 두 번 임포트해도 같다.
    for (uint32 round = 0; round < 2; ++round) {
        AssemblyAttempt attempt(scene, Span<const JsonEdit>(&edit, 1));
        REQUIRE(attempt.Clean());
        // 모듈 rig를 주지 않으면 쓰지 않는다.
        CHECK(attempt.rig.Write(scene.Registry(), scene.Access(), scene.rig).Error() ==
              ErrorCode::InvalidArgument);
        const ObjectHandle rigs[] = {scene.limb, scene.limb, scene.limb};
        REQUIRE(attempt.rig.Write(scene.Registry(), scene.Access(), scene.rig, rigs));
        REQUIRE(scene.Rig().modules.Size() == 3);
        CHECK(scene.Rig().modules[2].name == scene.Text("Foot"));
        REQUIRE(scene.Update(scene.rig));
    }

    ControlRigModuleRigs modules(scene.allocator);
    REQUIRE(modules.Open(scene.Registry(), scene.Access(), scene.Rig()));
    auto data = SharedPtr<ControlRigData>::TryMake(scene.allocator, scene.allocator);
    REQUIRE(data);
    Array<ControlRigModuleProblem> problems(scene.allocator);
    REQUIRE(ReadControlRigData(scene.Rig(), scene.names, *data.Value(), scene.rigNodes, &modules,
                               &problems));
    CHECK(problems.IsEmpty() && data.Value()->modules.Size() == 3);
    CHECK(data.Value()->modules[1].connections.Targets(scene.Text("Root")).Size() == 1);
    ControlRigInstance instance(scene.allocator);
    REQUIRE(instance.Bind(SharedPtr<const ControlRigData>(Move(data.Value())),
                          SharedPtr<const ControlRigBones>()));
    CHECK(instance.Execute(RigEvent::Forward, RigExecuteInput{}).isComplete);
    const auto logged = [&](StringView module, double speed, double weight, double count) noexcept {
        StringBuilder<> name(scene.allocator);
        CHECK(name.TryAppendFormat("{}/log", module));
        const uint32 variable = instance.FindVariable(scene.Text(name.View()));
        return HasNumbers(instance.Variable(variable).Values<double>(), speed, weight, count);
    };
    CHECK(logged("Arm", 1.0, 7.0, 3.0));
    CHECK(logged("Hand", 4.0, 7.0, 3.0));
    CHECK(logged("Foot", 6.0, 8.0, 9.0));
}

// 덮어쓴 경로가 고르는 칸이다.
TEST(UnrealExchangeControlRig_AssemblyValuesFollowPaths) {
    ControlRigImportScene scene;
    REQUIRE(scene.ready);
    const struct {
        StringView overrides;
        // 적은 값의 변수들을 ' '로 이은 것이다.
        StringView expected;
    } cases[] = {
        {R"([{"name": "Settings", "type": "FItem", "typeObject": "/Script/Test.Item", "isArray": false,
              "paths": ["Settings"], "value": {"Weight": 1, "Count": 2}}])",
         "Settings.Weight Settings.Count"},
        {R"([{"name": "Settings", "type": "FItem", "typeObject": "/Script/Test.Item", "isArray": false,
              "paths": ["Settings->Count", "Settings->Weight"], "value": {}}])",
         "Settings.Weight Settings.Count"},
        // 모르는 칸이면 모두 적는다.
        {R"([{"name": "Settings", "type": "FItem", "typeObject": "/Script/Test.Item", "isArray": false,
              "paths": ["Settings->Coun"], "value": {}}])",
         "Settings.Weight Settings.Count"},
        // 하나만 몰라도 모두 적는다. UE의 경로에는 칸의 표시 이름이 있을 수 있다.
        {R"([{"name": "Settings", "type": "FItem", "typeObject": "/Script/Test.Item", "isArray": false,
              "paths": ["Settings->Coun", "Settings->Count"], "value": {}}])",
         "Settings.Weight Settings.Count"},
        // 값 하나인 구조의 성분은 값 전체다.
        {R"([{"name": "Aim", "type": "FVector", "typeObject": "/Script/CoreUObject.Vector", "isArray": false,
              "paths": ["Aim->X"], "value": {"X": 1, "Y": 2, "Z": 3}}])",
         "Aim"},
        // 배열은 길이가 바뀌므로 통째로 적는다.
        {R"([{"name": "Items", "type": "FItem", "typeObject": "/Script/Test.Item", "isArray": true,
              "paths": ["Items[1]->Weight"], "value": [{"Weight": 1}, {"Weight": 2}]}])",
         "Items.Weight Items.Count"},
        {R"([{"name": "Bag", "type": "FBag", "typeObject": "/Script/Test.Bag", "isArray": false,
              "paths": ["Bag->Values[2]"], "value": {"Values": [1, 2, 3]}}])",
         "Bag.Values"},
        // UE의 이름에 '/'가 있으면 모듈 rig의 변수도 바뀌었다.
        {R"([{"name": "a/b", "type": "double", "typeObject": "", "isArray": false, "paths": ["a/b"], "value": 1}])",
         "a_b"},
    };
    for (const auto& item : cases) {
        const JsonEdit edit{"data.modules.0.overrides", item.overrides};
        AssemblyAttempt attempt(scene, Span<const JsonEdit>(&edit, 1));
        REQUIRE(attempt.isReady && attempt.error == ErrorCode::None &&
                attempt.rig.Modules().Size() == 3);
        StringBuilder<> found(scene.allocator);
        for (const ControlRigModuleValue& value : attempt.rig.Modules()[0].values) {
            const auto name = scene.names.Acquire(value.variable);
            REQUIRE(name);
            CHECK(found.TryAppendFormat("{}{}",
                                        found.View().IsEmpty() ? StringView() : StringView(" "),
                                        name.Value().View()));
        }

        CHECK(found.View() == item.expected);
        if (found.View() != item.expected) {
            printf("  %.*s\n", static_cast<int>(found.View().ByteCount()), found.View().Data());
        }
    }
}

// 옮길 수 없는 것은 그것만 빼고 알린다.
TEST(UnrealExchangeControlRig_WarnsAboutAssemblies) {
    constexpr auto Unsupported = AssetDiagnosticCode::UnsupportedSetting;
    ControlRigImportScene scene;
    REQUIRE(scene.ready);
    const struct {
        JsonEdit edit;
        StringView key;
        AssetDiagnosticCode code;
        // 남은 모듈, 값, 이음, 연결의 수다.
        usize modules;
        usize values;
        usize bindings;
        usize connections;
    } cases[] = {
        // Foot만 뺀다. 그 연결은 다시 알리지 않는다.
        {{"data.modules.2.rig", "null"}, "Foot", Unsupported, 2, 2, 2, 2},
        {{"data.modules.2.rig", R"({"objectPath": "/Game/A/No.No"})"},
         "/Game/A/No.No",
         AssetDiagnosticCode::MissingUnrealDependency,
         2,
         2,
         2,
         2},
        {{"data.modules.2.parent", "\"Gone\""}, "Foot", Unsupported, 2, 2, 2, 2},
        {{"data.modules.2.parent", "\"Foot\""}, "Foot", Unsupported, 2, 2, 2, 2},
        // 비공개 변수와 Rocks에 없는 타입이다.
        {{"data.modules.1.overrides.0.isPublic", "false"}, "Speed", Unsupported, 3, 1, 5, 3},
        {{"data.modules.1.bindings.0.isPublic", "false"}, "Settings", Unsupported, 3, 2, 3, 3},
        {{"data.modules.1.overrides.0.type", "\"UObject\""}, "Speed", Unsupported, 3, 1, 5, 3},
        {{"data.modules.2.bindings.1.type", "\"UObject\""}, "Speed", Unsupported, 3, 2, 4, 3},
        // 그대로 둘 수 없는 값이다.
        {{"data.modules.1.overrides.0.value", "\"NaN\""}, "Speed", Unsupported, 3, 2, 5, 3},
        // 이을 곳이 없거나 칸의 수가 다르다.
        {{"data.modules.2.bindings.1.source", "\"gone\""}, "Speed", Unsupported, 3, 2, 4, 3},
        {{"data.modules.2.bindings.1.source", "\"Shared\""}, "Speed", Unsupported, 3, 2, 4, 3},
        {{"data.modules.2.bindings.1.source", "\"Gone/Speed\""}, "Speed", Unsupported, 3, 2, 4, 3},
        // 자기 값을 받는다. 이음 하나를 빼면 된다.
        {{"data.modules.2.bindings.1.source", "\"Foot/Speed\""}, "Foot", Unsupported, 3, 2, 4, 3},
        // 연결.
        {{"data.connections.2.connector.name", "\"Gone/Root\""},
         "Gone/Root",
         Unsupported,
         3,
         2,
         5,
         2},
        {{"data.connections.2.connector.name", "\"Root\""}, "Root", Unsupported, 3, 2, 5, 2},
        {{"data.connections.2.targets.1.type", "\"Physics\""},
         "Foot/Root",
         Unsupported,
         3,
         2,
         5,
         3},
        {{"data.connections.2.targets.1.name", "\"Gone/made\""},
         "Foot/Root",
         Unsupported,
         3,
         2,
         5,
         3},
        {{"data.connections.2.targets.1.type", "\"Connector\""},
         "Foot/Root",
         Unsupported,
         3,
         2,
         5,
         3},
        {{"data.connections.2.targets.1.name", "\"None\""}, "Foot/Root", Unsupported, 3, 2, 5, 3},
        // 자기가 만든 요소와 나중에 만드는 요소에는 이을 수 없다.
        {{"data.connections.0.targets.0.name", "\"Arm/made\""},
         "Arm/Root",
         Unsupported,
         3,
         2,
         5,
         2},
        {{"data.connections.0.targets.0.name", "\"Foot/made\""},
         "Arm/Root",
         Unsupported,
         3,
         2,
         5,
         2},
    };
    for (const auto& item : cases) {
        AssemblyAttempt attempt(scene, Span<const JsonEdit>(&item.edit, 1));
        usize values = 0;
        usize bindings = 0;
        usize connections = 0;
        for (const ExchangeControlRigModule& module : attempt.rig.Modules()) {
            values += module.values.Size();
            bindings += module.bindings.Size();
            connections += module.connections.Size();
        }

        const bool isSame = attempt.Warned(item.key, item.code) &&
                            attempt.rig.Modules().Size() == item.modules && values == item.values &&
                            bindings == item.bindings && connections == item.connections;
        CHECK(isSame);
        if (!isSame) {
            attempt.Print();
            printf("    %.*s: %zu %zu %zu %zu\n", static_cast<int>(item.edit.path.ByteCount()),
                   item.edit.path.Data(), static_cast<size_t>(attempt.rig.Modules().Size()),
                   static_cast<size_t>(values), static_cast<size_t>(bindings),
                   static_cast<size_t>(connections));
        }
    }
}

// 빠진 모듈의 자식도 빠지고, 그것을 가리키던 이음과 대상도 빠진다.
TEST(UnrealExchangeControlRig_AssembliesDropChildren) {
    ControlRigImportScene scene;
    REQUIRE(scene.ready);
    const JsonEdit edits[] = {{"data.modules.0.rig", "null"},
                              {"data.modules.2.bindings.1.source", "\"Hand/Speed\""}};
    AssemblyAttempt attempt(scene, edits);
    REQUIRE(attempt.isReady && attempt.error == ErrorCode::None &&
            attempt.rig.Modules().Size() == 1);
    const ExchangeControlRigModule& foot = attempt.rig.Modules()[0];
    CHECK(foot.name == scene.Text("Foot") && foot.bindings.Size() == 2);
    REQUIRE(foot.connections.Size() == 1);
    CHECK(foot.connections[0].targets.Size() == 1);
    // Arm, Hand, Foot의 이음, Foot의 대상이다.
    CHECK(attempt.rig.Warnings().Size() == 4);

    // 자식이 앞에 있어도 같고, 서로를 부모로 삼으면 둘 다 빠진다.
    const JsonEdit loop[] = {{"data.modules.0.parent", "\"Hand\""},
                             {"data.connections.2.targets.1", ""}};
    AssemblyAttempt looped(scene, loop);
    REQUIRE(looped.isReady && looped.error == ErrorCode::None);
    CHECK(looped.rig.Modules().Size() == 1 && looped.rig.Warnings().Size() == 2);
    const JsonEdit above[] = {{"data.modules.0.parent", "\"Foot\""},
                              {"data.modules.2.rig", "null"}};
    AssemblyAttempt first(scene, above);
    REQUIRE(first.isReady && first.error == ErrorCode::None);
    CHECK(first.rig.Modules().IsEmpty() && first.rig.Warnings().Size() == 3);
}

// 만들고 난 뒤에 잇는 커넥터는 나중 모듈의 요소에도 잇는다. 도는 차례는 목록의 차례가 아니다.
TEST(UnrealExchangeControlRig_AssembliesConnectToLaterModules) {
    ControlRigImportScene scene;
    REQUIRE(scene.ready);
    const JsonEdit after[] = {{"data.connections.0.targets.0.name", "\"Foot/made\""},
                              {"data.connections.0.isPostConstruction", "true"}};
    AssemblyAttempt attempt(scene, after);
    REQUIRE(attempt.Clean());
    CHECK(attempt.rig.Modules()[0].connections.Size() == 1);

    // Hand가 Foot의 자식이 되면 Foot보다 늦게 돈다.
    const JsonEdit child[] = {{"data.modules.1.parent", "\"Foot\""},
                              {"data.connections.1.targets.0.name", "\"Foot/made\""}};
    AssemblyAttempt moved(scene, child);
    CHECK(moved.Clean() && moved.rig.Modules()[1].connections.Size() == 1);
}

// 끼울 rig를 미리 보았으면 그것을 따른다.
TEST(UnrealExchangeControlRig_AssembliesFollowTheirRigs) {
    ControlRigImportScene scene;
    REQUIRE(scene.ready);
    const JsonEdit edits[] = {{"data.connections.0.targets.0.name", "\"Foot/made\""},
                              {"data.connections.0.isPostConstruction", "true"}};
    AssemblyAttempt source(scene, edits);
    REQUIRE(source.Clean());
    ExchangeControlRigModuleRig info(scene.allocator);
    info.id = LimbId;
    ExchangeControlRigInput input = source.first.input;
    input.moduleRigs = Span<const ExchangeControlRigModuleRig>(&info, 1);
    ExchangeMeshFailure failure;

    // 쓸 수 없는 rig다.
    ExchangeControlRig unusable(scene.allocator);
    REQUIRE(unusable.Build(input, failure));
    CHECK(unusable.Modules().IsEmpty() && unusable.Warnings().Size() == 3);

    // 프로젝트의 커넥터는 만들고 난 뒤에 잇는 것이 아니다.
    info.isUsable = true;
    ExchangeControlRig early(scene.allocator);
    REQUIRE(early.Build(input, failure));
    CHECK(early.Modules().Size() == 3 && early.Warnings().Size() == 1 &&
          early.Modules()[0].connections.IsEmpty());
    REQUIRE(info.lateConnectors.TryPushBack(scene.Text("Root")));
    ExchangeControlRig late(scene.allocator);
    REQUIRE(late.Build(input, failure));
    CHECK(late.Warnings().IsEmpty() && late.Modules()[0].connections.Size() == 1);

    // 모듈의 이름이 붙으면 이름이 너무 길어진다: Hand/와 Foot/은 넘고 Arm/은 넘지 않는다.
    info.longestName = 251;
    ExchangeControlRig longNames(scene.allocator);
    REQUIRE(longNames.Build(input, failure));
    CHECK(longNames.Modules().Size() == 1 && longNames.Modules()[0].name == scene.Text("Arm"));
}

// 돌고 도는 이음은 하나만 뺀다. 고리로 들어가는 이음은 남는다.
TEST(UnrealExchangeControlRig_AssembliesBreakBindingLoops) {
    constexpr StringView Speed =
        R"([{"variable": "Speed", "type": "double", "typeObject": "", "isArray": false, "source": "{}"}])";
    ControlRigImportScene scene;
    REQUIRE(scene.ready);
    StringBuilder<> bindings[3] = {StringBuilder<>(scene.allocator),
                                   StringBuilder<>(scene.allocator),
                                   StringBuilder<>(scene.allocator)};
    const StringView sources[] = {"Hand/Speed", "Foot/Speed", "Hand/Speed"};
    for (usize index = 0; index < 3; ++index) {
        StringView head;
        StringView tail;
        REQUIRE(Speed.Split("{}", head, tail));
        CHECK(bindings[index].TryAppend(head) && bindings[index].TryAppend(sources[index]) &&
              bindings[index].TryAppend(tail));
    }

    const JsonEdit edits[] = {{"data.modules.0.bindings", bindings[0].View()},
                              {"data.modules.1.bindings", bindings[1].View()},
                              {"data.modules.2.bindings", bindings[2].View()}};
    AssemblyAttempt attempt(scene, edits);
    REQUIRE(attempt.Warned("Hand", AssetDiagnosticCode::UnsupportedSetting));
    CHECK(attempt.rig.Modules()[0].bindings.Size() == 1 &&
          attempt.rig.Modules()[1].bindings.IsEmpty() &&
          attempt.rig.Modules()[2].bindings.Size() == 1);
}

TEST(UnrealExchangeControlRig_RejectsBrokenAssemblies) {
    ControlRigImportScene scene;
    REQUIRE(scene.ready);
    const JsonEdit edits[] = {
        {"data.modules", "{}"},
        {"data.modules.1.name", ""},
        {"data.modules.1.name", "\"\""},
        {"data.modules.1.name", "\"a/b\""},
        {"data.modules.1.name", "\"None\""},
        // 이름은 대소문자를 가리지 않는다.
        {"data.modules.1.name", "\"arm\""},
        {"data.modules.1.parent", "1"},
        {"data.modules.1.rig", "1"},
        {"data.modules.1.overrides", "{}"},
        {"data.modules.1.overrides.0.name", ""},
        {"data.modules.1.overrides.0.isPublic", "1"},
        {"data.modules.1.overrides.0.paths", "\"Speed\""},
        {"data.modules.1.overrides.0.paths.0", "1"},
        {"data.modules.1.bindings", "1"},
        {"data.modules.1.bindings.0.variable", "\"\""},
        {"data.modules.1.bindings.0.source", ""},
        {"data.connections", "{}"},
        {"data.connections.0.connector", ""},
        {"data.connections.0.isPostConstruction", "1"},
        {"data.connections.0.targets", "1"},
        {"data.connections.0.targets.0.type", ""},
        {"data.connections.0.targets.0.name", "\"\""},
    };
    for (const JsonEdit& edit : edits) {
        AssemblyAttempt attempt(scene, Span<const JsonEdit>(&edit, 1));
        const bool isRejected = attempt.Rejected();
        CHECK(isRejected);
        if (!isRejected) {
            printf("    %.*s\n", static_cast<int>(edit.path.ByteCount()), edit.path.Data());
            attempt.Print();
        }
    }
}

// 모듈은 256개까지 옮긴다. 넘은 것은 이름을 알리고 뺀다.
TEST(UnrealExchangeControlRig_LimitsModules) {
    constexpr usize MaxModules = 256;
    ControlRigImportScene scene;
    REQUIRE(scene.ready);
    StringBuilder<> modules(scene.allocator);
    REQUIRE(modules.TryAppend("["));
    for (usize index = 0; index <= MaxModules; ++index) {
        REQUIRE(modules.TryAppendFormat(
            R"({}{{"name": "M{}", "parent": "", "rig": {{"objectPath": "/Game/A/Limb.Limb"}},)"
            R"( "overrides": [], "bindings": []}})",
            index == 0 ? "" : ",", index));
    }

    REQUIRE(modules.TryAppend("]"));
    ControlRigText text = Assembly();
    text.modules = modules.View();
    text.connections = "[]";
    AssemblyAttempt attempt(scene, text, {});
    CHECK(attempt.Warned("M256", AssetDiagnosticCode::UnsupportedSetting));
    REQUIRE(attempt.rig.Modules().Size() == MaxModules);
    CHECK(attempt.rig.Modules()[MaxModules - 1].name == scene.Text("M255"));
}

TEST(UnrealExchangeControlRig_AssemblyAllocationFailures) {
    ControlRigImportScene scene;
    REQUIRE(scene.ready);
    AssemblyAttempt source(scene);
    REQUIRE(source.Clean());
    test::NFailAllocator failing(scene.allocator);
    const usize live = scene.allocator.Stats().liveAllocations;
    bool isFinished = false;
    for (uint64 attempt = 1; !isFinished && attempt < 2000; ++attempt) {
        ExchangeControlRig rig(failing);
        ExchangeMeshFailure failure;
        failing.FailOnAttempt(attempt);
        const auto built = rig.Build(source.first.input, failure);
        isFinished = failing.Attempts() < attempt;
        CHECK(isFinished ? built.IsOk() && rig.Modules().Size() == 3
                         : built.Error() == ErrorCode::OutOfMemory &&
                               failure.code == AssetDiagnosticCode::None);
    }

    failing.DisableFailure();
    CHECK(isFinished && scene.allocator.Stats().liveAllocations == live);
}

} // namespace exchange_control_rig_assembly_tests_file
