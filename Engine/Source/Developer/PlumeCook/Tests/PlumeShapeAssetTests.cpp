#include "PlumeShapeExpected.h"

#include <Base/InitializerList.h>
#include <Localization/Text.h>
#include <Meta/GeneratedType.h>
#include <ObjectSerialization/StructRecord.h>
#include <Plume/PlumeLibraryEnums.h>
#include <Plume/PlumeLibraryVisibility.h>
#include <Plume/PlumeScriptVersion.h>
#include <PlumeSchema/PlumeCallNodeProperties.generated.h>
#include <PlumeSchema/PlumeInputNodeProperties.generated.h>
#include <PlumeSchema/PlumeNodeKind.h>
#include <TestSupport/Test.h>

// PU4f2e Shape Location 라이브러리 함수 자산 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.18-ShapeLocation.ko.md "PU4f2e 함수 아홉" — 자산): 함수 아홉의 버전 메타데이터(UE 그대로 —
// 설명 오타 포함), Input 노드(이름마다 타입·차례 값·static·용도·노출·기본값과 같은 이름 노드 수 —
// 같은 이름 노드는 모두 UE 노드 배열 첫 노드의 차례 값이다), Random Point In Box의 호출 이름(UE
// FunctionDisplayName)과 무작위 static 넷· Seed의 전파 간선(안쪽 무작위 호출 셋마다).
namespace rocks::plume_cook_test {

namespace {

namespace pct = plume_compiler_test;

constexpr usize ShapeAssetFunctions = 9;
constexpr usize ShapeAssetInputCapacity = 10;
constexpr usize ShapeAssetDefaultCapacity = 3;

// Input 노드 기본값 꼴이다(없음·float 성분들·int 하나).
enum class ShapeDefaultKind : uint8 {
    Empty,
    Floats,
    Int
};

struct ShapeAssetInput {
    StringView name;
    StringView type;
    int32 sort = 0;
    bool isStatic = false;
    ShapeDefaultKind kind = ShapeDefaultKind::Empty;
    float floats[ShapeAssetDefaultCapacity] = {};
    usize floatCount = 0;
    int32 integer = 0;
    // 같은 이름 Input 노드 수다(Random Point In Box Seed는 셋).
    usize nodes = 1;
    PlumeInputUsage usage = PlumeInputUsage::Parameter;
    bool exposed = true;
};

struct ShapeAssetFunction {
    AssetId id;
    int32 minor = 0;
    StringView category;
    StringView keywords;
    StringView description;
    uint32 mask = 0;
    ShapeAssetInput inputs[ShapeAssetInputCapacity];
    usize inputCount = 0;
};

ShapeAssetInput Floats(StringView name, StringView type, int32 sort,
                       std::initializer_list<float> values) noexcept {
    ShapeAssetInput input;
    input.name = name;
    input.type = type;
    input.sort = sort;
    input.kind = ShapeDefaultKind::Floats;
    for (const float value : values) {
        input.floats[input.floatCount++] = value;
    }

    return input;
}

ShapeAssetInput Int(StringView name, StringView type, int32 sort, int32 value,
                    bool isStatic = false) noexcept {
    ShapeAssetInput input;
    input.name = name;
    input.type = type;
    input.sort = sort;
    input.isStatic = isStatic;
    input.kind = ShapeDefaultKind::Int;
    input.integer = value;
    return input;
}

ShapeAssetInput Generic(StringView name, int32 sort) noexcept {
    ShapeAssetInput input;
    input.name = name;
    input.type = "genericNumeric";
    input.sort = sort;
    return input;
}

template <usize Count>
void SetInputs(ShapeAssetFunction& function, const ShapeAssetInput (&inputs)[Count]) noexcept {
    static_assert(Count <= ShapeAssetInputCapacity);
    for (usize index = 0; index < Count; ++index) {
        function.inputs[index] = inputs[index];
    }

    function.inputCount = Count;
}

constexpr StringView SphericalDescription =
    "Generates Cartesian Coordinates from a spherical coordinate using normalized 0-1 angles, or "
    "radians.\n\nBy default, uses \nX = Cos(a) * Cos(p)\nY = Sin(a) * Cos(p)\nZ = "
    "Sin(p)\n\nToggling "
    "\"Use Polar Coordinate Form\"\nX = Cos(a) * Sin(a)\nY = Sin(p) * Sin(a)\nZ = Cos(a)";
constexpr StringView ExecutionIndexDescription =
    "Takes the script execution count and divides it by the Exec Index to return a 0-1 value for "
    "all the particles on that script execution\n\nBy default, the range is Inclusive, meaning the "
    "normalized range includes 1. In some cases, making the range exclusive of 1 can be desirable, "
    "for instance when feeding a periodic function.";

// 함수 아홉의 기대 자산이다(UE 노출 버전 판독 — 06.12.18절).
void ShapeAssetTable(ShapeAssetFunction (&functions)[ShapeAssetFunctions]) noexcept {
    ShapeAssetFunction& isolate = functions[0];
    isolate.id = PlumeEngineScriptIsolateLongestVectorComponentId;
    isolate.category = "Vectors";
    isolate.description =
        "Tkes a vector as an input, isolates the longest component of that vector, "
        "and zeroes out the other two components while maintaining the original "
        "magnitude";
    isolate.mask = 1;
    SetInputs(isolate, {Floats("Vector", "vec3", 2, {0.0f, 0.0f, 0.0f})});

    ShapeAssetFunction& index = functions[1];
    index.id = PlumeEngineScriptNormalizedExecutionIndexId;
    index.minor = 1;
    index.description = ExecutionIndexDescription;
    index.mask = 504;
    ShapeAssetInput count;
    count.name = "Engine.ExecutionCount";
    count.type = "int";
    count.sort = 3;
    count.usage = PlumeInputUsage::SystemConstant;
    count.exposed = false;
    SetInputs(index, {Int("Normalized Range Includes One", "bool", 2, VmTrue), count});

    ShapeAssetFunction& torus = functions[2];
    torus.id = PlumeEngineScriptParametricTorusId;
    torus.category = "Shapes";
    torus.mask = 249;
    SetInputs(torus, {Floats("Handle Radius", "float", 1, {0.0f}),
                      Floats("Large Radius", "float", 2, {0.0f}), Floats("U", "float", 3, {0.0f}),
                      Floats("V", "float", 4, {0.0f})});

    ShapeAssetFunction& knot = functions[3];
    knot.id = PlumeEngineScriptParametricTorusKnotId;
    knot.category = "Shapes";
    knot.mask = 249;
    SetInputs(knot,
              {Floats("Handle Radius", "float", 2, {0.0f}),
               Floats("Large Radius", "float", 3, {0.0f}), Int("Helix Loops (q)", "int", 4, 0),
               Int("Ring Loops (p)", "int", 5, 0), Floats("Position (t)", "float", 6, {0.0f})});

    ShapeAssetFunction& polar = functions[4];
    polar.id = PlumeEngineScriptPolarToCartesianCoordinatesId;
    polar.category = "Coordinate Spaces";
    polar.keywords = "Coordinates, conversions, coords, polar, cylindrical, cylinder";
    polar.description =
        "Converts Polar Space coordinates to cartesian. Also provides the derivatives(tangents).";
    polar.mask = 1;
    SetInputs(polar, {Floats("Theta", "float", 3, {0.0f}), Floats("Radius", "float", 4, {1.0f}),
                      Floats("Period", "float", 5, {1.0f})});

    ShapeAssetFunction& box = functions[5];
    box.id = PlumeEngineScriptRandomPointInBoxId;
    box.minor = 1;
    box.mask = 249;
    ShapeAssetInput seed = Int("Seed", "int", 7, 0);
    seed.nodes = 3;
    ShapeAssetInput size = Floats("Size", "vec3", 1, {100.0f, 100.0f, 100.0f});
    size.nodes = 3;
    SetInputs(box, {size, Floats("Surface Thickness", "float", 4, {50.0f}), seed,
                    Floats("Midpoint", "vec3", 8, {0.5f, 0.5f, 0.5f}),
                    Int("Surface Only", "bool", 0, 0, true),
                    Int("Evaluation Type", PlumeRandomnessEvaluationTypeName, 3, 0, true),
                    Int("Randomness Mode", PlumeRandomnessModeTypeName, 39, 0, true),
                    Int("Override Seed", "bool", 41, 0, true),
                    Int("Fixed Random Seed", "bool", 42, 0, true)});

    ShapeAssetFunction& rotate = functions[6];
    rotate.id = PlumeEngineScriptRotateVector2DId;
    rotate.mask = 249;
    SetInputs(rotate, {Floats("Vector2D", "vec2", 1, {0.0f, 0.0f}),
                       Floats("NormalizedAngle", "float", 2, {0.0f})});

    ShapeAssetFunction& spherical = functions[7];
    spherical.id = PlumeEngineScriptSphericalToCartesianCoordinatesId;
    spherical.description = SphericalDescription;
    spherical.mask = 1;
    SetInputs(spherical, {Floats("Azimuthal Angle", "float", 3, {0.0f}),
                          Floats("Polar Angle", "float", 4, {0.0f}),
                          Int("Use Radians As Input", "bool", 0, 0, true),
                          Int("Use Polar Coodinate Form", "bool", 0, 0, true)});

    ShapeAssetFunction& remap = functions[8];
    remap.id = PlumeEngineScriptRemapRangeId;
    remap.category = "Utility";
    remap.description = "Remaps an input value from the input range to the output range.";
    remap.mask = 7;
    SetInputs(remap, {Generic("Value", -1), Generic("Input Min", 1), Generic("Input Max", 2),
                      Generic("Output Min", 3), Generic("Output Max", 4),
                      Int("Clamp Results", "bool", 0, VmTrue, true)});
}

usize ShapeAssetIndex(AssetId id) noexcept {
    usize index = 0;
    while (index < sizeof(PlumeEngineScripts) / sizeof(PlumeEngineScripts[0]) &&
           !(PlumeEngineScripts[index].id == id)) {
        ++index;
    }

    pct::Need(index < sizeof(PlumeEngineScripts) / sizeof(PlumeEngineScripts[0]),
              "shape asset id missing");
    return index;
}

bool ShapeTextIs(const Text& text, StringView source) noexcept {
    if (source.IsEmpty()) {
        return text.IsEmpty();
    }

    TextPersistentView view;
    return text.TryGetPersistentForm(view) && view.source == source;
}

Array<uint8> ShapeDefaultBytes(const ShapeAssetInput& input) noexcept {
    Array<uint8> bytes(pct::TestAllocator());
    if (input.kind == ShapeDefaultKind::Int) {
        return pct::IntBytes({input.integer});
    }

    for (usize index = 0; index < input.floatCount; ++index) {
        const Array<uint8> next = pct::FloatBytes({input.floats[index]});
        pct::Need(bytes.TryAppend(next.View()).IsOk(), "shape default bytes failed");
    }

    return bytes;
}

bool ShapeSameBytes(const Array<uint8>& left, const Array<uint8>& right) noexcept {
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

} // namespace

// 함수 아홉의 버전 메타데이터와 Input 노드다(UE 노출 버전 그대로).
TEST(PlumeCook_ShapeFunctionAssets) {
    ModuleBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ImportAll());
    ShapeAssetFunction functions[ShapeAssetFunctions];
    ShapeAssetTable(functions);
    auto inputLease = bench.env.types.AcquireValueType(
        GeneratedType<PlumeInputNodeProperties>::Id(), TypeKind::Struct);
    REQUIRE(static_cast<bool>(inputLease));
    const Name inputKind = bench.env.Intern(PlumeNodeTypeName(PlumeNodeKind::Input));
    for (const ShapeAssetFunction& function : functions) {
        const usize index = ShapeAssetIndex(function.id);
        const PlumeScriptVersion& version = bench.Version(index);
        CHECK(version.version.major == 1);
        CHECK(version.version.minor == function.minor);
        CHECK(version.libraryVisibility == PlumeLibraryVisibility::Library);
        CHECK(ShapeTextIs(version.category, function.category));
        CHECK(ShapeTextIs(version.keywords, function.keywords));
        CHECK(ShapeTextIs(version.description, function.description));
        CHECK(version.moduleUsageMask == function.mask);
        CHECK(version.numericOutputTypeSelection == PlumeNumericOutputTypeSelection::Largest);
        CHECK(!version.suggested);

        usize seen[ShapeAssetInputCapacity] = {};
        usize inputNodes = 0;
        for (const nodegraph::Graph& graph : bench.Graph(index).graphs) {
            for (const nodegraph::GraphNode& node : graph.nodes) {
                if (node.type != inputKind) {
                    continue;
                }

                PlumeInputNodeProperties properties(bench.env.allocator);
                REQUIRE(static_cast<bool>(LoadStructRecord(
                    bench.env.allocator, bench.env.objects, bench.env.objects.OwnerAccess(),
                    node.properties.bytes.View(), inputLease.Value(), &properties)));
                ++inputNodes;
                bool listed = false;
                for (usize item = 0; item < function.inputCount; ++item) {
                    const ShapeAssetInput& wanted = function.inputs[item];
                    if (properties.name != bench.env.Intern(wanted.name)) {
                        continue;
                    }

                    listed = true;
                    ++seen[item];
                    // 같은 이름 노드는 모두 같은 값이다(가져온 그래프는 노드 차례를 지키지 않아
                    // 변환기가 UE 첫 노드의 차례 값을 모두에 둔다 — 6.12.18절).
                    CHECK(properties.type == bench.env.Intern(wanted.type));
                    CHECK(properties.callSortPriority == wanted.sort);
                    CHECK(properties.isStatic == wanted.isStatic);
                    CHECK(properties.usage == wanted.usage);
                    CHECK(properties.exposed == wanted.exposed);
                    CHECK(ShapeSameBytes(properties.defaultValue, ShapeDefaultBytes(wanted)));
                }

                CHECK(listed);
            }
        }

        usize wantedNodes = 0;
        for (usize item = 0; item < function.inputCount; ++item) {
            CHECK(seen[item] == function.inputs[item].nodes);
            wantedNodes += function.inputs[item].nodes;
        }

        CHECK(inputNodes == wantedNodes);
    }
}

// Random Point In Box의 호출 넷(UE FunctionDisplayName)과 전파 간선: 무작위 static 넷과 Seed가
// 안쪽 무작위 호출 셋마다 하나씩 간다(Isolate 호출에는 없다).
TEST(PlumeCook_BoxAssetCalls) {
    ModuleBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ImportAll());
    const usize index = ShapeAssetIndex(PlumeEngineScriptRandomPointInBoxId);
    constexpr usize callCount = 4;
    constexpr usize randomCalls = 3;
    constexpr StringView calls[callCount] = {"CalculateRandomRange", "CalculateRandomRange001",
                                             "CalculateRandomRangeFloat",
                                             "IsolateLongestVectorComponent"};
    const AssetId scripts[callCount] = {PlumeEngineScriptCalculateRandomRangeId,
                                        PlumeEngineScriptCalculateRandomRangeId,
                                        PlumeEngineScriptCalculateRandomRangeFloatId,
                                        PlumeEngineScriptIsolateLongestVectorComponentId};
    constexpr usize propagatedCount = 5;
    constexpr StringView propagated[propagatedCount] = {
        "Evaluation Type", "Randomness Mode", "Override Seed", "Fixed Random Seed", "Seed"};
    auto inputLease = bench.env.types.AcquireValueType(
        GeneratedType<PlumeInputNodeProperties>::Id(), TypeKind::Struct);
    auto callLease = bench.env.types.AcquireValueType(GeneratedType<PlumeCallNodeProperties>::Id(),
                                                      TypeKind::Struct);
    REQUIRE(static_cast<bool>(inputLease));
    REQUIRE(static_cast<bool>(callLease));
    const Name inputKind = bench.env.Intern(PlumeNodeTypeName(PlumeNodeKind::Input));
    const Name callKind = bench.env.Intern(PlumeNodeTypeName(PlumeNodeKind::Call));
    Guid callIds[callCount] = {};
    bool callSeen[callCount] = {};
    usize callNodes = 0;
    // 간선 출발 Input 노드 id와 그 이름 번호다(Seed는 노드 셋).
    Guid inputIds[ShapeAssetInputCapacity] = {};
    usize inputNames[ShapeAssetInputCapacity] = {};
    usize inputCount = 0;
    for (const nodegraph::Graph& graph : bench.Graph(index).graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.type == callKind) {
                PlumeCallNodeProperties properties(bench.env.allocator);
                REQUIRE(static_cast<bool>(LoadStructRecord(
                    bench.env.allocator, bench.env.objects, bench.env.objects.OwnerAccess(),
                    node.properties.bytes.View(), callLease.Value(), &properties)));
                ++callNodes;
                for (usize item = 0; item < callCount; ++item) {
                    if (properties.name == bench.env.Intern(calls[item])) {
                        CHECK(!callSeen[item]);
                        callSeen[item] = true;
                        callIds[item] = node.id;
                        CHECK(properties.script == scripts[item]);
                    }
                }
            } else if (node.type == inputKind) {
                PlumeInputNodeProperties properties(bench.env.allocator);
                REQUIRE(static_cast<bool>(LoadStructRecord(
                    bench.env.allocator, bench.env.objects, bench.env.objects.OwnerAccess(),
                    node.properties.bytes.View(), inputLease.Value(), &properties)));
                for (usize item = 0; item < propagatedCount; ++item) {
                    if (properties.name == bench.env.Intern(propagated[item])) {
                        REQUIRE(inputCount < ShapeAssetInputCapacity);
                        inputIds[inputCount] = node.id;
                        inputNames[inputCount] = item;
                        ++inputCount;
                    }
                }
            }
        }
    }

    CHECK(callNodes == callCount);
    for (const bool seen : callSeen) {
        CHECK(seen);
    }

    // 이름 × 무작위 호출마다 간선 수다(각 1 — 핀 이름은 Input 이름과 같다).
    usize edges[propagatedCount][randomCalls] = {};
    for (const nodegraph::Graph& graph : bench.Graph(index).graphs) {
        for (const nodegraph::GraphEdge& edge : graph.edges) {
            for (usize input = 0; input < inputCount; ++input) {
                if (!(inputIds[input] == edge.fromNode)) {
                    continue;
                }

                for (usize call = 0; call < callCount; ++call) {
                    if (!(callIds[call] == edge.toNode)) {
                        continue;
                    }

                    REQUIRE(call < randomCalls);
                    CHECK(edge.toPin == bench.env.Intern(propagated[inputNames[input]]));
                    ++edges[inputNames[input]][call];
                }
            }
        }
    }

    for (usize item = 0; item < propagatedCount; ++item) {
        for (usize call = 0; call < randomCalls; ++call) {
            CHECK(edges[item][call] == 1);
        }
    }
}

} // namespace rocks::plume_cook_test
