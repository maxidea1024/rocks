#include "PlumeFunctionBench.h"

#include <Base/InitializerList.h>
#include <Localization/Text.h>
#include <Meta/GeneratedType.h>
#include <ObjectSerialization/StructRecord.h>
#include <Plume/PlumeLibraryEnums.h>
#include <Plume/PlumeLibraryVisibility.h>
#include <Plume/PlumeScriptVariable.h>
#include <Plume/PlumeScriptVersion.h>
#include <PlumeSchema/PlumeCallNodeProperties.generated.h>
#include <PlumeSchema/PlumeCallPinKey.h>
#include <PlumeSchema/PlumeConvertNodeProperties.generated.h>
#include <PlumeSchema/PlumeInputNodeProperties.generated.h>
#include <PlumeSchema/PlumeNodeKind.h>
#include <PlumeSchema/PlumePinListProperties.generated.h>
#include <PlumeSchema/PlumeStaticSwitchNodeProperties.generated.h>
#include <TestSupport/Test.h>

// PU4f2f1 Shape Location 모듈 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.19-ShapeLocationModule.ko.md 세부 f1): 변환기가 만든 자산(메타데이터·variables·static
// 서른셋·호출 쉰여덟과 노출 판 대상·노드 종류 수·vec3 ↔ position Convert 둘·이름 바꾼 전파 간선
// 여섯·Shape Origin 기본값 짝·N ≠ 값 enum switch 경우 핀)과 컴파일(모양 여섯의 static 경우·Custom
// Matrix는 메시지 없음, Lathe 켬은 포트 호출 SampleCurve 하나·Surface Only도 켜면 둘 — PUD112).
// 값 golden은 f2–f4다.
namespace rocks::plume_cook_test {

namespace {

namespace pct = plume_compiler_test;

constexpr StringView SlCallName = "ShapeLocation";

constexpr usize SlStaticCount = 33;
constexpr usize SlVariableCount = 32;
constexpr usize SlCallCount = 58;
constexpr usize SlScriptTargets = 17;
constexpr usize SlNodeKinds = 10;
constexpr usize SlRenamedEdgeCount = 6;
constexpr usize SlInsertedConverts = 2;
constexpr usize SlSharedNameConverts = 6;
constexpr usize SlNodeCount = 586;
constexpr usize SlEdgeCount = 1175;
constexpr usize SlSphereCases = 3;
constexpr usize SlCylinderCases = 2;
constexpr usize SlCylinderSwitches = 2;
constexpr usize SlLatheMessages = 1;
constexpr usize SlLatheSurfaceMessages = 2;
constexpr usize SlPortCalls = 2;
constexpr usize SlCaseStatics = 3;

// UE ENiagara_LocationShapes 값이다.
constexpr int32 SlSphere = 0;
constexpr int32 SlCylinder = 1;
constexpr int32 SlBoxPlane = 2;
constexpr int32 SlTorus = 3;
constexpr int32 SlRingDisc = 4;
constexpr int32 SlCone = 5;
constexpr int32 SlCustomMatrix = 1;

// 버전 1.1 메타데이터다(UE 노출 판 그대로).
constexpr uint32 SlMinor = 1;
constexpr uint32 SlUsageMask = 248;

// 모양 static 경우 하나다(static 이름 → 값, 이름이 비면 그 칸은 없음).
struct SlStaticSetting {
    StringView name;
    int32 value = 0;
};

struct SlCase {
    int32 shape = SlSphere;
    SlStaticSetting statics[SlCaseStatics];
};

// 텍스트 원문이 source인가.
bool SlTextIs(const Text& text, StringView source) noexcept {
    TextPersistentView view;
    return text.TryGetPersistentForm(view) && view.source == source;
}

bool SlSameBytes(const Array<uint8>& left, const Array<uint8>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

// 테이블의 Shape Location 줄 번호다(ModuleBench는 테이블 차례로 가져온다).
usize SlIndex() noexcept {
    constexpr usize count = sizeof(PlumeEngineScripts) / sizeof(PlumeEngineScripts[0]);
    usize index = 0;
    while (index < count && !(PlumeEngineScripts[index].id == PlumeEngineScriptShapeLocationId)) {
        ++index;
    }

    pct::Need(index < count, "shape location id missing");
    return index;
}

// 이름이 base이거나 base 뒤 세 자리 번호인가(UE FunctionDisplayName 꼴 — CalculateRandomRange와
// CalculateRandomRangeFloat를 가른다).
bool SlNumberedName(StringView name, StringView base) noexcept {
    constexpr usize digits = 3;
    if (!name.StartsWith(base, StringComparison::CaseSensitive)) {
        return false;
    }

    const usize rest = name.ByteCount() - base.ByteCount();
    if (rest == 0) {
        return true;
    }

    if (rest != digits) {
        return false;
    }

    for (usize index = base.ByteCount(); index < name.ByteCount(); ++index) {
        const char digit = name.Data()[index];
        if (digit < '0' || digit > '9') {
            return false;
        }
    }

    return true;
}

// Shape Location 호출 노드다(static 핀 서른셋 — 경우의 값만 저장하고 나머지는 UE
// StaticSwitchDefaultValue).
Guid SlCall(BenchFunctionEmitter& function, const SlCase& test) noexcept {
    const Guid call = function.Call(
        SlCallName, PlumeEngineScriptShapeLocationId,
        {{"Source", "parameterMap"},
         {"Cone Angle Type", PlumeAngleInputTypeName, true},
         {"Rotation Angle Type", PlumeAngleInputTypeName, true},
         {"Offset Mode", PlumeOffsetModeTypeName, true},
         {"Rotation Mode", PlumeRotationModeTypeName, true},
         {"Flatten Endcaps", "bool", true},
         {"Cone Mode", PlumeConeModeTypeName, true},
         {"Transform Order", PlumeTransformOrderTypeName, true},
         {"Hemisphere Angle Type", PlumeAngleInputTypeName, true},
         {"Torus Mode", PlumeShapeTorusModeTypeName, true},
         {"Ring / Disc Distribution Mode", PlumeSphereDistributionModeTypeName, true},
         {"Box / Plane Mode", PlumeBoxPlaneModeTypeName, true},
         {"Transform Method", PlumeTransformTypeTypeName, true},
         {"Ring / Disc Mode", PlumeRingDiscModeTypeName, true},
         {"Apply To Particle Position", PlumeAttributeSamplingApplyOutputTypeName, true},
         {"Hemicircle X", "bool", true},
         {"Hemicircle Y", "bool", true},
         {"Hemicircle Internal Cap", "bool", true},
         {"Cylinder Distribution", PlumeCylinderModeTypeName, true},
         {"Additional Quaternion Rotation", "bool", true},
         {"MaskSpawnGroup", "bool", true},
         {"Evaluation Type", PlumeRandomnessEvaluationTypeName, true},
         {"Fixed Random Seed", "bool", true},
         {"Override Seed", "bool", true},
         {"Randomness Mode", PlumeRandomnessModeTypeName, true},
         {"Use Endcaps In Surface Only Mode", "bool", true},
         {"Enable Torus Knot Radius", "bool", true},
         {"Torus Distribution Mode", PlumeTorusDistributionModeTypeName, true},
         {"Surface Only", "bool", true},
         {"Shape Primitive", PlumeLocationShapesTypeName, true},
         {"Enable Lathe Profile", "bool", true},
         {"Sphere Distribution", PlumeSphereDistributionModeTypeName, true},
         {"UseOwnerScale", "bool", true},
         {"Scale Mode", PlumeScaleModeTypeName, true}},
        {{"Dest", "parameterMap"}});
    function.SetInt(call, "Shape Primitive", test.shape);
    for (const SlStaticSetting& setting : test.statics) {
        if (!setting.name.IsEmpty()) {
            function.SetInt(call, setting.name, setting.value);
        }
    }

    return call;
}

// Shape Location 그래프에서 호출 이름이 callName인 호출 노드 id다(없거나 읽지 못하면 빈 Guid).
Guid SlCallNodeId(ModuleBench& bench, StringView callName) noexcept {
    const nodegraph::GraphDocument& document = bench.Graph(SlIndex());
    auto lease = bench.env.types.AcquireValueType(GeneratedType<PlumeCallNodeProperties>::Id(),
                                                  TypeKind::Struct);
    if (document.graphs.Size() != 1 || !lease) {
        return Guid{};
    }

    const Name callKind = bench.env.Intern(PlumeNodeTypeName(PlumeNodeKind::Call));
    const Name wanted = bench.env.Intern(callName);
    for (const nodegraph::GraphNode& node : document.graphs[0].nodes) {
        if (node.type != callKind) {
            continue;
        }

        PlumeCallNodeProperties properties(bench.env.allocator);
        if (!LoadStructRecord(bench.env.allocator, bench.env.objects,
                              bench.env.objects.OwnerAccess(), node.properties.bytes.View(),
                              lease.Value(), &properties)) {
            return Guid{};
        }

        if (properties.name == wanted) {
            return node.id;
        }
    }

    return Guid{};
}

// 입자 생성 사슬에 Shape Location 하나를 부른 시스템 컴파일이다.
template <typename Check>
void SlCompile(const SlCase& test, Check&& check) noexcept {
    ModuleBench scripts;
    REQUIRE(scripts.ready);
    REQUIRE(scripts.ImportAll());
    BenchFunctionEmitter function(scripts);
    function.spawn.Then(SlCall(function, test));
    BenchFunctionCompile compiled(function, true);
    check(compiled);
}

} // namespace

// 모양 여섯 × 모양 안 static 경우와 Transform Method = Custom Matrix는 메시지 없이
// 컴파일된다(Lathe를 끈 Cylinder 포함 — 데이터 포트 마커를 아무도 받지 않는다, PUD112).
TEST(PlumeCook_ShapeLocationShapes) {
    const SlCase cases[] = {
        {SlSphere, {{"Sphere Distribution", 0}}},
        {SlSphere, {{"Sphere Distribution", 1}}},
        {SlSphere, {{"Sphere Distribution", 2}, {"Hemisphere Angle Type", 2}}},
        {SlSphere, {{"Surface Only", VmTrue}}},
        {SlCylinder, {{"Cylinder Distribution", 0}}},
        {SlCylinder, {{"Cylinder Distribution", 1}}},
        {SlCylinder, {{"Hemicircle X", VmTrue}, {"Hemicircle Y", VmTrue}}},
        {SlCylinder, {{"Hemicircle X", VmTrue}, {"Hemicircle Internal Cap", 0}}},
        {SlCylinder, {{"Surface Only", VmTrue}, {"Use Endcaps In Surface Only Mode", 0}}},
        {SlBoxPlane, {{"Box / Plane Mode", 0}}},
        {SlBoxPlane, {{"Box / Plane Mode", 1}}},
        {SlBoxPlane, {{"Box / Plane Mode", 0}, {"Surface Only", VmTrue}}},
        {SlTorus, {{"Torus Mode", 0}, {"Torus Distribution Mode", 0}}},
        {SlTorus, {{"Torus Mode", 0}, {"Torus Distribution Mode", 1}}},
        {SlTorus, {{"Torus Mode", 1}, {"Enable Torus Knot Radius", VmTrue}}},
        {SlRingDisc, {{"Ring / Disc Mode", 0}, {"Ring / Disc Distribution Mode", 0}}},
        {SlRingDisc, {{"Ring / Disc Mode", 0}, {"Ring / Disc Distribution Mode", 1}}},
        {SlRingDisc, {{"Ring / Disc Mode", 0}, {"Ring / Disc Distribution Mode", 2}}},
        {SlRingDisc, {{"Ring / Disc Mode", 1}, {"Ring / Disc Distribution Mode", 0}}},
        {SlRingDisc, {{"Ring / Disc Mode", 1}, {"Ring / Disc Distribution Mode", 1}}},
        {SlRingDisc, {{"Ring / Disc Mode", 1}, {"Ring / Disc Distribution Mode", 2}}},
        {SlCone, {{"Cone Mode", 0}}},
        {SlCone, {{"Cone Mode", 1}, {"Cone Angle Type", 2}}},
        {SlCone, {{"Cone Mode", 0}, {"Flatten Endcaps", VmTrue}, {"Surface Only", VmTrue}}},
        {SlSphere, {{"Transform Method", SlCustomMatrix}}},
        {SlCylinder, {{"Transform Method", SlCustomMatrix}}},
    };
    for (const SlCase& test : cases) {
        SlCompile(test, [](BenchFunctionCompile& compiled) { CHECK(compiled.Clean()); });
    }
}

// Lathe를 켠 Cylinder는 PU8 전에 막힌다: 메시지는 낮춘 포트 호출 노드마다 SampleCurve 하나이고
// Lathe Profile 마커 쪽 메시지는 없다(PUD112). 위치 쪽 SampleCurve001은 늘 낮추고, 미분 쪽
// SampleCurve는 Surface Only 참 경우에만 낮춘다. 메시지 노드는 그 호출 노드이고 차례는 낮추는
// 차례(MapSet_19 핀 차례 — SampleCurve001 다음 SampleCurve)다.
TEST(PlumeCook_ShapeLocationLatheBlocked) {
    ModuleBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ImportAll());
    const Guid position = SlCallNodeId(bench, "SampleCurve001");
    const Guid derivative = SlCallNodeId(bench, "SampleCurve");
    REQUIRE(position != Guid{});
    REQUIRE(derivative != Guid{});

    struct LatheCase {
        SlCase shape;
        usize messages;
    };

    const LatheCase cases[] = {
        {{SlCylinder, {{"Enable Lathe Profile", VmTrue}}}, SlLatheMessages},
        {{SlCylinder, {{"Enable Lathe Profile", VmTrue}, {"Surface Only", VmTrue}}},
         SlLatheSurfaceMessages},
    };
    const Guid order[SlLatheSurfaceMessages] = {position, derivative};
    for (const LatheCase& test : cases) {
        SlCompile(test.shape, [&test, &order](BenchFunctionCompile& compiled) {
            REQUIRE(compiled.compiled.nodes.Size() == compiled.compiled.messages.Size());
            for (usize index = 0; index < test.messages && index < SlLatheSurfaceMessages;
                 ++index) {
                CHECK(compiled.compiled.nodes[index] == order[index]);
            }

            CHECK(!compiled.compiled.succeeded);
            if (compiled.compiled.messages.Size() != test.messages) {
                compiled.compiled.PrintMessages();
            }

            REQUIRE(compiled.compiled.messages.Size() == test.messages);
            for (usize index = 0; index < test.messages; ++index) {
                CHECK(compiled.compiled.messages[index] ==
                      PlumeCompileMessageCode::UnsupportedFeature);
                CHECK(compiled.compiled.subjects[index].View() == "SampleCurve");
            }
        });
    }
}

// 자산: 1.1 메타데이터, variables 서른둘, static 서른셋(타입·UE StaticSwitchDefaultValue), 노드
// 종류 수와 간선 수, 호출 쉰여덟(스크립트 호출은 노출 판 대상 — 이름 묶음마다 대상 하나, 포트
// 호출 둘).
TEST(PlumeCook_ShapeLocationAsset) {
    ModuleBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ImportAll());
    const usize index = SlIndex();
    const PlumeScriptVersion& version = bench.Version(index);
    CHECK(version.version.major == 1);
    CHECK(version.version.minor == SlMinor);
    CHECK(version.libraryVisibility == PlumeLibraryVisibility::Library);
    CHECK(version.suggested);
    CHECK(SlTextIs(version.category, "Location"));
    CHECK(SlTextIs(version.keywords, "Sphere Cylinder Ring Torus Knot Disc Disk Cone Plane Box"));
    CHECK(SlTextIs(version.description,
                   "Spawn particles using number of different shape primitives"));
    CHECK(version.moduleUsageMask == SlUsageMask);
    CHECK(version.numericOutputTypeSelection == PlumeNumericOutputTypeSelection::Largest);

    struct Variable {
        StringView name;
        StringView type;
        PlumeDefaultMode mode;
        StringView binding;
    };

    constexpr PlumeDefaultMode fail = PlumeDefaultMode::FailIfPreviouslyNotSet;
    constexpr PlumeDefaultMode custom = PlumeDefaultMode::Custom;
    constexpr PlumeDefaultMode binding = PlumeDefaultMode::Binding;
    const Variable variables[SlVariableCount] = {
        {"Engine.Emitter.SimulationPosition", "position", fail, ""},
        {"Module.Lathe Profile", "dataPort", custom, ""},
        {"Module.Uniform Count", "int", binding, "Engine.ExecutionCount"},
        {"Module.Uniform Particle Index", "int", custom, ""},
        {"Module.Shape Origin", "position", custom, ""},
        {"Local.Module.ScaleFactor", "vec3", fail, ""},
        {"Local.Module.InverseScaleFactor", "vec3", fail, ""},
        {"Local.Module.ShapePosition", "position", fail, ""},
        {"StackContext.Module.ShapePosition", "position", fail, ""},
        {"Local.Module.ConeNormal", "vec3", fail, ""},
        {"Local.Module.ConeTangent", "vec3", fail, ""},
        {"Local.Module.RandomBool", "bool", fail, ""},
        {"Local.Module.Random0to2Float_01", "float", fail, ""},
        {"Module.Custom Transform Matrix", "matrix", binding, "Engine.Owner.SystemLocalToWorld"},
        {"StackContext.Module.ShapeBitangent", "vec3", fail, ""},
        {"StackContext.Module.ShapeTangent", "vec3", fail, ""},
        {"Module.U Position", "float", binding, "Emitter.Age"},
        {"Module.Spawn Group", "int", custom, ""},
        {"Module.Yaw / Pitch / Roll", "vec3", fail, ""},
        {"Module.Additional Yaw / Pitch / Roll", "vec3", fail, ""},
        {"Module.Rotation Quaternion", "quat", binding, "Engine.Owner.Rotation"},
        {"Engine.Owner.SystemLocalToWorldNoScale", "matrix", fail, ""},
        {"Engine.ExecutionCount", "int", fail, ""},
        {"Particles.SpawnGroup", "int", custom, ""},
        {"Engine.Owner.Scale", "vec3", fail, ""},
        {"StackContext.Position", "position", binding, "Engine.Emitter.SimulationPosition"},
        {"Engine.Owner.Rotation", "quat", fail, ""},
        {"Module.Polygon Rounding", "float", fail, ""},
        {"Module.Rotation Matrix", "matrix", binding, "Engine.Owner.SystemLocalToWorldNoScale"},
        {"Local.Module.ConeVector", "vec3", fail, ""},
        {"Module.Apply Owner Scale", "vec3", binding, "Engine.Owner.Scale"},
        {"Engine.Owner.SystemLocalToWorld", "matrix", fail, ""},
    };
    REQUIRE(version.variables.Size() == SlVariableCount);
    for (usize item = 0; item < SlVariableCount; ++item) {
        const PlumeScriptVariable& variable = version.variables[item];
        const Variable& wanted = variables[item];
        CHECK(variable.name == bench.env.Intern(wanted.name));
        CHECK(variable.type == bench.env.Intern(wanted.type));
        CHECK(variable.defaultMode == wanted.mode);
        CHECK(wanted.binding.IsEmpty()
                  ? variable.defaultBinding == Name()
                  : variable.defaultBinding == bench.env.Intern(wanted.binding));
    }

    struct Static {
        StringView name;
        StringView type;
        int32 value;
    };

    // UE StaticSwitchDefaultValue(bool 참은 −1)다.
    const Static statics[SlStaticCount] = {
        {"Cone Angle Type", PlumeAngleInputTypeName, 0},
        {"Rotation Angle Type", PlumeAngleInputTypeName, 1},
        {"Offset Mode", PlumeOffsetModeTypeName, 1},
        {"Rotation Mode", PlumeRotationModeTypeName, 0},
        {"Flatten Endcaps", "bool", 0},
        {"Cone Mode", PlumeConeModeTypeName, 0},
        {"Transform Order", PlumeTransformOrderTypeName, 0},
        {"Hemisphere Angle Type", PlumeAngleInputTypeName, 1},
        {"Torus Mode", PlumeShapeTorusModeTypeName, 0},
        {"Ring / Disc Distribution Mode", PlumeSphereDistributionModeTypeName, 0},
        {"Box / Plane Mode", PlumeBoxPlaneModeTypeName, 0},
        {"Transform Method", PlumeTransformTypeTypeName, 0},
        {"Ring / Disc Mode", PlumeRingDiscModeTypeName, 0},
        {"Apply To Particle Position", PlumeAttributeSamplingApplyOutputTypeName, 0},
        {"Hemicircle X", "bool", 0},
        {"Hemicircle Y", "bool", 0},
        {"Hemicircle Internal Cap", "bool", VmTrue},
        {"Cylinder Distribution", PlumeCylinderModeTypeName, 0},
        {"Additional Quaternion Rotation", "bool", 0},
        {"MaskSpawnGroup", "bool", 0},
        {"Evaluation Type", PlumeRandomnessEvaluationTypeName, 0},
        {"Fixed Random Seed", "bool", 0},
        {"Override Seed", "bool", 0},
        {"Randomness Mode", PlumeRandomnessModeTypeName, 0},
        {"Use Endcaps In Surface Only Mode", "bool", VmTrue},
        {"Enable Torus Knot Radius", "bool", 0},
        {"Torus Distribution Mode", PlumeTorusDistributionModeTypeName, 0},
        {"Surface Only", "bool", 0},
        {"Shape Primitive", PlumeLocationShapesTypeName, 0},
        {"Enable Lathe Profile", "bool", 0},
        {"Sphere Distribution", PlumeSphereDistributionModeTypeName, 0},
        {"UseOwnerScale", "bool", VmTrue},
        {"Scale Mode", PlumeScaleModeTypeName, 0},
    };

    struct Target {
        StringView base;
        AssetId script;
        usize count;
    };

    // 이름 묶음(UE FunctionDisplayName — base와 세 자리 번호)마다 대상 하나다.
    const Target targets[SlScriptTargets] = {
        {"AngleUnitConverter", PlumeEngineScriptAngleUnitConverterId, 1},
        {"CalculateRandomBool", PlumeEngineScriptCalculateRandomBoolId, 2},
        {"CalculateRandomPointInConeSphereIntersection",
         PlumeEngineScriptCalculateRandomPointInConeSphereIntersectionId, 4},
        {"CalculateRandomRange", PlumeEngineScriptCalculateRandomRangeId, 4},
        {"CalculateRandomRangeFloat", PlumeEngineScriptCalculateRandomRangeFloatId, 24},
        {"DirectionAndLengthSafe", PlumeEngineScriptDirectionAndLengthSafeId, 2},
        {"ParametricTorus", PlumeEngineScriptParametricTorusId, 1},
        {"ParametricTorusKnot", PlumeEngineScriptParametricTorusKnotId, 1},
        {"PolarToCartesianCoordinates", PlumeEngineScriptPolarToCartesianCoordinatesId, 6},
        {"RandomPointInBox", PlumeEngineScriptRandomPointInBoxId, 2},
        {"RemapRange", PlumeEngineScriptRemapRangeId, 1},
        {"RotateVector2D", PlumeEngineScriptRotateVector2DId, 1},
        {"SaturateFloat", PlumeEngineScriptSaturateFloatId, 2},
        {"SphericalToCartesianCoordinates", PlumeEngineScriptSphericalToCartesianCoordinatesId, 2},
        {"TransformPosition", PlumeEngineScriptTransformPositionId, 1},
        {"TransformStack_Rotation", PlumeEngineScriptTransformStack_RotationId, 1},
        {"TransformVector", PlumeEngineScriptTransformVectorId, 1},
    };

    struct KindCount {
        PlumeNodeKind kind;
        usize count;
    };

    // 변환기 결과(UE 노드에서 reroute를 빼고 static·NEI 펼침·Convert 둘을 더함 — 6.12.19절)다.
    const KindCount kinds[SlNodeKinds] = {
        {PlumeNodeKind::Output, 1},  {PlumeNodeKind::Input, 37},  {PlumeNodeKind::MapGet, 72},
        {PlumeNodeKind::MapSet, 60}, {PlumeNodeKind::Call, 58},   {PlumeNodeKind::Convert, 49},
        {PlumeNodeKind::Op, 218},    {PlumeNodeKind::Select, 16}, {PlumeNodeKind::StaticSwitch, 73},
        {PlumeNodeKind::If, 2},
    };
    usize kindSeen[SlNodeKinds] = {};
    bool staticSeen[SlStaticCount] = {};
    usize targetSeen[SlScriptTargets] = {};
    usize staticInputs = 0;
    usize callNodes = 0;
    usize portCalls = 0;
    usize nodeCount = 0;
    usize edgeCount = 0;
    auto inputLease = bench.env.types.AcquireValueType(
        GeneratedType<PlumeInputNodeProperties>::Id(), TypeKind::Struct);
    auto callLease = bench.env.types.AcquireValueType(GeneratedType<PlumeCallNodeProperties>::Id(),
                                                      TypeKind::Struct);
    REQUIRE(static_cast<bool>(inputLease));
    REQUIRE(static_cast<bool>(callLease));
    const Name inputKind = bench.env.Intern(PlumeNodeTypeName(PlumeNodeKind::Input));
    const Name callKind = bench.env.Intern(PlumeNodeTypeName(PlumeNodeKind::Call));
    for (const nodegraph::Graph& graph : bench.Graph(index).graphs) {
        edgeCount += graph.edges.Size();
        for (const nodegraph::GraphNode& node : graph.nodes) {
            ++nodeCount;
            for (usize item = 0; item < SlNodeKinds; ++item) {
                if (node.type == bench.env.Intern(PlumeNodeTypeName(kinds[item].kind))) {
                    ++kindSeen[item];
                }
            }

            if (node.type == inputKind) {
                PlumeInputNodeProperties properties(bench.env.allocator);
                REQUIRE(static_cast<bool>(LoadStructRecord(
                    bench.env.allocator, bench.env.objects, bench.env.objects.OwnerAccess(),
                    node.properties.bytes.View(), inputLease.Value(), &properties)));
                if (!properties.isStatic) {
                    continue;
                }

                ++staticInputs;
                for (usize item = 0; item < SlStaticCount; ++item) {
                    if (properties.name != bench.env.Intern(statics[item].name)) {
                        continue;
                    }

                    CHECK(!staticSeen[item]);
                    staticSeen[item] = true;
                    CHECK(properties.type == bench.env.Intern(statics[item].type));
                    const Array<uint8> wanted = pct::IntBytes({statics[item].value});
                    CHECK(SlSameBytes(properties.defaultValue, wanted));
                }
            } else if (node.type == callKind) {
                PlumeCallNodeProperties properties(bench.env.allocator);
                REQUIRE(static_cast<bool>(LoadStructRecord(
                    bench.env.allocator, bench.env.objects, bench.env.objects.OwnerAccess(),
                    node.properties.bytes.View(), callLease.Value(), &properties)));
                ++callNodes;
                auto nameLease = bench.env.names.Acquire(properties.name);
                REQUIRE(static_cast<bool>(nameLease));
                const StringView name = nameLease.Value().View();
                if (!properties.function.IsNone()) {
                    // 포트 호출(Lathe 곡선 읽기 둘)은 스크립트 대상이 없다.
                    ++portCalls;
                    CHECK(properties.function == bench.env.Intern("SampleCurve"));
                    CHECK(properties.portType == bench.env.Intern("Curve"));
                    CHECK(properties.script == AssetId{});
                    CHECK(SlNumberedName(name, "SampleCurve"));
                    continue;
                }

                bool matched = false;
                for (usize item = 0; item < SlScriptTargets; ++item) {
                    if (!SlNumberedName(name, targets[item].base)) {
                        continue;
                    }

                    CHECK(!matched);
                    matched = true;
                    ++targetSeen[item];
                    CHECK(properties.script == targets[item].script);
                    bool exposed = false;
                    for (const PlumeEngineScriptEntry& entry : PlumeEngineScripts) {
                        exposed = exposed || (entry.id == properties.script &&
                                              entry.versionId == properties.scriptVersion);
                    }

                    // 옛 버전 호출도 노출 판을 가리킨다(PUD110).
                    CHECK(exposed);
                }

                CHECK(matched);
            }
        }
    }

    CHECK(nodeCount == SlNodeCount);
    CHECK(edgeCount == SlEdgeCount);
    for (usize item = 0; item < SlNodeKinds; ++item) {
        CHECK(kindSeen[item] == kinds[item].count);
    }

    CHECK(staticInputs == SlStaticCount);
    for (usize item = 0; item < SlStaticCount; ++item) {
        CHECK(staticSeen[item]);
    }

    CHECK(callNodes == SlCallCount);
    CHECK(portCalls == SlPortCalls);
    for (usize item = 0; item < SlScriptTargets; ++item) {
        CHECK(targetSeen[item] == targets[item].count);
    }
}

// 자산 간선: vec3 ↔ position 직접 연결 둘에 끼운 component Convert(PUD110), 이름 바꾼 static 전파
// 간선 여섯(PUD113 — ConeSphere 호출 넷), Shape Origin 기본값 핀 짝(MapGet_8 — Script.Context
// switch), N ≠ 값 enum switch의 경우 핀(PUD111 — Sphere Distribution 셋, Cylinder Distribution 둘).
TEST(PlumeCook_ShapeLocationAssetEdges) {
    ModuleBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ImportAll());
    const nodegraph::GraphDocument& document = bench.Graph(SlIndex());
    REQUIRE(document.graphs.Size() == 1);
    const nodegraph::Graph& graph = document.graphs[0];
    auto inputLease = bench.env.types.AcquireValueType(
        GeneratedType<PlumeInputNodeProperties>::Id(), TypeKind::Struct);
    auto callLease = bench.env.types.AcquireValueType(GeneratedType<PlumeCallNodeProperties>::Id(),
                                                      TypeKind::Struct);
    auto convertLease = bench.env.types.AcquireValueType(
        GeneratedType<PlumeConvertNodeProperties>::Id(), TypeKind::Struct);
    auto listLease = bench.env.types.AcquireValueType(GeneratedType<PlumePinListProperties>::Id(),
                                                      TypeKind::Struct);
    auto switchLease = bench.env.types.AcquireValueType(
        GeneratedType<PlumeStaticSwitchNodeProperties>::Id(), TypeKind::Struct);
    REQUIRE(static_cast<bool>(inputLease));
    REQUIRE(static_cast<bool>(callLease));
    REQUIRE(static_cast<bool>(convertLease));
    REQUIRE(static_cast<bool>(listLease));
    REQUIRE(static_cast<bool>(switchLease));
    const auto load = [&](const nodegraph::GraphNode& node, auto& lease, auto* properties) {
        REQUIRE(static_cast<bool>(LoadStructRecord(
            bench.env.allocator, bench.env.objects, bench.env.objects.OwnerAccess(),
            node.properties.bytes.View(), lease.Value(), properties)));
    };
    const auto findNode = [&](Guid id) -> const nodegraph::GraphNode* {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.id == id) {
                return &node;
            }
        }

        return nullptr;
    };
    const Name inputKind = bench.env.Intern(PlumeNodeTypeName(PlumeNodeKind::Input));
    const Name callKind = bench.env.Intern(PlumeNodeTypeName(PlumeNodeKind::Call));
    const Name convertKind = bench.env.Intern(PlumeNodeTypeName(PlumeNodeKind::Convert));
    const Name mapGetKind = bench.env.Intern(PlumeNodeTypeName(PlumeNodeKind::MapGet));
    const Name switchKind = bench.env.Intern(PlumeNodeTypeName(PlumeNodeKind::StaticSwitch));
    const Name vec3 = bench.env.Intern("vec3");
    const Name position = bench.env.Intern("position");

    // vec3 ↔ position: 끼운 Convert는 핀 Input → Output 하나씩이고 타입 짝이 {vec3, position}이다
    // (UE Convert_40은 핀 이름이 Input 1이라 세지 않는다).
    struct Inserted {
        StringView from;
        StringView fromPin;
        StringView to;
    };

    const Inserted inserted[SlInsertedConverts] = {
        {"vec3", "Local.Module.ShapeVector", "V"},
        {"position", "Result", "Input 1"},
    };
    bool insertedSeen[SlInsertedConverts] = {};
    usize insertedCount = 0;
    for (const nodegraph::GraphNode& node : graph.nodes) {
        if (node.type != convertKind) {
            continue;
        }

        PlumeConvertNodeProperties properties(bench.env.allocator);
        load(node, convertLease, &properties);
        if (properties.inputs.Size() != 1 || properties.outputs.Size() != 1 ||
            properties.inputs[0].name != bench.env.Intern("Input") ||
            properties.outputs[0].name != bench.env.Intern("Output")) {
            continue;
        }

        const Name in = properties.inputs[0].type;
        const Name out = properties.outputs[0].type;
        if (!((in == vec3 && out == position) || (in == position && out == vec3))) {
            continue;
        }

        ++insertedCount;
        Name fromPin;
        Name toPin;
        usize incoming = 0;
        usize outgoing = 0;
        for (const nodegraph::GraphEdge& edge : graph.edges) {
            if (edge.toNode == node.id) {
                ++incoming;
                fromPin = edge.fromPin;
            }

            if (edge.fromNode == node.id) {
                ++outgoing;
                toPin = edge.toPin;
            }
        }

        CHECK(incoming == 1);
        CHECK(outgoing == 1);
        for (usize item = 0; item < SlInsertedConverts; ++item) {
            if (in == bench.env.Intern(inserted[item].from) &&
                fromPin == bench.env.Intern(inserted[item].fromPin) &&
                toPin == bench.env.Intern(inserted[item].to)) {
                CHECK(!insertedSeen[item]);
                insertedSeen[item] = true;
            }
        }
    }

    CHECK(insertedCount == SlInsertedConverts);
    for (usize item = 0; item < SlInsertedConverts; ++item) {
        CHECK(insertedSeen[item]);
    }

    // 같은 이름 입력·출력 Convert(UE `Vector3f` → `Vector3f` — PUD115): 그 출력의 나가는 간선은
    // 모두 "<이름>#Out" 키이고 맨 이름 키 간선은 없다.
    usize sharedCount = 0;
    for (const nodegraph::GraphNode& node : graph.nodes) {
        if (node.type != convertKind) {
            continue;
        }

        PlumeConvertNodeProperties properties(bench.env.allocator);
        load(node, convertLease, &properties);
        for (const PlumeGraphPin& output : properties.outputs) {
            bool shared = false;
            for (const PlumeGraphPin& input : properties.inputs) {
                shared = shared || input.name == output.name;
            }

            if (!shared) {
                continue;
            }

            ++sharedCount;
            auto key =
                PlumeCallOutputPinKey(bench.env.names, properties.inputs.View(), output.name);
            REQUIRE(key);
            CHECK(key.Value() != output.name);
            usize keyed = 0;
            for (const nodegraph::GraphEdge& edge : graph.edges) {
                if (edge.fromNode != node.id) {
                    continue;
                }

                CHECK(edge.fromPin != output.name);
                keyed += edge.fromPin == key.Value() ? 1 : 0;
            }

            CHECK(keyed >= 1);
        }
    }

    CHECK(sharedCount == SlSharedNameConverts);

    // 이름 바꾼 전파: 호출하는 static 이름과 피호출 static 핀 이름이 다르다(UE PropagatedName).
    struct Renamed {
        StringView source;
        StringView call;
        StringView pin;
    };

    const Renamed renamed[SlRenamedEdgeCount] = {
        {"Hemisphere Angle Type", "CalculateRandomPointInConeSphereIntersection001", "Angle Input"},
        {"Hemisphere Angle Type", "CalculateRandomPointInConeSphereIntersection002", "Angle Input"},
        {"Cone Angle Type", "CalculateRandomPointInConeSphereIntersection", "Angle Input"},
        {"Flatten Endcaps", "CalculateRandomPointInConeSphereIntersection",
         "Enable Flattened Endcaps"},
        {"Cone Angle Type", "CalculateRandomPointInConeSphereIntersection004", "Angle Input"},
        {"Flatten Endcaps", "CalculateRandomPointInConeSphereIntersection004",
         "Enable Flattened Endcaps"},
    };
    bool renamedSeen[SlRenamedEdgeCount] = {};
    usize renamedCount = 0;
    const Name angleInput = bench.env.Intern("Angle Input");
    const Name flattened = bench.env.Intern("Enable Flattened Endcaps");
    for (const nodegraph::GraphEdge& edge : graph.edges) {
        if (edge.toPin != angleInput && edge.toPin != flattened) {
            continue;
        }

        const nodegraph::GraphNode* source = findNode(edge.fromNode);
        const nodegraph::GraphNode* call = findNode(edge.toNode);
        REQUIRE(source != nullptr);
        REQUIRE(call != nullptr);
        REQUIRE(source->type == inputKind);
        REQUIRE(call->type == callKind);
        PlumeInputNodeProperties input(bench.env.allocator);
        PlumeCallNodeProperties callProperties(bench.env.allocator);
        load(*source, inputLease, &input);
        load(*call, callLease, &callProperties);
        ++renamedCount;
        for (usize item = 0; item < SlRenamedEdgeCount; ++item) {
            if (input.name == bench.env.Intern(renamed[item].source) &&
                callProperties.name == bench.env.Intern(renamed[item].call) &&
                edge.toPin == bench.env.Intern(renamed[item].pin)) {
                CHECK(!renamedSeen[item]);
                renamedSeen[item] = true;
            }
        }
    }

    CHECK(renamedCount == SlRenamedEdgeCount);
    for (usize item = 0; item < SlRenamedEdgeCount; ++item) {
        CHECK(renamedSeen[item]);
    }

    // Shape Origin 기본값: 출력 차례(Shape Origin, ShapeVector)와 UE 기본값 핀 차례가 다른
    // MapGet_8에서 짝은 persistent id다 — 기본값 핀은 Script.Context switch에서 온다.
    const Name originDefault = bench.env.Intern("Module.Shape Origin Default");
    usize originLinks = 0;
    for (const nodegraph::GraphNode& node : graph.nodes) {
        if (node.type != mapGetKind) {
            continue;
        }

        PlumePinListProperties properties(bench.env.allocator);
        load(node, listLease, &properties);
        if (properties.outputs.Size() != 2 ||
            properties.outputs[0].name != bench.env.Intern("Module.Shape Origin") ||
            properties.outputs[1].name != bench.env.Intern("Local.Module.ShapeVector")) {
            continue;
        }

        for (const nodegraph::GraphEdge& edge : graph.edges) {
            if (edge.toNode != node.id || edge.toPin != originDefault) {
                continue;
            }

            ++originLinks;
            const nodegraph::GraphNode* source = findNode(edge.fromNode);
            REQUIRE(source != nullptr);
            REQUIRE(source->type == switchKind);
            PlumeStaticSwitchNodeProperties choose(bench.env.allocator);
            load(*source, switchLease, &choose);
            CHECK(choose.switchConstant == bench.env.Intern("Script.Context"));
            CHECK(choose.inputParameter.IsNone());
        }
    }

    CHECK(originLinks == 1);

    // N ≠ 값 enum: 경우 핀은 Rocks enum 차례 이름이고 경우마다 연결이 하나다(NewEnumerator3 =
    // Uniform 2, NewEnumerator2 = Direct 1 — PUD111).
    constexpr StringView sphereCases[SlSphereCases] = {"NiagaraParameterMap if Random",
                                                       "NiagaraParameterMap if Direct",
                                                       "NiagaraParameterMap if Uniform"};
    constexpr StringView cylinderCases[SlCylinderCases] = {"NiagaraParameterMap if Random",
                                                           "NiagaraParameterMap if Direct"};
    usize sphereSwitches = 0;
    usize cylinderSwitches = 0;
    for (const nodegraph::GraphNode& node : graph.nodes) {
        if (node.type != switchKind) {
            continue;
        }

        PlumeStaticSwitchNodeProperties properties(bench.env.allocator);
        load(node, switchLease, &properties);
        Span<const StringView> cases;
        if (properties.inputParameter == bench.env.Intern("Sphere Distribution")) {
            ++sphereSwitches;
            CHECK(properties.enumType == bench.env.Intern(PlumeSphereDistributionModeTypeName));
            cases = Span<const StringView>(sphereCases);
        } else if (properties.inputParameter == bench.env.Intern("Cylinder Distribution")) {
            ++cylinderSwitches;
            CHECK(properties.enumType == bench.env.Intern(PlumeCylinderModeTypeName));
            cases = Span<const StringView>(cylinderCases);
        } else {
            continue;
        }

        CHECK(static_cast<usize>(properties.caseCount) == cases.Size());
        for (const StringView pin : cases) {
            usize links = 0;
            for (const nodegraph::GraphEdge& edge : graph.edges) {
                links += edge.toNode == node.id && edge.toPin == bench.env.Intern(pin) ? 1 : 0;
            }

            CHECK(links == 1);
        }
    }

    CHECK(sphereSwitches == 1);
    CHECK(cylinderSwitches == SlCylinderSwitches);
}

} // namespace rocks::plume_cook_test
