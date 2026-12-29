#include "ExchangeImportTestSupport.h"
#include "ExchangeMeshTestSupport.h"

#include <Base/InitializerList.h>
#include <ControlRigTools/ControlRigTypeHooks.h>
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

struct RigText {
    StringView name;
    StringView text;
};

// rig들의 묶음 name을 쓴다. rig의 자리는 /Game/A다.
bool WriteRigs(Scene& scene, StringView name, Span<const RigText> rigs,
               StringBuilderBase& path) noexcept {
    StringBuilder<256> file(scene.allocator);
    const auto write = [&](StringView place, StringView text) noexcept {
        file.Clear();
        return file.TryAppendFormat("{}/{}", name, place).IsOk() &&
               scene.WriteText(file.View(), text);
    };
    StringBuilder<1024> manifest(scene.allocator);
    bool isMade = manifest
                      .TryAppend("{\"formatVersion\": 2, \"exporter\": {\"plugin\": "
                                 "\"RocksExport\", \"pluginVersion\": \"1.0.0\", "
                                 "\"engineVersion\": \"5.8.4\", \"engineCommit\": \"0\"}, "
                                 "\"projectSettings\": {\"substrate\": false, "
                                 "\"retainJpegFormat\": true}, \"assets\": [")
                      .IsOk();
    StringBuilder<128> place(scene.allocator);
    for (usize index = 0; index < rigs.Size() && isMade; ++index) {
        const StringView rig = rigs[index].name;
        place.Clear();
        isMade =
            manifest.TryAppendFormat("{}{{\"objectPath\": \"/Game/A/{}.{}\", \"class\": "
                                     "\"ControlRig\", \"file\": \"assets/Game/A/{}.json\"}}",
                                     index == 0 ? StringView() : StringView(", "), rig, rig, rig) &&
            place.TryAppendFormat("assets/Game/A/{}.json", rig) &&
            write(place.View(), rigs[index].text);
    }

    return isMade && manifest.TryAppend("], \"redirects\": []}\n") &&
           write("bundle.json", manifest.View()) &&
           path.TryAppendFormat("{}/{}", scene.root.Root(), name);
}

// Library와 그것을 쓰는 Rig의 묶음이다.
bool WritePair(Scene& scene, StringView name, StringView library, StringView rig,
               StringBuilderBase& path) noexcept {
    const RigText rigs[] = {{"Library", library}, {"Rig", rig}};
    return WriteRigs(scene, name, rigs, path);
}

// 그래프만 있는 rig다. used는 쓰는 rig의 이름이고 없으면 비운다.
bool AppendRig(StringBuilderBase& out, StringView name, StringView used,
               StringView graph) noexcept {
    return out.TryAppendFormat(
               R"({{"objectPath": "/Game/A/{}.{}", "class": "ControlRig", "ueClass": )"
               R"("/Script/ControlRigDeveloper.ControlRigBlueprint", "dependencies": [)",
               name, name) &&
           (used.IsEmpty() ||
            out.TryAppendFormat(
                R"({{"objectPath": "/Game/A/{}.{}", "class": "ControlRig", "kind": "hard"}})", used,
                used)) &&
           out.TryAppendFormat(
               R"(], "diagnostics": [], "settings": {{}}, "data": {{"rigType": "IndependentRig", )"
               R"("elements": [], "variables": [], "modules": [], "connections": [], "types": [], )"
               R"("graphs": [{}]}}}})",
               graph);
}

constexpr StringView ExecutePin =
    R"({"name": "ExecuteContext", "type": "FRigVMExecutePin", "isExecute": true, "direction": )";

// rig 라이브러리의 함수를 부르는 노드와 그 앞의 연결로 그래프를 닫는다. rig가 비면 부르지 않는다.
bool AppendCall(StringBuilderBase& out, StringView before, StringView rig,
                StringView function) noexcept {
    return rig.IsEmpty()
               ? out.TryAppend(R"(], "links": []})").IsOk()
               : out.TryAppendFormat(
                        R"(, {{"name": "Call", "kind": "FunctionReference", "type": "", )"
                        R"("function": {{"owner": {{"objectPath": "/Game/A/{}.{}"}}, "name": )"
                        R"("{}"}}, "pins": [{}"IO"}}]}}], "links": [["{}.ExecuteContext", )"
                        R"("Call.ExecuteContext"]]}})",
                        rig, rig, function, ExecutePin, before)
                     .IsOk();
}

// 함수 name의 그래프다. rig의 함수 called를 부른다.
bool AppendFunction(StringBuilderBase& out, StringView name, bool isPublic, StringView rig = {},
                    StringView called = {}) noexcept {
    return out.TryAppendFormat(
               R"({{"path": "{}", "role": "Function", "function": {{"name": "{}", "isPublic": {}, )"
               R"("pins": [], "variables": []}}, "nodes": [{{"name": "Entry", "kind": )"
               R"("FunctionEntry", "type": "", "pins": [{}"Output"}}]}})",
               name, name, isPublic ? StringView("true") : StringView("false"), ExecutePin) &&
           AppendCall(out, "Entry", rig, called);
}

// 앞으로 푸는 이벤트의 그래프다. rig의 함수 called를 부른다.
bool AppendEvent(StringBuilderBase& out, StringView rig, StringView called) noexcept {
    return out.TryAppendFormat(
               R"({{"path": "RigVMModel", "role": "Event", "nodes": [{{"name": "Begin", "kind": )"
               R"("Unit", "type": "/Script/ControlRig.RigUnit_BeginExecution", "pins": )"
               R"([{}"Output"}}]}})",
               ExecutePin) &&
           AppendCall(out, "Begin", rig, called);
}

// 라이브러리의 함수 Reach를 부르는 rig와 그 라이브러리다. isPublic이 거짓이면 부를 수 없다.
bool WriteCaller(Scene& scene, bool isPublic, StringBuilderBase& path) noexcept {
    StringBuilder<2048> graph(scene.allocator);
    StringBuilder<4096> library(scene.allocator);
    StringBuilder<4096> caller(scene.allocator);
    if (!AppendFunction(graph, "Reach", isPublic) ||
        !AppendRig(library, "Library", "", graph.View())) {
        return false;
    }

    graph.Clear();
    return AppendEvent(graph, "Library", "Reach") &&
           AppendRig(caller, "Rig", "Library", graph.View()) &&
           WritePair(scene, "Caller.rxbundle", library.View(), caller.View(), path);
}

// Rig가 Middle의 함수를 부르고 그 함수가 Library의 함수를 부른다. isWhole이 거짓이면 Library에 그
// 함수가 없다.
bool WriteChain(Scene& scene, bool isWhole, StringBuilderBase& path) noexcept {
    StringBuilder<2048> graph(scene.allocator);
    StringBuilder<4096> library(scene.allocator);
    StringBuilder<4096> middle(scene.allocator);
    StringBuilder<4096> caller(scene.allocator);
    if (!AppendFunction(graph, isWhole ? "Reach" : "Other", true) ||
        !AppendRig(library, "Library", "", graph.View())) {
        return false;
    }

    graph.Clear();
    if (!AppendFunction(graph, "Pass", true, "Library", "Reach") ||
        !AppendRig(middle, "Middle", "Library", graph.View())) {
        return false;
    }

    graph.Clear();
    const bool isMade =
        AppendEvent(graph, "Middle", "Pass") && AppendRig(caller, "Rig", "Middle", graph.View());
    const RigText rigs[] = {
        {"Library", library.View()}, {"Middle", middle.View()}, {"Rig", caller.View()}};
    return isMade && WriteRigs(scene, "Chain.rxbundle", rigs, path);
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

namespace {

bool SameBytes(const Array<char>& left, const Array<char>& right) noexcept {
    return StringView(left.Data(), left.Size()) == StringView(right.Data(), right.Size());
}

} // namespace

// 고친 그래프를 지우거나 결과가 바뀔 때만 알린다. 결과와 노드의 수는 태그와 끝 줄에 남는다.
TEST(UnrealExchangeControlRig_NotesReimports) {
    SystemAllocator allocator;
    REQUIRE(StartExchangeModule());
    Scene scene(allocator, "ctr13g-notes");
    REQUIRE(scene.ready);
    Tool tool(allocator);
    StringBuilder<512> bundle(allocator);
    REQUIRE(WriteCaller(scene, true, bundle));
    const StringView run[] = {bundle.View(), scene.project.View()};
    const auto isQuiet = [&]() noexcept {
        return !tool.Error("RigGraphReplaced") && !tool.Error("RigResultChanged") &&
               !tool.Error("RigUserBroken");
    };
    CHECK(Ran(tool, tool.Unreal(run), "control rigs: 2 converted, 0 disabled"));
    CHECK(tool.Out("control rig nodes: 2 of 2 converted") && !tool.Out("not converted") &&
          !tool.Out("materials:"));
    CHECK(isQuiet());
    CHECK(scene.FileContains(RigFile, "UnrealExchange.RigResult") &&
          scene.FileContains(RigFile, "UnrealExchange.RigGraph"));
    CHECK(Ran(tool, tool.Unreal(run), "0 created, 2 reimported"));
    CHECK(isQuiet());

    // 그래프가 아닌 것을 고친 것은 그래프를 고친 것이 아니다. 배치는 그래프다.
    const StringView preview[] = {RigAsset, "previewMesh=/Game/Unreal/Game/A/Library",
                                  scene.project.View()};
    CHECK(Ran(tool, tool.Set(preview), ""));
    CHECK(Ran(tool, tool.Unreal(run), "0 created, 2 reimported"));
    CHECK(isQuiet());
    const StringView edit[] = {RigAsset, "layout.graphs[0].title=Edited", scene.project.View()};
    CHECK(Ran(tool, tool.Set(edit), ""));
    CHECK(Ran(tool, tool.Unreal(run), "0 created, 2 reimported"));
    CHECK(tool.Error("RigGraphReplaced: /Game/Unreal/Game/A/Rig: warning") &&
          !tool.Error("RigResultChanged"));
    CHECK(Ran(tool, tool.Unreal(run), "0 created, 2 reimported"));
    CHECK(isQuiet());

    // 멈췄다가 다시 돈다.
    for (const bool isPublic : {false, true}) {
        bundle.Clear();
        REQUIRE(WriteCaller(scene, isPublic, bundle));
        CHECK(Ran(tool, tool.Unreal(run),
                  isPublic ? "control rigs: 2 converted, 0 disabled"
                           : "control rigs: 1 converted, 1 disabled"));
        CHECK(tool.Error("RigResultChanged: /Game/Unreal/Game/A/Rig: warning") &&
              !tool.Error("RigGraphReplaced") && !tool.Out("not converted"));
        CHECK(tool.Out("control rig nodes: 2 of 2 converted") == isPublic &&
              tool.Out("control rig nodes: 1 of 2 converted") == !isPublic);
        CHECK(Ran(tool, tool.Unreal(run), "0 created, 2 reimported"));
        CHECK(isQuiet());
    }
}

// 옮기지 못한 노드의 종류를 모은다.
TEST(UnrealExchangeControlRig_SummarizesMissingNodes) {
    SystemAllocator allocator;
    REQUIRE(StartExchangeModule());
    Scene scene(allocator, "ctr13g-missing");
    REQUIRE(scene.ready);
    Tool tool(allocator);
    StringBuilder<512> bundle(allocator);
    const JsonEdit graphs{
        "data.graphs",
        R"([{"path": "RigVMModel", "role": "Event", "links": [], "nodes": [)"
        R"({"name": "A", "kind": "Unit", "type": "/Script/X.RigUnit_A", "pins": []},)"
        R"({"name": "B", "kind": "Unit", "type": "/Script/X.RigUnit_A", "pins": []}]}])"};
    REQUIRE(WriteRig(scene, Span<const JsonEdit>(&graphs, 1), bundle));
    const StringView run[] = {bundle.View(), scene.project.View()};
    CHECK(Ran(tool, tool.Unreal(run), "control rig nodes: 0 of 2 converted"));
    CHECK(tool.Out("control rigs: 1 converted, 0 disabled") &&
          tool.Out("control rig node not converted: /Script/X.RigUnit_A (1 rig)"));
    CHECK(scene.FileContains(RigFile, "/Script/X.RigUnit_A"));
}

// 종류마다 그것이 든 rig를 센다. 많은 것이 먼저다.
TEST(UnrealExchangeControlRig_SummarizesSeveralRigs) {
    SystemAllocator allocator;
    REQUIRE(StartExchangeModule());
    Scene scene(allocator, "ctr13g-several");
    REQUIRE(scene.ready);
    Tool tool(allocator);
    constexpr StringView Graph =
        R"({{"path": "RigVMModel", "role": "Event", "links": [], "nodes": [)"
        R"({{"name": "A", "kind": "Unit", "type": "/Script/X.RigUnit_{}", "pins": []}},)"
        R"({{"name": "B", "kind": "Unit", "type": "/Script/X.RigUnit_C", "pins": []}}]}})";
    StringBuilder<1024> graph(allocator);
    StringBuilder<2048> first(allocator);
    StringBuilder<2048> second(allocator);
    REQUIRE(graph.TryAppendFormat(Graph, "B") && AppendRig(first, "Library", "", graph.View()));
    graph.Clear();
    REQUIRE(graph.TryAppendFormat(Graph, "A") && AppendRig(second, "Rig", "", graph.View()));
    StringBuilder<512> bundle(allocator);
    REQUIRE(WritePair(scene, "Several.rxbundle", first.View(), second.View(), bundle));
    const StringView run[] = {bundle.View(), scene.project.View()};
    CHECK(
        Ran(tool, tool.Unreal(run),
            "asset-import-unreal: control rigs: 2 converted, 0 disabled\n"
            "asset-import-unreal: control rig nodes: 0 of 4 converted\n"
            "asset-import-unreal: control rig node not converted: /Script/X.RigUnit_C (2 rigs)\n"
            "asset-import-unreal: control rig node not converted: /Script/X.RigUnit_A (1 rig)\n"
            "asset-import-unreal: control rig node not converted: /Script/X.RigUnit_B (1 rig)\n"));
}

// 다시 임포트한 rig를 쓰는 rig의 함수를 부르는 rig까지 찾는다.
TEST(UnrealExchangeControlRig_ChecksUsersOfUsers) {
    SystemAllocator allocator;
    REQUIRE(StartExchangeModule());
    Scene scene(allocator, "ctr13g-chain");
    REQUIRE(scene.ready);
    Tool tool(allocator);
    tool.assets.typeHooks = {&RegisterControlRigTypeHooks, nullptr};
    StringBuilder<512> bundle(allocator);
    REQUIRE(WriteChain(scene, true, bundle));
    const StringView all[] = {bundle.View(), scene.project.View()};
    CHECK(Ran(tool, tool.Unreal(all), "control rigs: 3 converted, 0 disabled"));
    const StringView only[] = {bundle.View(), "--only=/Game/A/Library.Library",
                               scene.project.View()};
    CHECK(Ran(tool, tool.Unreal(only), "0 created, 1 reimported"));
    CHECK(!tool.Error("RigUserBroken"));

    bundle.Clear();
    REQUIRE(WriteChain(scene, false, bundle));
    CHECK(Ran(tool, tool.Unreal(only), "0 created, 1 reimported"));
    // Middle의 이벤트는 그 함수를 부르지 않으므로 Middle은 컴파일된다.
    CHECK(!tool.Error("/Game/Unreal/Game/A/Middle"));
    CHECK(tool.Error("RigUserBroken: /Game/A/Library.Library: warning BrokenUser "
                     "/Game/Unreal/Game/A/Rig\n"));
}

// 라이브러리나 모듈 rig만 다시 임포트하면 그것을 쓰는 rig를 검사한다. 쓰는 rig는 바뀌지 않는다.
TEST(UnrealExchangeControlRig_ChecksUsersOfReimportedRigs) {
    SystemAllocator allocator;
    REQUIRE(StartExchangeModule());
    for (const bool isAssembly : {false, true}) {
        Scene scene(allocator, "ctr13g-users");
        REQUIRE(scene.ready);
        Tool tool(allocator);
        // 함수를 부르는 rig의 의존은 타입 hook이 적는다.
        tool.assets.typeHooks = {&RegisterControlRigTypeHooks, nullptr};
        StringBuilder<512> bundle(allocator);
        const auto write = [&](bool isWhole) noexcept {
            bundle.Clear();
            return isAssembly ? WriteAssembly(scene, isWhole ? "RigModule" : "IndependentRig",
                                              "Library.Library", bundle)
                              : WriteCaller(scene, isWhole, bundle);
        };
        REQUIRE(write(true));
        const StringView all[] = {bundle.View(), scene.project.View()};
        CHECK(Ran(tool, tool.Unreal(all), "2 created, 0 reimported"));
        Array<char> before(allocator);
        Array<char> after(allocator);
        REQUIRE(scene.ReadBytes(RigFile, before));
        const StringView only[] = {bundle.View(), "--only=/Game/A/Library.Library",
                                   scene.project.View()};
        CHECK(Ran(tool, tool.Unreal(only), "0 created, 1 reimported"));
        CHECK(!tool.Error("RigUserBroken"));

        REQUIRE(write(false));
        CHECK(Ran(tool, tool.Unreal(only), "0 created, 1 reimported"));
        CHECK(tool.Error("RigUserBroken: /Game/A/Library.Library: warning BrokenUser "
                         "/Game/Unreal/Game/A/Rig\n"));
        REQUIRE(scene.ReadBytes(RigFile, after));
        CHECK(SameBytes(before, after));

        // 깨진 rig도 함께 임포트하면 임포터가 이미 확인한 것이다.
        CHECK(Ran(tool, tool.Unreal(all), "0 created, 2 reimported"));
        CHECK(!tool.Error("RigUserBroken"));
    }
}

} // namespace exchange_control_rig_import_tests_file
