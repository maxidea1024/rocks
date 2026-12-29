#include "ExchangeImportTestSupport.h"
#include "ExchangeMeshTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <UnrealExchange/UnrealControlRigImporter.h>

// 교환 Control Rig를 명령으로 임포트하는 시험이다(Docs/Design/UnrealExchange 27.5절): 새 임포트,
// 재임포트, 깨진 문서, 없는 의존.
using namespace rocks;
using namespace rocks::exchange_test;
namespace exchange_control_rig_import_tests_file {

namespace {

constexpr StringView MiniBundle = "ControlRig.rxbundle";
constexpr StringView RigAsset = "/Game/Unreal/Game/A/Rig";
constexpr StringView RigFile = "Content/Unreal/Game/A/Rig.rasset";

// 이 묶음에 없는 메시와 rig를 가리킨다.
constexpr StringView Dependencies =
    R"([{"objectPath": "/Game/A/Library.Library", "class": "ControlRig", "kind": "hard"},)"
    R"( {"objectPath": "/Game/A/Mesh.Mesh", "class": "SkeletalMesh", "kind": "hard"}])";

constexpr StringView Document = R"({
"settings": {"PreviewSkeletalMesh": {"objectPath": "/Game/A/Mesh.Mesh"}},
"data": {"rigType": "IndependentRig",
  "elements": [
    {"type": "Bone", "name": "root", "imported": true, "parents": [], "local": {}},
    {"type": "Bone", "name": "hand", "imported": true,
      "parents": [{"type": "Bone", "name": "root"}],
      "local": {"Translation": {"X": 0, "Y": 0, "Z": 50}}},
    {"type": "Control", "name": "hand_ctrl", "parents": [], "offset": {}, "shape": {},
      "value": 0.5, "minimum": 0, "maximum": 1, "settings": {"ControlType": "Float",
        "LimitEnabled": [{"bMinimum": true, "bMaximum": true}]}}],
  "variables": [{"name": "ReachWeight", "type": "float", "typeObject": "", "isArray": false,
    "isPublic": true, "tooltip": "", "value": 0.75}],
  "graphs": [], "modules": [], "connections": [], "types": []}})";

// rig 하나의 묶음을 scene 아래에 쓰고 그 절대 경로를 path에 둔다.
bool WriteRig(Scene& scene, Span<const JsonEdit> edits, StringBuilderBase& path) noexcept {
    JsonDocument source(scene.allocator);
    StringBuilder<> body(scene.allocator);
    if (!source.Parse(Document).Succeeded() ||
        !ToText(source.Root(), edits, scene.allocator, body)) {
        return false;
    }

    // body는 {"settings": ..., "data": ...}다. 여는 괄호 뒤에 나머지 키를 넣는다.
    const usize open = body.View().Find("{");
    StringBuilder<4096> asset(scene.allocator);
    StringBuilder<256> file(scene.allocator);
    StringBuilder<256> manifest(scene.allocator);
    return asset.TryAppendFormat(
               "{{\"objectPath\": \"/Game/A/Rig.Rig\", \"class\": \"ControlRig\", \"ueClass\": "
               "\"/Script/ControlRigDeveloper.ControlRigBlueprint\", \"dependencies\": {}, "
               "\"diagnostics\": [],",
               Dependencies) &&
           asset.TryAppend(body.View().SliceBytes(open + 1, body.View().ByteCount() - open - 1)) &&
           file.TryAppendFormat("{}/assets/Game/A/Rig.json", MiniBundle) &&
           scene.WriteText(file.View(), asset.View()) &&
           manifest.TryAppendFormat("{}/bundle.json", MiniBundle) &&
           scene.WriteText(
               manifest.View(),
               "{\"formatVersion\": 2, \"exporter\": {\"plugin\": \"RocksExport\", "
               "\"pluginVersion\": \"1.0.0\", \"engineVersion\": \"5.8.4\", \"engineCommit\": "
               "\"0\"}, \"projectSettings\": {\"substrate\": false, \"retainJpegFormat\": true}, "
               "\"assets\": [{\"objectPath\": \"/Game/A/Rig.Rig\", \"class\": \"ControlRig\", "
               "\"file\": \"assets/Game/A/Rig.json\"}], \"redirects\": []}\n") &&
           path.TryAppendFormat("{}/{}", scene.root.Root(), MiniBundle);
}

bool Ran(const Tool& tool, int32 code, StringView expected) noexcept {
    if (code == 0 && tool.Out(expected)) {
        return true;
    }

    tool.Print("Control Rig import");
    return false;
}

} // namespace

// asset-import-unreal: 새로 만들고, 고친 값은 재임포트가 되돌린다. 바뀌지 않은 rig의 파일은
// bytes까지 같다.
TEST(UnrealExchangeControlRig_ImportCommand) {
    CHECK(ExchangeServiceImporterName(ExchangeClass::ControlRig) == UnrealControlRigImporterName);
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        Scene scene(allocator, "ctr13b-command");
        REQUIRE(scene.ready);
        Tool tool(allocator);
        StringBuilder<512> bundle(allocator);
        REQUIRE(WriteRig(scene, {}, bundle));
        const StringView run[] = {bundle.View(), scene.project.View()};
        // 없는 메시와 없는 rig는 막지 않고 알린다.
        CHECK(Ran(tool, tool.Unreal(run),
                  "asset-import-unreal: 1 created, 0 reimported, 0 failed, 0 skipped"));
        CHECK(tool.Error("MissingUnrealDependency") && tool.Error("/Game/A/Mesh.Mesh") &&
              tool.Error("/Game/A/Library.Library"));
        const StringView info[] = {RigAsset, scene.project.View()};
        CHECK(Ran(tool, tool.Info(info), "hand_ctrl"));
        CHECK(tool.Out("ReachWeight"));
        String before(allocator);
        REQUIRE(Keep(tool, before));
        Array<char> file(allocator);
        Array<char> again(allocator);
        REQUIRE(scene.ReadBytes(RigFile, file));
        const auto isSameFile = [&]() noexcept {
            return scene.ReadBytes(RigFile, again) &&
                   StringView(again.Data(), again.Size()) == StringView(file.Data(), file.Size());
        };
        const StringView importInfo[] = {RigAsset, "--import", scene.project.View()};
        CHECK(Ran(tool, tool.Info(importInfo), "import.importer=unreal_control_rig 1 current"));

        const StringView edit[] = {RigAsset, "variables[0].name=Edited", scene.project.View()};
        CHECK(Ran(tool, tool.Set(edit), ""));
        CHECK(tool.Info(info) == 0 && tool.Out("Edited"));
        CHECK(Ran(tool, tool.Unreal(run),
                  "asset-import-unreal: 0 created, 1 reimported, 0 failed, 0 skipped"));
        CHECK(tool.Info(info) == 0 && !tool.Out("Edited"));
        CHECK(StringView(tool.captured.out.View()) == before.View());
        CHECK(isSameFile());

        // 깨진 문서는 에셋을 바꾸지 않는다.
        bundle.Clear();
        const JsonEdit broken{"data.elements", "1"};
        REQUIRE(WriteRig(scene, Span<const JsonEdit>(&broken, 1), bundle));
        CHECK(tool.Unreal(run) != 0 && tool.Error("CorruptBundle"));
        CHECK(isSameFile());

        // 요소가 줄어든 rig다.
        bundle.Clear();
        const JsonEdit fewer{"data.elements.2", ""};
        REQUIRE(WriteRig(scene, Span<const JsonEdit>(&fewer, 1), bundle));
        CHECK(Ran(tool, tool.Unreal(run),
                  "asset-import-unreal: 0 created, 1 reimported, 0 failed, 0 skipped"));
        CHECK(tool.Info(info) == 0 && !tool.Out("hand_ctrl") && tool.Out("hand"));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

namespace {

// Library와 그것을 쓰는 Rig, 두 에셋의 묶음 name을 쓴다.
bool WritePair(Scene& scene, StringView name, StringView library, StringView rig,
               StringBuilderBase& path) noexcept {
    StringBuilder<256> file(scene.allocator);
    const auto write = [&](StringView place, StringView text) noexcept {
        file.Clear();
        return file.TryAppendFormat("{}/{}", name, place).IsOk() &&
               scene.WriteText(file.View(), text);
    };
    return write("assets/Game/A/Library.json", library) && write("assets/Game/A/Rig.json", rig) &&
           write("bundle.json",
                 "{\"formatVersion\": 2, \"exporter\": {\"plugin\": \"RocksExport\", "
                 "\"pluginVersion\": \"1.0.0\", \"engineVersion\": \"5.8.4\", \"engineCommit\": "
                 "\"0\"}, \"projectSettings\": {\"substrate\": false, \"retainJpegFormat\": true}, "
                 "\"assets\": [{\"objectPath\": \"/Game/A/Library.Library\", \"class\": "
                 "\"ControlRig\", \"file\": \"assets/Game/A/Library.json\"}, {\"objectPath\": "
                 "\"/Game/A/Rig.Rig\", \"class\": \"ControlRig\", \"file\": "
                 "\"assets/Game/A/Rig.json\"}], \"redirects\": []}\n") &&
           path.TryAppendFormat("{}/{}", scene.root.Root(), name);
}

// 라이브러리의 함수 Reach를 부르는 rig와 그 라이브러리다. isPublic이 거짓이면 부를 수 없다.
bool WriteCaller(Scene& scene, bool isPublic, StringBuilderBase& path) noexcept {
    constexpr StringView Head =
        R"({{"objectPath": "/Game/A/{}.{}", "class": "ControlRig", "ueClass": )"
        R"("/Script/ControlRigDeveloper.ControlRigBlueprint", "dependencies": [{}], )"
        R"("diagnostics": [], "settings": {{}}, "data": {{"rigType": "IndependentRig", )"
        R"("elements": [], "variables": [], "modules": [], "connections": [], "types": [], )"
        R"("graphs": [)";
    constexpr StringView Execute =
        R"({"name": "ExecuteContext", "type": "FRigVMExecutePin", "isExecute": true, "direction": )";
    StringBuilder<4096> library(scene.allocator);
    StringBuilder<4096> caller(scene.allocator);
    const bool isMade =
        library.TryAppendFormat(Head, "Library", "Library", "") &&
        library.TryAppendFormat(
            R"({{"path": "Reach", "role": "Function", "function": {{"name": "Reach", "isPublic": )"
            R"({}, "pins": [], "variables": []}}, "nodes": [{{"name": "Entry", "kind": )"
            R"("FunctionEntry", "type": "", "pins": [{}"Output"}}]}}], "links": []}}]}}}})",
            isPublic ? StringView("true") : StringView("false"), Execute) &&
        caller.TryAppendFormat(Head, "Rig", "Rig",
                               R"({"objectPath": "/Game/A/Library.Library", "class": )"
                               R"("ControlRig", "kind": "hard"})") &&
        caller.TryAppendFormat(
            R"({{"path": "RigVMModel", "role": "Event", "nodes": [{{"name": "Begin", "kind": )"
            R"("Unit", "type": "/Script/ControlRig.RigUnit_BeginExecution", "pins": [{}"Output"}}]}}, )"
            R"({{"name": "Call", "kind": "FunctionReference", "type": "", "function": {{"owner": )"
            R"({{"objectPath": "/Game/A/Library.Library"}}, "name": "Reach"}}, "pins": [{}"IO"}}]}}], )"
            R"("links": [["Begin.ExecuteContext", "Call.ExecuteContext"]]}}]}}}})",
            Execute, Execute);
    return isMade && WritePair(scene, "Caller.rxbundle", library.View(), caller.View(), path);
}

// rigType인 rig library와 그것을 끼운 조립 rig다. 조립 rig는 모듈 rig로 used를 가리킨다.
bool WriteAssembly(Scene& scene, StringView rigType, StringView used,
                   StringBuilderBase& path) noexcept {
    constexpr StringView Module =
        R"({{"objectPath": "/Game/A/Library.Library", "class": "ControlRig", "ueClass": )"
        R"("/Script/ControlRigDeveloper.ControlRigBlueprint", "dependencies": [], )"
        R"("diagnostics": [], "settings": {{}}, "data": {{"rigType": "{}", "elements": [)"
        R"({{"type": "Connector", "name": "Base", "rules": [], "settings": {{"Type": "Primary"}}}}], )"
        R"("variables": [{{"name": "Speed", "type": "double", "typeObject": "", "isArray": false, )"
        R"("isPublic": true, "value": 1}}], "modules": [], "connections": [], "types": [], )"
        R"("graphs": []}}}})";
    constexpr StringView Assembly =
        R"({{"objectPath": "/Game/A/Rig.Rig", "class": "ControlRig", "ueClass": )"
        R"("/Script/ControlRigDeveloper.ControlRigBlueprint", "dependencies": [{{"objectPath": )"
        R"("/Game/A/Library.Library", "class": "ControlRig", "kind": "hard"}}], )"
        R"("diagnostics": [], "settings": {{}}, "data": {{"rigType": "ModularRig", )"
        R"("elements": [{{"type": "Bone", "name": "root", "imported": true}}], )"
        R"("variables": [], "types": [], "graphs": [], "modules": [{{"name": "Limb", )"
        R"("parent": "", "rig": {{"objectPath": "/Game/A/{}"}}, "overrides": [{{"name": )"
        R"("Speed", "type": "double", "typeObject": "", "isArray": false, "isPublic": true, )"
        R"("paths": ["Speed"], "value": 4}}], "bindings": []}}], "connections": [{{"connector": )"
        R"({{"type": "Connector", "name": "Limb/Base"}}, "isPostConstruction": false, )"
        R"("targets": [{{"type": "Bone", "name": "root"}}]}}]}}}})";
    StringBuilder<4096> library(scene.allocator);
    StringBuilder<4096> assembly(scene.allocator);
    return library.TryAppendFormat(Module, rigType) && assembly.TryAppendFormat(Assembly, used) &&
           WritePair(scene, "Assembly.rxbundle", library.View(), assembly.View(), path);
}

} // namespace

// 부르는 rig는 먼저 임포트한 라이브러리의 문서를 연다. 묶음에 있던 것이 아니라 프로젝트의 에셋이다.
TEST(UnrealExchangeControlRig_ImportsCallsToOtherRigs) {
    SystemAllocator allocator;
    REQUIRE(StartExchangeModule());
    for (const bool isPublic : {true, false}) {
        Scene scene(allocator, "ctr13e-library");
        REQUIRE(scene.ready);
        Tool tool(allocator);
        StringBuilder<512> bundle(allocator);
        REQUIRE(WriteCaller(scene, isPublic, bundle));
        const StringView run[] = {bundle.View(), scene.project.View()};
        CHECK(Ran(tool, tool.Unreal(run),
                  "asset-import-unreal: 2 created, 0 reimported, 0 failed, 0 skipped"));
        CHECK(tool.Error("UntranslatedRigNode") == !isPublic &&
              tool.Error("RigDisabled") == !isPublic);
        const StringView info[] = {RigAsset, "--json", scene.project.View()};
        CHECK(Ran(tool, tool.Info(info), "Rig.Forward"));
        CHECK(tool.Out("Rig.CallFunction") == isPublic);
    }
}

// 조립 rig는 먼저 임포트한 모듈 rig를 가리킨다. 다시 임포트해도 파일이 같다.
TEST(UnrealExchangeControlRig_ImportsAssemblies) {
    SystemAllocator allocator;
    REQUIRE(StartExchangeModule());
    const struct {
        StringView rigType;
        StringView used;
        bool isWhole;
        // 모듈을 뺐다고 알리는 코드다.
        StringView warning;
    } cases[] = {
        {"RigModule", "Library.Library", true, ""},
        {"RigModule", "Gone.Gone", false, "MissingUnrealDependency"},
        // 독립 rig에는 커넥터가 없어 끼울 수 없다.
        {"IndependentRig", "Library.Library", false, "UnsupportedSetting"},
    };
    for (const auto& item : cases) {
        const bool isWhole = item.isWhole;
        Scene scene(allocator, "ctr13f-assembly");
        REQUIRE(scene.ready);
        Tool tool(allocator);
        StringBuilder<512> bundle(allocator);
        REQUIRE(WriteAssembly(scene, item.rigType, item.used, bundle));
        const StringView run[] = {bundle.View(), scene.project.View()};
        CHECK(Ran(tool, tool.Unreal(run),
                  "asset-import-unreal: 2 created, 0 reimported, 0 failed, 0 skipped"));
        CHECK(isWhole ? !tool.Error("MissingUnrealDependency") && !tool.Error("UnsupportedSetting")
                      : tool.Error(item.warning));
        const StringView info[] = {RigAsset, "--json", scene.project.View()};
        CHECK(Ran(tool, tool.Info(info), "\"root\""));
        CHECK(tool.Out("Limb") == isWhole && tool.Out("Speed") == isWhole &&
              tool.Out("Base") == isWhole);
        Array<char> before(allocator);
        Array<char> after(allocator);
        REQUIRE(scene.ReadBytes(RigFile, before));
        CHECK(Ran(tool, tool.Unreal(run), "0 created, 2 reimported, 0 failed"));
        REQUIRE(scene.ReadBytes(RigFile, after));
        CHECK(StringView(before.Data(), before.Size()) == StringView(after.Data(), after.Size()));
    }
}

} // namespace exchange_control_rig_import_tests_file
