#include "ExchangeControlRigTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <ControlRig/ControlRigHierarchy.h>
#include <ControlRig/RigNodeRegistry.h>
#include <ControlRigTools/ControlRigAssetCompiler.h>
#include <ControlRigTools/ControlRigDocumentNodeRegistry.h>
#include <NodeGraph/GraphSchema.h>
#include <TestSupport/NFailAllocator.h>
#include <stdio.h>

// 교환 Control Rig의 요소를 옮기는 시험이다(Docs/Design/UnrealExchange 28.4절): 종류와 부모, 이름,
// 빠지는 요소, 메타데이터, 형식 거부, 에셋에 쓰기, 할당 실패. 컨트롤과 변수와 모듈 rig는 옆 파일에
// 있다.
using namespace rocks;
using namespace rocks::exchange_test;
namespace exchange_control_rig_tests_file {

namespace {

using Row = ExchangeControlRigRow;

constexpr StringView Elements = R"([
  {"type": "Bone", "name": "root", "imported": true, "parents": [],
    "local": {"Translation": {"X": 1, "Y": 2, "Z": 3}},
    "metadata": [{"name": "Tags", "type": "NameArray", "value": ["body", "core", "body"]},
      {"name": "Mass", "type": "Float", "value": 2.5},
      {"name": "Pole", "type": "RigElementKeyArray",
        "value": [{"Type": "Null", "Name": "space"}, {"Type": "None", "Name": "None"}]}]},
  {"type": "Bone", "name": "hand", "imported": false,
    "parents": [{"type": "Bone", "name": "root"}],
    "local": {"Rotation": {"X": 0, "Y": 0, "Z": 1, "W": 0}, "Scale3D": {"X": 2, "Y": 2, "Z": 2}}},
  {"type": "Null", "name": "space", "parents": [
      {"type": "Bone", "name": "root", "weight": {"Location": 1, "Rotation": 0.5, "Scale": 0.25}},
      {"type": "Bone", "name": "hand", "weight": {"Location": 0, "Rotation": 0.5, "Scale": 0.75}}],
    "local": {}},
  {"type": "Curve", "name": "blink", "value": 0},
  {"type": "Socket", "name": "grip", "parents": [{"type": "Bone", "name": "hand"}], "local": {}}])";

constexpr StringView Settings = R"({
  "PreviewSkeletalMesh": {"objectPath": "/Game/A/Mesh.Mesh"},
  "SourceHierarchyImport": {"objectPath": "/Game/A/Skeleton.Skeleton"},
  "SourceCurveImport": null, "ShapeLibraries": [], "RigModuleSettings": {}})";

constexpr StringView Control = R"([{"type": "Control", "name": "hand", "parents": [],
  "offset": {"Translation": {"X": 0, "Y": 0, "Z": 5}}, "value": 0.5, "minimum": 0, "maximum": 1,
  "settings": {"ControlType": "Float", "LimitEnabled": [{"bMinimum": true, "bMaximum": true}]}}])";

constexpr StringView Variable = R"([{"name": "Speed", "type": "double", "typeObject": "",
  "isArray": false, "isPublic": true, "tooltip": "How fast", "value": 2.5}])";

// 쓴 에셋이 쿠킹할 때처럼 컴파일되는지 본다.
bool Compiles(ControlRigImportScene& scene) noexcept {
    RigNodeRegistry nodes(scene.allocator);
    ControlRigDocumentNodeRegistry documentNodes(scene.allocator, scene.names, nodes);
    if (!RegisterBuiltInRigNodes(nodes) || !documentNodes.Update()) {
        return false;
    }

    nodegraph::GraphDiagnosticList diagnostics(scene.allocator);
    Array<uint8> program(scene.allocator);
    return CompileControlRigAsset(scene.Rig(), documentNodes, scene.allocator, diagnostics,
                                  program) &&
           !program.IsEmpty();
}

constexpr StringView Everything = R"([
  {"type": "Bone", "name": "arm/root", "imported": true},
  {"type": "Bone", "name": "arm_root", "imported": true,
    "metadata": [{"name": "to", "type": "Name", "value": "arm/root"}]},
  {"type": "Reference", "name": "world", "parents": [{"type": "Bone", "name": "arm/root"}]},
  {"type": "Physics", "name": "body", "parents": [{"type": "Reference", "name": "world"}]},
  {"type": "Control", "name": "hand", "imported": true,
    "parents": [{"type": "Physics", "name": "body"}], "value": 1, "minimum": 0, "maximum": 2,
    "settings": {"ControlType": "Float", "DisplayName": "Hand",
      "LimitEnabled": [{"bMinimum": true}]}},
  {"type": "Connector", "name": "Root", "rules": [], "settings": {"Type": "Primary"}},
  {"type": "Connector", "name": "Aim/At",
    "settings": {"Type": "Secondary", "Description": "Where it looks"},
    "rules": [{"type": "/Script/ControlRig.RigAndConnectionRule", "children": [
      {"type": "/Script/ControlRig.RigTagConnectionRule", "properties": {"Tag": "hand"}}]}]}])";

constexpr StringView RenamedVariable = R"([{"name": "a/b", "type": "FString", "typeObject": "",
  "isArray": false, "isPublic": true, "tooltip": "", "value": "word"},
  {"name": "a_b", "type": "double", "typeObject": "", "isArray": false, "isPublic": true,
    "tooltip": "", "value": 1}])";

// 할당이 어디서 실패해도 오류로 끝나고 새는 것이 없다.
void CheckAllocationFailures(ControlRigImportScene& scene,
                             const ExchangeControlRigInput& input) noexcept {
    test::NFailAllocator failing(scene.allocator);
    const usize live = scene.allocator.Stats().liveAllocations;
    bool isFinished = false;
    for (uint64 attempt = 1; !isFinished && attempt < 2000; ++attempt) {
        ExchangeControlRig rig(failing);
        ExchangeMeshFailure failure;
        failing.FailOnAttempt(attempt);
        const auto built = rig.Build(input, failure);
        isFinished = failing.Attempts() < attempt;
        CHECK(isFinished ? built.IsOk()
                         : built.Error() == ErrorCode::OutOfMemory &&
                               failure.code == AssetDiagnosticCode::None);
    }

    failing.DisableFailure();
    CHECK(isFinished && scene.allocator.Stats().liveAllocations == live);
}

} // namespace

TEST(UnrealExchangeControlRig_ConvertsElements) {
    ControlRigImportScene scene;
    REQUIRE(scene.ready);
    ControlRigAttempt attempt(scene, {.elements = Elements, .settings = Settings});
    REQUIRE(attempt.Clean());
    CHECK(attempt.rig.Type() == ExchangeControlRigType::IndependentRig &&
          attempt.rig.PreviewMesh() == ControlRigMeshId &&
          attempt.rig.SkeletonSource() == ControlRigSkeletonId);
    REQUIRE(attempt.rig.Elements().Size() == 5 && attempt.rig.Controls().IsEmpty() &&
            attempt.rig.Connectors().IsEmpty() && attempt.rig.Variables().IsEmpty());

    const ControlRigElement& root = attempt.rig.Elements()[0];
    CHECK(root.kind == RigElementKind::Bone && root.name == scene.Text("root") &&
          root.isFromSkeleton && root.parents.IsEmpty() &&
          root.transform.translation == Vec3d(1.0, 2.0, 3.0));
    // 같은 태그는 하나만 남는다.
    CHECK(root.tags.Size() == 2 && root.tags[0] == scene.Text("body") &&
          root.tags[1] == scene.Text("core"));
    REQUIRE(root.metadata.Size() == 2);
    CHECK(root.metadata[0].name == scene.Text("Mass") &&
          root.metadata[0].type == RigValueType::Float && !root.metadata[0].isArray &&
          HasNumbers(root.metadata[0].value.numbers.View(), 2.5));
    const ControlRigMetadata& pole = root.metadata[1];
    CHECK(pole.type == RigValueType::Element && pole.isArray &&
          HasNumbers(pole.value.numbers.View(), static_cast<int>(RigElementKind::Pivot),
                     static_cast<int>(RigElementKey{}.kind)));
    REQUIRE(pole.value.names.Size() == 2);
    CHECK(pole.value.names[0] == scene.Text("space") && pole.value.names[1].IsNone());

    const ControlRigElement& hand = attempt.rig.Elements()[1];
    CHECK(!hand.isFromSkeleton && hand.parents.Size() == 1 &&
          hand.parents[0].name == scene.Text("root") && hand.parents[0].weight == Vec3d::One() &&
          hand.transform.rotation == Quatd(0.0, 0.0, 1.0, 0.0) &&
          hand.transform.scale == Vec3d(2.0, 2.0, 2.0));

    const ControlRigElement& space = attempt.rig.Elements()[2];
    REQUIRE(space.kind == RigElementKind::Pivot && space.parents.Size() == 2);
    CHECK(space.parents[0].weight == Vec3d(1.0, 0.5, 0.25) &&
          space.parents[1].weight == Vec3d(0.0, 0.5, 0.75));
    CHECK(attempt.rig.Elements()[3].kind == RigElementKind::Curve &&
          attempt.rig.Elements()[4].kind == RigElementKind::Socket &&
          attempt.rig.Elements()[4].parents[0].name == scene.Text("hand"));
}

TEST(UnrealExchangeControlRig_ConvertsMetadataTypes) {
    ControlRigImportScene scene;
    REQUIRE(scene.ready);
    ControlRigAttempt attempt(scene, {.elements = R"([
      {"type": "Bone", "name": "root", "metadata": [
        {"name": "a", "type": "Bool", "value": true},
        {"name": "b", "type": "Int32", "value": -3},
        {"name": "c", "type": "Name", "value": "word"},
        {"name": "d", "type": "Vector", "value": {"X": 1, "Y": 2, "Z": 3}},
        {"name": "e", "type": "Rotator", "value": {"Pitch": 10, "Yaw": 20, "Roll": 30}},
        {"name": "f", "type": "Quat", "value": {"X": 1, "Y": 0, "Z": 0, "W": 0}},
        {"name": "g", "type": "Transform", "value": {"Translation": {"X": 1, "Y": 2, "Z": 3},
          "Rotation": {"X": 0, "Y": 0, "Z": 0, "W": 1}, "Scale3D": {"X": 4, "Y": 5, "Z": 6}}},
        {"name": "h", "type": "LinearColor", "value": {"R": 0.1, "G": 0.2, "B": 0.3, "A": 0.4}},
        {"name": "i", "type": "VectorArray", "value": []},
        {"name": "Tags", "type": "Name", "value": "not a list"}]}])"});
    REQUIRE(attempt.Clean() && attempt.rig.Elements().Size() == 1);
    const Array<ControlRigMetadata>& items = attempt.rig.Elements()[0].metadata;
    REQUIRE(items.Size() == 10);
    CHECK(items[0].type == RigValueType::Bool && HasNumbers(items[0].value.numbers.View(), 1));
    CHECK(items[1].type == RigValueType::Int && HasNumbers(items[1].value.numbers.View(), -3));
    CHECK(items[2].type == RigValueType::Name && items[2].value.numbers.IsEmpty() &&
          items[2].value.names.Size() == 1 && items[2].value.names[0] == scene.Text("word"));
    CHECK(items[3].type == RigValueType::Vec3 &&
          HasNumbers(items[3].value.numbers.View(), 1, 2, 3));
    CHECK(items[4].type == RigValueType::Rotator &&
          HasNumbers(items[4].value.numbers.View(), 10, 20, 30));
    CHECK(items[5].type == RigValueType::Quaternion &&
          HasNumbers(items[5].value.numbers.View(), 1, 0, 0, 0));
    CHECK(items[6].type == RigValueType::Transform &&
          HasNumbers(items[6].value.numbers.View(), 0, 0, 0, 1, 1, 2, 3, 4, 5, 6));
    CHECK(items[7].type == RigValueType::Color &&
          HasNumbers(items[7].value.numbers.View(), 0.1, 0.2, 0.3, 0.4));
    CHECK(items[8].isArray && items[8].value.numbers.IsEmpty());
    // 태그는 이름의 배열일 때만 태그다.
    CHECK(items[9].name == scene.Text("Tags") && attempt.rig.Elements()[0].tags.IsEmpty());

    // 만든 값은 모두 rig가 읽을 수 있는 모양이다.
    for (const ControlRigMetadata& item : items) {
        RigArray read(RigValueType::Float, scene.allocator);
        CHECK(ReadControlRigValue(item.value, item.type, item.isArray, read));
    }
}

// '/'는 모듈의 경계라 '_'가 된다. 바뀌지 않는 이름이 먼저 자리를 차지하고, 요소를 가리키는 값도
// 함께 바뀐다.
TEST(UnrealExchangeControlRig_RenamesElements) {
    ControlRigImportScene scene;
    REQUIRE(scene.ready);
    ControlRigAttempt attempt(scene, {.elements = R"([
      {"type": "Bone", "name": "arm/hand"},
      {"type": "Bone", "name": "arm_hand", "parents": [{"type": "Bone", "name": "arm/hand"}]},
      {"type": "Null", "name": "arm/hand", "metadata": [{"name": "to", "type": "RigElementKeyArray",
        "value": [{"Type": "Bone", "Name": "arm/hand"}, {"Type": "Null", "Name": "arm/hand"},
          {"Type": "Bone", "Name": "arm_hand"}, {"Type": "Bone", "Name": "x/y"}]}]}])",
                                      .variables = R"([{"name": "a/b", "type": "FRigElementKey",
        "typeObject": "/Script/ControlRig.RigElementKey", "isArray": false,
        "value": {"Type": "Bone", "Name": "arm/hand"}}])"});
    REQUIRE(attempt.Clean() && attempt.rig.Elements().Size() == 3);
    const Name renamed = scene.Text("arm_hand_1");
    CHECK(attempt.rig.Elements()[0].name == renamed &&
          attempt.rig.Elements()[1].name == scene.Text("arm_hand") &&
          attempt.rig.Elements()[1].parents[0].name == renamed);
    // 종류가 다르면 이름이 같아도 된다.
    const ControlRigElement& pivot = attempt.rig.Elements()[2];
    CHECK(pivot.name == scene.Text("arm_hand"));
    const Array<Name>& targets = pivot.metadata[0].value.names;
    REQUIRE(targets.Size() == 4);
    CHECK(targets[0] == renamed && targets[1] == scene.Text("arm_hand") &&
          targets[2] == scene.Text("arm_hand") && targets[3] == scene.Text("x/y"));
    REQUIRE(attempt.rig.Variables().Size() == 1);
    CHECK(attempt.rig.Variables()[0].name == scene.Text("a_b") &&
          attempt.rig.Variables()[0].defaultValue.names[0] == renamed);
}

// Rocks에 없는 요소를 따르던 것은 자리를 지킨 채 그 위를 따른다.
TEST(UnrealExchangeControlRig_FollowsParentsOfDroppedElements) {
    ControlRigImportScene scene;
    REQUIRE(scene.ready);
    ControlRigAttempt attempt(scene, {.elements = R"([
      {"type": "Bone", "name": "root", "local": {"Translation": {"X": 100, "Y": 0, "Z": 0}}},
      {"type": "Reference", "name": "world", "parents": [{"type": "Bone", "name": "root"}],
        "local": {"Translation": {"X": 0, "Y": 10, "Z": 0},
                  "Rotation": {"X": 0, "Y": 0, "Z": 1, "W": 0}}},
      {"type": "Physics", "name": "body", "parents": [{"type": "Reference", "name": "world"}],
        "local": {"Translation": {"X": 1, "Y": 0, "Z": 0}}},
      {"type": "Null", "name": "under", "parents": [{"type": "Physics", "name": "body"}],
        "local": {"Translation": {"X": 0, "Y": 0, "Z": 7}}},
      {"type": "Null", "name": "both", "parents": [
          {"type": "Reference", "name": "world", "weight": {"Location": 0.5}},
          {"type": "Bone", "name": "root", "weight": {"Location": 0.25}}],
        "local": {"Translation": {"X": 0, "Y": 0, "Z": 7}}},
      {"type": "Reference", "name": "free", "local": {"Translation": {"X": 3, "Y": 0, "Z": 0}}},
      {"type": "Null", "name": "top", "parents": [{"type": "Reference", "name": "free"}],
        "local": {}}])"});
    REQUIRE(attempt.Built() && attempt.rig.Warnings().Size() == 4);
    CHECK(attempt.Has("both", Row::Elements) && attempt.Has("world", Row::Elements) &&
          attempt.Has("body", Row::Elements) && attempt.Has("free", Row::Elements));
    REQUIRE(attempt.rig.Elements().Size() == 4);
    const ControlRigElement& under = attempt.rig.Elements()[1];
    CHECK(under.parents.Size() == 1 && under.parents[0].name == scene.Text("root") &&
          rig_test::NearTransform(
              under.transform,
              Transform3d(Quatd(0.0, 0.0, 1.0, 0.0), Vec3d(-1.0, 10.0, 7.0), Vec3d::One())));
    // 다른 부모도 따르면 그것만 빼고 알린다.
    const ControlRigElement& both = attempt.rig.Elements()[2];
    CHECK(both.parents.Size() == 1 && both.parents[0].weight.x == 0.25 &&
          both.transform.translation == Vec3d(0.0, 0.0, 7.0));
    const ControlRigElement& top = attempt.rig.Elements()[3];
    CHECK(top.parents.IsEmpty() && top.transform.translation == Vec3d(3.0, 0.0, 0.0));
}

// UE는 가중이 0인 부모를 따르지 않는다. 뺀 부모와 남는 부모 가운데 누구를 따르는지에 따라 다르다.
TEST(UnrealExchangeControlRig_WeighsDroppedParents) {
    ControlRigImportScene scene;
    REQUIRE(scene.ready);
    constexpr StringView None = R"({"Location": 0, "Rotation": 0, "Scale": 0})";
    constexpr StringView Whole = R"({"Location": 1, "Rotation": 1, "Scale": 1})";
    constexpr StringView Move = R"({"Location": 1, "Rotation": 0, "Scale": 0})";
    constexpr StringView Turn = R"({"Location": 0, "Rotation": 1, "Scale": 1})";
    const struct {
        StringView world;
        StringView hand;
        // 남는 부모의 수, 자리, 경고다. 뺀 요소의 경고 하나는 언제나 있다.
        usize parents;
        double place;
        bool isWarned;
    } cases[] = {
        // 뺀 것만 따른다. hand는 가중이 0인 채로 남고 world의 부모가 더해진다.
        {Whole, None, 2, 10.0, false},
        // 뺀 것을 따르지 않는다.
        {None, Whole, 1, 0.0, false},
        {None, None, 1, 0.0, false},
        // 둘을 섞거나 성분마다 다르게 따르면 하나로 옮길 수 없다.
        {Whole, Whole, 1, 0.0, true},
        {Move, Turn, 1, 0.0, true},
        {Move, None, 1, 0.0, true},
    };
    for (const auto& item : cases) {
        StringBuilder<> elements(scene.allocator);
        REQUIRE(elements.TryAppendFormat(
            R"([{{"type": "Bone", "name": "root"}}, {{"type": "Bone", "name": "hand"}},
              {{"type": "Reference", "name": "world", "parents": [{{"type": "Bone", "name": "root"}}],
                "local": {{"Translation": {{"X": 10, "Y": 0, "Z": 0}}}}}},
              {{"type": "Null", "name": "space", "parents": [
                {{"type": "Reference", "name": "world", "weight": {}}},
                {{"type": "Bone", "name": "hand", "weight": {}}}]}}])",
            item.world, item.hand));
        ControlRigAttempt attempt(scene, {.elements = elements.View()});
        REQUIRE(attempt.Built() && attempt.rig.Elements().Size() == 3);
        CHECK(attempt.rig.Warnings().Size() == (item.isWarned ? 2u : 1u) &&
              attempt.Has("space", Row::Elements) == item.isWarned);
        const ControlRigElement& space = attempt.rig.Elements()[2];
        REQUIRE(space.parents.Size() == item.parents);
        CHECK(space.parents[0].name == scene.Text("hand") &&
              space.transform.translation == Vec3d(item.place, 0.0, 0.0));
        if (item.parents == 2) {
            CHECK(space.parents[0].weight == Vec3d::Zero() &&
                  space.parents[1].name == scene.Text("root") &&
                  space.parents[1].weight == Vec3d::One());
        }
    }

    // 뺀 요소를 따라 올라가 닿은 부모가 이미 있으면 하나로 합친다.
    ControlRigAttempt same(scene, {.elements = R"([
      {"type": "Bone", "name": "root"},
      {"type": "Reference", "name": "world", "parents": [{"type": "Bone", "name": "root"}]},
      {"type": "Null", "name": "space", "parents": [
        {"type": "Bone", "name": "root", "weight": {"Location": 0, "Rotation": 0, "Scale": 0}},
        {"type": "Reference", "name": "world"}]}])"});
    REQUIRE(same.Built() && same.rig.Warnings().Size() == 1);
    CHECK(same.rig.Elements()[1].parents.Size() == 1 &&
          same.rig.Elements()[1].parents[0].weight == Vec3d::One());
}

// 요소를 가리키는지 모르는 이름은 고치지 않고 알린다.
TEST(UnrealExchangeControlRig_WarnsAboutOldNames) {
    ControlRigImportScene scene;
    REQUIRE(scene.ready);
    constexpr StringView Renamed = R"([{"type": "Bone", "name": "arm/hand", "metadata": [
      {"name": "to", "type": "Name", "value": "word"}]}])";
    constexpr StringView Words = R"([{"name": "V", "type": "FString", "typeObject": "",
      "isArray": true, "value": ["word", "other"]}])";
    ControlRigAttempt clean(scene, {.elements = Renamed, .variables = Words});
    CHECK(clean.Clean());
    const JsonEdit metadata{"data.elements.0.metadata.0.value", R"("Arm/Hand")"};
    ControlRigAttempt first(scene, {.elements = Renamed, .variables = Words},
                            Span<const JsonEdit>(&metadata, 1));
    CHECK(first.Warned("arm/hand", Row::Elements) &&
          first.rig.Elements()[0].metadata[0].value.names[0] == scene.Text("arm/hand"));
    const JsonEdit variable{"data.variables.0.value.0", R"("arm/hand")"};
    ControlRigAttempt second(scene, {.elements = Renamed, .variables = Words},
                             Span<const JsonEdit>(&variable, 1));
    CHECK(second.Warned("V", Row::Variables));
}

// 이름이 많이 겹쳐도 번호를 1부터 다시 세지 않고, 뺀 요소의 긴 사슬도 한 번만 올라간다.
TEST(UnrealExchangeControlRig_HandlesManyElements) {
    ControlRigImportScene scene;
    REQUIRE(scene.ready);
    // '/'와 '_'를 섞은 이름 1024개는 모두 a_a_a_a_a_a_a_a_a_a_a가 된다.
    constexpr uint32 Count = 1024;
    StringBuilder<> elements(scene.allocator);
    REQUIRE(elements.TryAppend("["));
    for (uint32 index = 0; index < Count; ++index) {
        StringBuilder<64> name(scene.allocator);
        for (uint32 bit = 0; bit < 10; ++bit) {
            REQUIRE(name.TryAppend((index >> bit) % 2 == 0 ? "a_" : "a/"));
        }

        REQUIRE(elements.TryAppendFormat(R"({}{{"type": "Bone", "name": "{}a"}})",
                                         index == 0 ? "" : ", ", name.View()));
    }

    // p0 ← p1 ← p2 …를 따르는 요소가 하나씩 있다.
    for (uint32 index = 0; index < Count; ++index) {
        StringBuilder<64> parent(scene.allocator);
        REQUIRE(index == 0
                    ? parent.TryAppend(R"("type": "Bone", "name": "a/a_a_a_a_a_a_a_a_a_a")")
                    : parent.TryAppendFormat(R"("type": "Physics", "name": "p{}")", index - 1));
        REQUIRE(elements.TryAppendFormat(
            R"(, {{"type": "Physics", "name": "p{}", "parents": [{{{}}}],
              "local": {{"Translation": {{"X": 1, "Y": 0, "Z": 0}}}}}},
              {{"type": "Null", "name": "n{}", "parents": [{{"type": "Physics", "name": "p{}"}}]}})",
            index, parent.View(), index, index));
    }

    REQUIRE(elements.TryAppend("]"));
    ControlRigAttempt attempt(scene, {.elements = elements.View()});
    REQUIRE(attempt.Built() && attempt.rig.Elements().Size() == 2 * Count);
    CHECK(attempt.rig.Elements()[0].name == scene.Text("a_a_a_a_a_a_a_a_a_a_a") &&
          attempt.rig.Elements()[Count - 1].name == scene.Text("a_a_a_a_a_a_a_a_a_a_a_1023"));
    for (uint32 index = 0; index < Count; ++index) {
        const ControlRigElement& end = attempt.rig.Elements()[Count + index];
        REQUIRE(end.parents.Size() == 1);
        CHECK(end.parents[0].name == attempt.rig.Elements()[1].name &&
              end.transform.translation == Vec3d(index + 1.0, 0.0, 0.0));
    }
}

// 옮기지 않는 목록은 말없이 버리지 않는다.
TEST(UnrealExchangeControlRig_WarnsAboutMissingParts) {
    ControlRigImportScene scene;
    REQUIRE(scene.ready);
    ControlRigAttempt modular(
        scene,
        {.rigType = "ModularRig",
         .graphs = R"([{"path": "RigVMModel", "role": "Event", "nodes": [{"name": "A"}]}])"});
    CHECK(modular.Warned("data.graphs", Row::Graphs));
    // UE의 조립 rig에는 빈 그래프가 늘 있다.
    ControlRigAttempt empty(
        scene, {.rigType = "ModularRig",
                .graphs = R"([{"path": "RigVMModel", "role": "Event", "nodes": []}])"});
    CHECK(empty.Clean());
    ControlRigAttempt modules(scene, {.modules = R"([{"name": "Arm"}])"});
    CHECK(modules.Warned("data.modules", Row::Modules));
    ControlRigAttempt connections(scene, {.connections = "[{}]"});
    CHECK(connections.Warned("data.modules", Row::Modules));
    ControlRigAttempt brokenModules(scene, {.modules = "{}"});
    CHECK(brokenModules.Rejected(Row::Modules));
    ControlRigAttempt broken(scene, {.graphs = "{}"});
    CHECK(broken.Rejected(Row::Graphs));
}

TEST(UnrealExchangeControlRig_WarnsAboutElements) {
    ControlRigImportScene scene;
    REQUIRE(scene.ready);
    const struct {
        JsonEdit edit;
        StringView key;
    } cases[] = {
        {{"data.elements.0.metadata.1.type", R"("Matrix")"}, "root"},
        {{"data.elements.0.metadata.1.name", R"("None")"}, "root"},
        {{"data.elements.0.metadata.1.value", R"("much")"}, "root"},
        {{"data.elements.1.local.Rotation.Z", "0"}, "hand"},
        {{"data.elements.1.parents.0.name", R"("nobody")"}, "hand"},
        // 본은 부모가 하나다.
        {{"data.elements.1.parents.+", R"({"type": "Null", "name": "space"})"}, "hand"},
        {{"data.elements.3.value", "0.5"}, "blink"},
        {{"data.elements.+", R"({"type": "Connector", "name": "Root", "settings": {}})"}, "Root"},
    };
    for (const auto& item : cases) {
        ControlRigAttempt attempt(scene, {.elements = Elements},
                                  Span<const JsonEdit>(&item.edit, 1));
        const bool isWarned = attempt.Warned(item.key, Row::Elements);
        CHECK(isWarned && attempt.rig.Elements().Size() == 5);
        if (!isWarned) {
            printf("    %.*s: error %d, %u warnings\n",
                   static_cast<int>(item.edit.path.ByteCount()), item.edit.path.Data(),
                   static_cast<int>(attempt.error),
                   static_cast<unsigned>(attempt.rig.Warnings().Size()));
        }
    }

    // 종류가 없는 요소는 이름이 남아 있어도 UE가 찾지 않고, 단위 길이가 아닌 회전은 UE처럼 길이를
    // 맞춘다. 둘 다 잃는 것이 없다.
    for (const JsonEdit& edit : {JsonEdit{"data.elements.0.metadata.2.value.1.Name", R"("lost")"},
                                 JsonEdit{"data.elements.1.local.Rotation.Z", "0.5"}}) {
        ControlRigAttempt attempt(scene, {.elements = Elements}, Span<const JsonEdit>(&edit, 1));
        REQUIRE(attempt.Clean() && attempt.rig.Elements().Size() == 5);
        CHECK(attempt.rig.Elements()[1].transform.rotation == Quatd(0.0, 0.0, 1.0, 0.0));
    }

    const JsonEdit newSetting{"settings.NewSetting", "1"};
    ControlRigAttempt unknown(scene, {}, Span<const JsonEdit>(&newSetting, 1));
    REQUIRE(unknown.Built() && unknown.rig.Warnings().Size() == 1);
    CHECK(unknown.rig.Warnings()[0].detail == ExchangeUnknownSettingDetail);
    const JsonEdit newList{"data.newList", "[]"};
    ControlRigAttempt list(scene, {}, Span<const JsonEdit>(&newList, 1));
    REQUIRE(list.Built() && list.rig.Warnings().Size() == 1);
    CHECK(list.rig.Warnings()[0].detail == static_cast<uint64>(Row::Rig));

    // 묶음에도 프로젝트에도 없는 에셋이다.
    for (const StringView key : {StringView("settings.PreviewSkeletalMesh"),
                                 StringView("settings.SourceHierarchyImport")}) {
        const JsonEdit gone{key, R"({"objectPath": "/Game/A/Gone.Gone"})"};
        ControlRigAttempt attempt(scene, {.settings = Settings}, Span<const JsonEdit>(&gone, 1));
        CHECK(attempt.Warned("/Game/A/Gone.Gone", Row::Sources,
                             AssetDiagnosticCode::MissingUnrealDependency) &&
              attempt.rig.PreviewMesh().IsNull() != attempt.rig.SkeletonSource().IsNull());
    }
}

TEST(UnrealExchangeControlRig_Rejects) {
    ControlRigImportScene scene;
    REQUIRE(scene.ready);
    const struct {
        JsonEdit edit;
        Row row;
    } cases[] = {
        {{"settings", "[]"}, Row::Sources},
        {{"settings.PreviewSkeletalMesh", R"("/Game/A/Mesh.Mesh")"}, Row::Sources},
        {{"data", "[]"}, Row::Rig},
        {{"data.rigType", R"("OtherRig")"}, Row::Rig},
        {{"data.elements", "{}"}, Row::Elements},
        {{"data.elements.0", "1"}, Row::Elements},
        {{"data.elements.0.type", R"("Muscle")"}, Row::Elements},
        {{"data.elements.0.name", ""}, Row::Elements},
        {{"data.elements.0.name", R"("None")"}, Row::Elements},
        {{"data.elements.0.name", R"("HAND")"}, Row::Elements},
        {{"data.elements.0.imported", "1"}, Row::Elements},
        {{"data.elements.0.metadata", "{}"}, Row::Elements},
        {{"data.elements.0.metadata.0.type", ""}, Row::Elements},
        {{"data.elements.1.parents", "{}"}, Row::Elements},
        {{"data.elements.1.parents.0.type", ""}, Row::Elements},
        {{"data.elements.2.parents.0.weight.Location", R"("all")"}, Row::Elements},
        {{"data.elements.3.value", R"("half")"}, Row::Elements},
        {{"data.variables", "{}"}, Row::Variables},
        {{"data.variables.0", "1"}, Row::Variables},
        {{"data.variables.0.name", R"("")"}, Row::Variables},
        {{"data.variables.0.isPublic", "1"}, Row::Variables},
        {{"data.variables.0.tooltip", "1"}, Row::Variables},
        {{"data.types", "{}"}, Row::Types},
        {{"data.types.+", R"({"path": "/Script/A.B", "kind": "Class"})"}, Row::Types},
        {{"data.types.+", R"({"path": "/Script/A.B", "kind": "Struct"})"}, Row::Types},
        {{"data.types.+", R"({"path": "/Script/A.B", "kind": "Enum", "fields": []})"}, Row::Types},
    };
    for (const auto& item : cases) {
        ControlRigAttempt attempt(
            scene, {.elements = Elements, .variables = Variable, .settings = Settings},
            Span<const JsonEdit>(&item.edit, 1));
        CHECK(attempt.Rejected(item.row));
        if (!attempt.Rejected(item.row)) {
            printf("    %.*s: error %d detail %llu\n", static_cast<int>(item.edit.path.ByteCount()),
                   item.edit.path.Data(), static_cast<int>(attempt.error),
                   static_cast<unsigned long long>(attempt.failure.detail));
        }
    }

    // 뺀 요소끼리 서로를 따르면 끝나지 않는다. 형식이 틀린 것으로 본다.
    ControlRigAttempt loop(scene, {.elements = R"([
      {"type": "Reference", "name": "a", "parents": [{"type": "Reference", "name": "b"}]},
      {"type": "Reference", "name": "b", "parents": [{"type": "Reference", "name": "a"}]},
      {"type": "Null", "name": "c", "parents": [{"type": "Reference", "name": "a"}]}])"});
    CHECK(loop.Rejected(Row::Elements));
}

TEST(UnrealExchangeControlRig_ChecksTheCall) {
    ControlRigImportScene scene;
    REQUIRE(scene.ready);
    ControlRigAttempt attempt(scene, {});
    REQUIRE(attempt.Clean());
    const auto isRefused = [&](const ExchangeControlRigInput& input) noexcept {
        ExchangeControlRig rig(scene.allocator);
        ExchangeMeshFailure failure;
        return rig.Build(input, failure).Error() == ErrorCode::InvalidArgument &&
               failure.code == AssetDiagnosticCode::InvalidSource;
    };
    ExchangeControlRigInput input = attempt.input;
    input.asset = nullptr;
    CHECK(isRefused(input));
    input = attempt.input;
    input.registry = nullptr;
    CHECK(isRefused(input));
    attempt.asset.exchangeClass = ExchangeClass::IKRigDefinition;
    CHECK(isRefused(attempt.input));
    attempt.asset.exchangeClass = ExchangeClass::ControlRig;
    // 한 객체는 한 번만 읽는다.
    ExchangeMeshFailure failure;
    CHECK(attempt.rig.Build(attempt.input, failure).Error() == ErrorCode::InvalidArgument);
}

TEST(UnrealExchangeControlRig_Writes) {
    ControlRigImportScene scene;
    REQUIRE(scene.ready);
    ControlRigAttempt first(scene,
                            {.elements = Elements, .variables = Variable, .settings = Settings});
    REQUIRE(first.Clean() && first.rig.Write(scene.Registry(), scene.Access(), scene.rig));
    CHECK(scene.Rig().elements.Size() == 5 && scene.Rig().controls.IsEmpty() &&
          scene.Rig().variables.Size() == 1);
    CHECK(scene.Rig().previewMesh.asset == ControlRigMeshId &&
          scene.Rig().skeletonSource.asset == ControlRigSkeletonId);
    RigHierarchy hierarchy(scene.allocator);
    CHECK(BuildRigHierarchy(scene.Rig(), hierarchy) && hierarchy.ElementCount() == 5);

    // 노드가 없는 rig도 컴파일된다.
    REQUIRE(scene.Rig().document.graphs.Size() == 1);
    const Guid mainGraph = scene.Rig().document.mainGraph;
    CHECK(mainGraph != Guid{} && Compiles(scene));

    // 다시 쓰면 사용자가 고친 것도 원본의 값으로 돌아간다.
    REQUIRE(scene.Rig().program.TryPushBack(1));
    REQUIRE(asset_test::WithBorrow<ControlRig>(
        scene.Registry(), scene.rig, [&](ControlRig& rig) noexcept {
            return scene.Registry().AddElement(scene.Access(), scene.rig, rig.modules).IsOk();
        }));
    ControlRigAttempt second(scene, {.elements = Control});
    REQUIRE(second.Clean() && second.rig.Write(scene.Registry(), scene.Access(), scene.rig));
    CHECK(scene.Rig().elements.Size() == 1 && scene.Rig().controls.Size() == 1 &&
          scene.Rig().variables.IsEmpty() && scene.Rig().modules.IsEmpty() &&
          scene.Rig().program.IsEmpty() && scene.Rig().previewMesh.asset.IsNull());
    // 주 그래프의 식별자는 그대로다.
    CHECK(scene.Rig().document.graphs.Size() == 1 && scene.Rig().document.mainGraph == mainGraph);

    // rig가 아닌 것에는 쓰지 않는다.
    ControlRigAttempt wrong(scene, {.elements = Control});
    CHECK(!wrong.rig.Write(scene.Registry(), scene.Access(), scene.root.Handle()));
}

TEST(UnrealExchangeControlRig_AllocationFailures) {
    ControlRigImportScene scene;
    REQUIRE(scene.ready);
    const ControlRigText texts[] = {
        {.elements = Elements, .variables = Variable, .settings = Settings},
        // 컨트롤, 바뀌는 이름, 뺀 요소의 사슬, 커넥터다.
        {.elements = Everything, .variables = RenamedVariable, .rigType = "RigModule"},
    };
    for (const ControlRigText& text : texts) {
        ControlRigAttempt source(scene, text);
        REQUIRE(source.Built());
        CheckAllocationFailures(scene, source.input);
    }
}

} // namespace exchange_control_rig_tests_file
