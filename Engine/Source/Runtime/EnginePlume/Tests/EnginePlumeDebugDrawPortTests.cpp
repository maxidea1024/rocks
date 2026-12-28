#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <EnginePlume/DebugDrawPort.generated.h>
#include <EnginePlume/DebugDrawPort.h>
#include <EnginePlume/EnginePlumePorts.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeCompiledTagData.h>
#include <Plume/PlumeLibraryEnums.h>
#include <Plume/PlumeLiveConstant.h>
#include <Plume/PlumePortArgumentDefault.h>
#include <Plume/PlumePortCallUpgrade.h>
#include <Plume/PlumePortClassDesc.h>
#include <Plume/PlumePortCopy.h>
#include <Plume/PlumePortRegistry.h>
#include <Plume/PlumePortRuntimeSource.h>
#include <Plume/PlumeTypeRegistry.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>

#include "../Private/EnginePlumeVariables.h"
#include "EnginePlumeDebugDrawHarness.h"
#include "EnginePlumeEffectFixture.h"

#include <string.h>

// PU8g2 DebugDrawPort
// 시험이다(Docs/Design/Plume/09-DataPorts/09.19-Pu8g2DebugDrawPort.ko.md 9.19.11절):
// 등록(서술·기본값·enum·판 올리기), 포트 객체, 결합, 즉시 함수 golden(UE 식 float32 모의 —
// PlumeDebugDrawGoldens.h), Execute 행·상한·CVar, 지속 도형(golden·세부·좌표 공간·찾기·즉시 상수·
// User 값), 할당 실패. World에 그리기는 EnginePlumeDebugDrawWorldTests.cpp가 본다.
namespace engine_plume_debug_draw_port_tests_file {

using namespace rocks;
using namespace rocks::engine_plume_test;
using namespace rocks::engine_plume_debug_draw_test;
namespace goldens = rocks::plume_debug_draw_goldens;
namespace names = rocks::debug_draw_port;

constexpr usize FunctionCount = 22;
constexpr usize ImmediateCount = 11;
constexpr uint32 OldFunctionVersion = 5;
constexpr uint32 NextFunctionVersion = 7;
constexpr StringView UnknownFunction = "DrawArrow";
constexpr StringView DrawKey = "Module.Draw";
constexpr StringView OtherKey = "Module.Other";
constexpr uint32 LimitedLines = 5;
constexpr uint32 BoxLines = 12;
constexpr int32 SpaceSimulationValue = 0;
constexpr int32 SpaceWorldValue = 1;
constexpr int32 SpaceLocalValue = 2;
constexpr int32 UnknownSpaceValue = 5;
constexpr int32 AxisZValue = 2;
constexpr double OwnerOffset = 100.0;
constexpr float SphereRadius = 2.0f;
constexpr float ChangedRadius = 6.0f;
constexpr StringView LiveRadiusName = "Constants.Emitter.Module.Radius";
constexpr StringView UserRadiusName = "User.DrawRadius";

constexpr const char* OutOfMemoryWarning =
    "Plume port DebugDrawPort of system {System} dropped debug lines: out of memory";
constexpr const char* UnknownSpaceWarning =
    "Plume port DebugDrawPort of system {System} found an unknown coordinate space ({Value}); the "
    "value is not transformed";

// 함수 하나의 입력 이름 수 상한이다(지속 Sphere·Cylinder 15).
constexpr usize MaxInputNames = 16;

// 함수 이름과 입력 이름(서술 차례 — 9.19.2절 표, UE GetFunctionsInternal)이다. 이름 목록은 빈
// 이름에서 끝난다.
struct ExpectedFunction {
    StringView name;
    uint32 components;
    StringView inputs[MaxInputNames];

    usize InputCount() const noexcept {
        usize count = 0;
        while (count < MaxInputNames && !inputs[count].IsEmpty()) {
            ++count;
        }

        return count;
    }
};

constexpr ExpectedFunction ExpectedFunctions[FunctionCount] = {
    {names::DrawLine, names::LineInputs, {"Execute", "Start Location", "End Location", "Color"}},
    {names::DrawRectangle,
     names::RectangleInputs,
     {"Execute", "Center", "XAxis", "YAxis", "Extents", "NumXSegments", "NumYSegments", "Color",
      "UnboundedPlane"}},
    {names::DrawCircle,
     names::CircleInputs,
     {"Execute", "Center", "XAxis", "YAxis", "Radius", "Num Segments", "Color"}},
    {names::DrawBox, names::BoxInputs, {"Execute", "Center", "Rotation", "Extents", "Color"}},
    {names::DrawSphere,
     names::SphereInputs,
     {"Execute", "Center", "Radius", "Num Segments", "Color"}},
    {names::DrawCylinder,
     names::CylinderInputs,
     {"Execute", "Center", "Axis", "Height", "Radius", "NumHeightSegments", "NumRadiusSegments",
      "Color"}},
    {names::DrawCone,
     names::ConeInputs,
     {"Execute", "Center", "Axis", "Height", "RadiusTop", "RadiusBottom", "NumHeightSegments",
      "NumRadiusSegments", "Color"}},
    {names::DrawTorus,
     names::TorusInputs,
     {"Execute", "Center", "Axis", "MajorRadius", "MinorRadius", "MajorRadiusSegments",
      "MinorRadiusSegments", "Color"}},
    {names::DrawCoordinateSystem,
     names::CoordinateSystemInputs,
     {"Execute", "Location", "Rotation", "Scale"}},
    {names::DrawGrid2D,
     names::Grid2DInputs,
     {"Execute", "Center", "Rotation", "Extents", "NumCellsX", "NumCellsY", "Color"}},
    {names::DrawGrid3D,
     names::Grid3DInputs,
     {"Execute", "Center", "Rotation", "Extents", "NumCellsX", "NumCellsY", "NumCellsZ", "Color"}},
    {names::DrawLinePersistent,
     names::LinePersistentInputs,
     {"StartLocation", "StartLocationCoordinateSpace", "EndLocation", "EndLocationCoordinateSpace",
      "Color"}},
    {names::DrawRectanglePersistent,
     names::RectanglePersistentInputs,
     {"Center", "CenterCoordinateSpace", "Offset", "OffsetCoordinateSpace", "Extents",
      "HalfExtents", "XAxis", "YAxis", "AxisVectorsCoordinateSpace", "NumXSegments", "NumYSegments",
      "UnboundedPlane", "Color"}},
    {names::DrawCirclePersistent,
     names::CirclePersistentInputs,
     {"Center", "CenterCoordinateSpace", "Offset", "OffsetCoordinateSpace", "Radius", "XAxis",
      "YAxis", "AxisVectorsCoordinateSpace", "NumSegments", "Color"}},
    {names::DrawBoxPersistent,
     names::BoxPersistentInputs,
     {"Center", "CenterCoordinateSpace", "Offset", "OffsetCoordinateSpace", "Extents",
      "HalfExtents", "RotationAxis", "RotationNormalizedAngle", "RotationCoordinateSpace",
      "Color"}},
    {names::DrawSpherePersistent,
     names::SpherePersistentInputs,
     {"Center", "Center Coordinate Space", "Offset From Center", "Offset Coordinate Space",
      "Radius", "Radius Coordinate Space", "Hemisphere X", "Hemisphere Y", "Hemisphere Z",
      "Sphere Orientation Axis", "RotationCoordinateSpace", "Additional Rotation",
      "NonUniform Scale", "Num Segments", "Color"}},
    {names::DrawCylinderPersistent,
     names::CylinderPersistentInputs,
     {"Center", "CenterCoordinateSpace", "Offset", "OffsetCoordinateSpace", "Radius", "Height",
      "IsHalfHeight", "Hemisphere X", "Hemisphere Y", "Orientation Axis",
      "OrientationAxisCoordinateSpace", "NonUniform Scale", "Num Radius Segments",
      "Num Height Segments", "Color"}},
    {names::DrawConePersistent,
     names::ConePersistentInputs,
     {"Center", "CenterCoordinateSpace", "Offset", "OffsetCoordinateSpace", "Angle", "Length",
      "Orientation Axis", "OrientationAxisCoordinateSpace", "NonUniform Scale",
      "Num Radius Segments", "Num Height Segments", "Color"}},
    {names::DrawTorusPersistent,
     names::TorusPersistentInputs,
     {"Center", "CenterCoordinateSpace", "Offset", "OffsetCoordinateSpace", "MajorRadius",
      "MinorRadius", "Orientation Axis", "OrientationAxisCoordinateSpace", "NonUniform Scale",
      "MajorRadiusSegments", "MinorRadiusSegments", "Color"}},
    {names::DrawCoordinateSystemPersistent,
     names::CoordinateSystemPersistentInputs,
     {"Center", "CenterCoordinateSpace", "Offset", "OffsetCoordinateSpace", "Rotation",
      "RotationCoordinateSpace", "Scale"}},
    {names::DrawGrid2DPersistent,
     names::Grid2DPersistentInputs,
     {"Center", "CenterCoordinateSpace", "Offset", "OffsetCoordinateSpace", "Rotation",
      "RotationCoordinateSpace", "Extents", "NumCellsX", "NumCellsY", "Color"}},
    {names::DrawGrid3DPersistent,
     names::Grid3DPersistentInputs,
     {"Center", "CenterCoordinateSpace", "Offset", "OffsetCoordinateSpace", "Rotation",
      "RotationCoordinateSpace", "Extents", "NumCellsX", "NumCellsY", "NumCellsZ", "Color"}},
};

// failing이 참이면 할당을 거절하는 allocator다(놓기는 늘 안쪽으로).
class DebugDrawSwitchAllocator final : public Allocator {
public:
    explicit DebugDrawSwitchAllocator(Allocator& inner) noexcept : inner_(inner) {
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag = 0) noexcept override {
        if (failing) {
            return Result<void*>::Failure(ErrorCode::OutOfMemory);
        }

        return inner_.Allocate(bytes, alignment, tag);
    }

    Result<void> Deallocate(void* address) noexcept override {
        return inner_.Deallocate(address);
    }

    void TrimMemory() noexcept override {
        inner_.TrimMemory();
    }

    void MarkThreadIdle() noexcept override {
        inner_.MarkThreadIdle();
    }

    void MarkThreadActive() noexcept override {
        inner_.MarkThreadActive();
    }

    bool failing = false;

private:
    Allocator& inner_;
};

// EnginePlume CVar를 콘솔로 바꾸는 설정이다(AiVariablesTestSupport.h와 같은 틀).
struct DebugDrawVariables {
    DebugDrawVariables() noexcept : fixture(rocks::test::config::DevelopmentRules()) {
        plume_hand_test::Need(engine_plume_variables::Register(fixture.Context()).IsOk() &&
                                  fixture.Context().Sync().IsOk() &&
                                  fixture.Context().CompleteStartup().IsOk(),
                              "Plume test settings could not be made");
    }

    bool Run(StringView line) noexcept {
        const auto queued = fixture.Context().ExecuteConsoleLine(line, nullptr);
        return queued && queued.Value() == config::ConsoleLineResult::Queued &&
               fixture.Context().Sync().IsOk();
    }

    rocks::test::config::ConfigFixture fixture;
};

const PlumePortClassDesc* DebugDrawDesc(PlumeTypeId& type) noexcept {
    plume_hand_test::Need(RegisterEnginePlumePorts().IsOk(),
                          "Plume engine ports were not registered");
    auto found = PlumeTypeRegistry::Find(names::Type);
    plume_hand_test::Need(static_cast<bool>(found), "DebugDrawPort type is missing");
    type = found.Value();
    return PlumePortRegistry::Find(type);
}

const goldens::ImmediateCase& ImmediateCaseNamed(StringView name) noexcept {
    for (const goldens::ImmediateCase& golden : goldens::ImmediateCases) {
        if (golden.name == name) {
            return golden;
        }
    }

    platform::Fatal("DebugDraw immediate golden case is missing");
}

const goldens::PersistentCase& PersistentCaseNamed(StringView name) noexcept {
    for (const goldens::PersistentCase& golden : goldens::PersistentCases) {
        if (golden.name == name) {
            return golden;
        }
    }

    platform::Fatal("DebugDraw persistent golden case is missing");
}

bool MatchesImmediate(DebugDrawHarness& harness, const goldens::ImmediateCase& golden) noexcept {
    return LinesMatchGolden(harness.Lines(), golden.firstLine, golden.lineCount,
                            golden.storedLines);
}

bool MatchesPersistent(DebugDrawHarness& harness, const goldens::PersistentCase& golden) noexcept {
    return LinesMatchGolden(harness.Lines(), golden.firstLine, golden.lineCount,
                            golden.storedLines);
}

// 서술 함수 하나(이름)다.
const PlumePortFunction* FunctionNamed(const PlumePortClassDesc& desc, StringView name) noexcept {
    for (const PlumePortFunction& function : desc.functions) {
        if (function.name == name) {
            return &function;
        }
    }

    return nullptr;
}

PlumeTypeId TagType(goldens::TagKind kind) noexcept {
    switch (kind) {
    case goldens::TagKind::Float:
        return PlumeTypes::Float;
    case goldens::TagKind::Vec2:
        return PlumeTypes::Vec2;
    case goldens::TagKind::Vec3:
        return PlumeTypes::Vec3;
    case goldens::TagKind::Color:
        return PlumeTypes::Color;
    case goldens::TagKind::Quat:
        return PlumeTypes::Quat;
    case goldens::TagKind::Int:
        return PlumeTypes::Int;
    case goldens::TagKind::Bool:
        return PlumeTypes::Bool;
    case goldens::TagKind::Space:
        return PlumeTypeRegistry::Find(PlumeCoordinateSpaceTypeName).Value();
    case goldens::TagKind::Axis:
        return PlumeTypeRegistry::Find(PlumeOrientationAxisTypeName).Value();
    }

    platform::Fatal("DebugDraw tag kind is unknown");
}

// 태그 하나를 script에 더한다(이름 <key>.<param>). source가 비지 않으면 값 대신 근원이다.
void AddTag(PlumeCompiledScriptData& script, StringView key, StringView param, PlumeTypeId type,
            Span<const uint8> value, StringView source = {}) noexcept {
    PlumeCompiledTagData tag(DebugDrawVmAllocator());
    tag.type = type;
    const bool made = tag.name.TryAppend(key) && tag.name.TryAppend(".") &&
                      tag.name.TryAppend(param) && tag.value.TryAppend(value) &&
                      tag.source.TryAppend(source);
    plume_hand_test::Need(made && script.compileTags.TryPushBack(Move(tag)),
                          "DebugDraw compile tag was not added");
}

template <class T>
Span<const uint8> BytesOf(const T& value) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(&value), sizeof(T));
}

// golden 지속 경우의 태그를 script에 key로 더한다.
void AddCaseTags(PlumeCompiledScriptData& script, StringView key,
                 const goldens::PersistentCase& golden) noexcept {
    for (uint32 index = 0; index < golden.tagCount; ++index) {
        const goldens::PersistentTag& tag = goldens::PersistentTags[golden.firstTag + index];
        AddTag(script, key, tag.param, TagType(tag.kind),
               Span<const uint8>(reinterpret_cast<const uint8*>(tag.value),
                                 tag.componentCount * sizeof(uint32)));
    }
}

uint32 PersistentInputs(StringView function) noexcept {
    for (const ExpectedFunction& expected : ExpectedFunctions) {
        if (expected.name == function) {
            return expected.components;
        }
    }

    platform::Fatal("DebugDraw persistent function is missing");
}

// World 효과 인스턴스 하나다(지속 도형은 World 없이도 그리지만 경고 글에 시스템 이름을 쓴다).
PlumeSystemInstance* AddWorldEffect(EffectFixture& fixture,
                                    const SharedPtr<const PlumeSystemRuntimeData>& data) noexcept {
    auto added = fixture.plume->AddEffect(data, PlumeLateUpdatePhase, {}, {});
    plume_hand_test::Need(static_cast<bool>(added), "debug draw effect was not added");
    return fixture.plume->FindInstance(added.Value());
}

// 지속 경우 하나를 그린 선이다(결합 → 앞 tick → 뒤 tick).
void DrawPersistent(DebugDrawHarness& harness, StringView function) noexcept {
    REQUIRE(harness.BindPersistent(function, PersistentInputs(function), DrawKey));
    CHECK(!harness.Tick());
    CHECK(!harness.PostTick());
}

bool Near(const Vec3& value, const Vec3& expected, float tolerance) noexcept {
    return math::Abs(value.x - expected.x) <= tolerance &&
           math::Abs(value.y - expected.y) <= tolerance &&
           math::Abs(value.z - expected.z) <= tolerance;
}

Vec3 StartOf(DebugDrawHarness& harness, usize line) noexcept {
    return harness.Lines()[line].start;
}

Vec3 EndOf(DebugDrawHarness& harness, usize line) noexcept {
    return harness.Lines()[line].end;
}

// 등록: 두 번 불러도 같은 타입이고, 서술(멤버 핀·실행 bit·인스턴스 데이터 크기·함수 22개의 이름·판·
// flag·대상·설명 key·입력 이름·성분 수·specifier)이 9.19.2절 표와 같다. 즉시 함수 기본값은 golden
// 기본 경우의 입력(UE 서명 기본값)과 같고, 지속 공간 기본값은 Local(Sphere 가운데만
// Simulation)이다.
TEST(EnginePlumeDebugDrawPort_Registration) {
    PlumeTypeId type;
    const PlumePortClassDesc* desc = DebugDrawDesc(type);
    REQUIRE(desc != nullptr);
    REQUIRE(RegisterEnginePlumePorts());
    auto again = PlumeTypeRegistry::Find(names::Type);
    REQUIRE(again);
    CHECK(again.Value() == type);
    auto byObject = PlumePortRegistry::FindByObjectType(TypeIdOf<DebugDrawPort>());
    REQUIRE(byObject);
    CHECK(byObject.Value() == type);
    CHECK(desc->memberPinName == names::MemberPin);
    CHECK(desc->instanceDataSize == sizeof(DebugDrawPortInstanceData));
    CHECK(desc->targets == PlumePortTargets::Cpu);
    CHECK(desc->runtime == (PlumePortRuntimeFlags::PreTick | PlumePortRuntimeFlags::PostTick |
                            PlumePortRuntimeFlags::RefreshInPlace));
    CHECK(desc->classFlags == PlumePortClassFlags::None);
    REQUIRE(desc->upgrade != nullptr);
    REQUIRE(desc->functions.Size() == FunctionCount);

    auto spaceType = PlumeTypeRegistry::Find(PlumeCoordinateSpaceTypeName);
    auto axisType = PlumeTypeRegistry::Find(PlumeOrientationAxisTypeName);
    REQUIRE((spaceType && axisType));
    const PlumePortFunctionFlags common = PlumePortFunctionFlags::Member |
                                          PlumePortFunctionFlags::RequiresExecPin |
                                          PlumePortFunctionFlags::Experimental;
    for (usize index = 0; index < FunctionCount; ++index) {
        const PlumePortFunction& function = desc->functions[index];
        const ExpectedFunction& expected = ExpectedFunctions[index];
        const bool persistent = index >= ImmediateCount;
        CHECK(function.name == expected.name);
        CHECK(function.version == names::FunctionVersion);
        CHECK(function.targets == PlumePortTargets::Cpu);
        CHECK(function.roles == 0);
        CHECK(function.outputs.IsEmpty());
        CHECK(function.flags == (persistent ? common | PlumePortFunctionFlags::CompileTagGenerator
                                            : common | PlumePortFunctionFlags::RequiresSerial));
        CHECK(function.description.key.StartsWith("Plume.DebugDrawPort."));
        CHECK(function.description.key.EndsWith(function.name));
        CHECK(!function.description.source.IsEmpty());
        if (persistent) {
            REQUIRE(function.specifiers.Size() == 1);
            CHECK(function.specifiers[0].key == names::IdentifierSpecifier);
            CHECK(function.specifiers[0].defaultValue.IsEmpty());
        } else {
            CHECK(function.specifiers.IsEmpty());
        }

        REQUIRE(function.inputs.Size() == expected.InputCount());
        uint32 components = 0;
        for (usize argument = 0; argument < expected.InputCount(); ++argument) {
            const PlumePortArgument& input = function.inputs[argument];
            CHECK(input.name == expected.inputs[argument]);
            auto inputType = PlumeTypeRegistry::Find(input.type);
            REQUIRE(inputType);
            const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(inputType.Value());
            REQUIRE(layout != nullptr);
            components +=
                static_cast<uint32>(layout->floatOffsets.Size() + layout->int32Offsets.Size());
            if (inputType.Value() == spaceType.Value()) {
                Array<uint8> bytes(DebugDrawVmAllocator());
                REQUIRE(PlumePortArgumentDefaultBytes(input, inputType.Value(), bytes));
                int32 value = -1;
                REQUIRE(bytes.Size() == sizeof(value));
                memcpy(&value, bytes.Data(), sizeof(value));
                const bool sphereCenter =
                    function.name == names::DrawSpherePersistent && argument == 1;
                CHECK(value == (sphereCenter ? SpaceSimulationValue : SpaceLocalValue));
            }

            if (inputType.Value() == axisType.Value()) {
                Array<uint8> bytes(DebugDrawVmAllocator());
                REQUIRE(PlumePortArgumentDefaultBytes(input, inputType.Value(), bytes));
                int32 value = -1;
                REQUIRE(bytes.Size() == sizeof(value));
                memcpy(&value, bytes.Data(), sizeof(value));
                CHECK(value == AxisZValue);
            }
        }

        CHECK(components == expected.components);
    }

    // 즉시 함수 기본값(서명 기본값 → 타입 편집기 기본값)과 성분 종류가 golden 기본 경우와 같다.
    // bool은 0 아님만 본다(저장 기본값 1, VM 참 −1).
    for (const goldens::ImmediateCase& golden : goldens::ImmediateCases) {
        if (!golden.name.EndsWith("Default")) {
            continue;
        }

        const PlumePortFunction* function = FunctionNamed(*desc, golden.function);
        REQUIRE(function != nullptr);
        uint32 component = 0;
        for (const PlumePortArgument& input : function->inputs) {
            auto inputType = PlumeTypeRegistry::Find(input.type);
            REQUIRE(inputType);
            const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(inputType.Value());
            REQUIRE(layout != nullptr);
            Array<uint8> bytes(DebugDrawVmAllocator());
            REQUIRE(PlumePortArgumentDefaultBytes(input, inputType.Value(), bytes));
            const usize count = layout->floatOffsets.Size() + layout->int32Offsets.Size();
            REQUIRE(bytes.Size() == count * sizeof(uint32));
            for (usize index = 0; index < count; ++index) {
                uint32 bits = 0;
                memcpy(&bits, bytes.Data() + index * sizeof(uint32), sizeof(bits));
                const bool isFloat = !layout->floatOffsets.IsEmpty();
                CHECK(((golden.floatMask >> component) & 1u) == (isFloat ? 1u : 0u));
                if (inputType.Value() == PlumeTypes::Bool) {
                    CHECK((bits != 0) == (golden.inputs[component] != 0));
                } else {
                    CHECK(bits == golden.inputs[component]);
                }

                ++component;
            }
        }

        CHECK(component == golden.inputCount);
    }

    // enum: UE ENiagaraOrientationAxis·ENiagaraCoordinateSpace 차례(0–2).
    const Span<const PlumeEnumValue> axes = PlumeTypeRegistry::EnumValues(axisType.Value());
    REQUIRE(axes.Size() == 3);
    CHECK(axes[0].name == "XAxis");
    CHECK(axes[1].name == "YAxis");
    CHECK(axes[2].name == "ZAxis");
    const Span<const PlumeEnumValue> spaces = PlumeTypeRegistry::EnumValues(spaceType.Value());
    REQUIRE(spaces.Size() == 3);
    CHECK(spaces[0].name == "Simulation");
    CHECK(spaces[1].name == "World");
    CHECK(spaces[2].name == "Local");
    for (int32 index = 0; index < 3; ++index) {
        CHECK(axes[static_cast<usize>(index)].value == index);
        CHECK(spaces[static_cast<usize>(index)].value == index);
    }

    // 판 올리기: 판 6 미만의 22개 이름은 참(이름·specifier 그대로), 판 6과 모르는 이름은 거짓.
    Array<PlumePortSpecifierValue> specifiers(DebugDrawVmAllocator());
    NamePool pool(DebugDrawVmAllocator());
    REQUIRE(pool.Initialize());
    PlumePortCallUpgrade edit(DebugDrawVmAllocator(), specifiers, pool);
    for (const PlumePortFunction& function : desc->functions) {
        auto old = desc->upgrade(function.name, OldFunctionVersion, edit);
        REQUIRE(old);
        CHECK(old.Value());
        auto zero = desc->upgrade(function.name, 0, edit);
        REQUIRE(zero);
        CHECK(zero.Value());
        auto latest = desc->upgrade(function.name, names::FunctionVersion, edit);
        REQUIRE(latest);
        CHECK(!latest.Value());
    }

    CHECK(edit.renames.IsEmpty());
    CHECK(edit.renamedTo.IsEmpty());
    CHECK(specifiers.IsEmpty());
    auto unknown = desc->upgrade(UnknownFunction, OldFunctionVersion, edit);
    REQUIRE(unknown);
    CHECK(!unknown.Value());
}

// 포트 객체: 기본값 0, 같음·복사는 칸 하나, 실행 객체를 만든다.
TEST(EnginePlumeDebugDrawPort_Object) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    ObjectRegistry& registry = fixture.world->Objects();
    auto first =
        registry.NewObject<DebugDrawPort>(fixture.world->Access(), TypeIdOf<DebugDrawPort>());
    auto second =
        registry.NewObject<DebugDrawPort>(fixture.world->Access(), TypeIdOf<DebugDrawPort>());
    REQUIRE((first && second));
    RootRef<DebugDrawPort> firstRoot = Move(first.Value());
    RootRef<DebugDrawPort> secondRoot = Move(second.Value());
    const auto portOf = [&](ObjectHandle handle) noexcept -> DebugDrawPort* {
        auto writable = registry.ResolveForWrite<DebugDrawPort>(fixture.world->Access(), handle);
        if (!writable) {
            return nullptr;
        }

        auto pointer = writable.Value().Get();
        return pointer ? pointer.Value() : nullptr;
    };
    DebugDrawPort* port = portOf(firstRoot.Handle());
    DebugDrawPort* other = portOf(secondRoot.Handle());
    REQUIRE((port != nullptr && other != nullptr));
    CHECK(port->overrideMaxLineInstances == 0);
    CHECK(port->Equals(*other));
    port->overrideMaxLineInstances = LimitedLines;
    CHECK(!port->Equals(*other));
    REQUIRE(
        PlumeCopyPort(registry, fixture.world->Access(), firstRoot.Handle(), secondRoot.Handle()));
    other = portOf(secondRoot.Handle());
    REQUIRE(other != nullptr);
    CHECK(other->overrideMaxLineInstances == LimitedLines);
    CHECK(port->Equals(*other));
    auto made = port->MakeRuntime(PlumePortRuntimeSource{});
    REQUIRE(made);
    CHECK(made.Value() != nullptr);
}

// 결합: 즉시 함수 11개는 specifier 없이, 지속 함수 11개는 Identifier·CompilerTagKey 둘(차례
// 상관없음)로 된다. 데이터 없음·판·출력·성분 수·이름·빈 key·specifier 모양이 다르면 NotFound다.
// 같은 (key, 도형)은 한 번만 더하고, 더하면 다시 찾게 한다.
TEST(EnginePlumeDebugDrawPort_Bind) {
    SystemAllocator allocator;
    const DebugDrawPortRuntime runtime(allocator, 0);
    DebugDrawHarness harness(runtime, nullptr);
    REQUIRE(harness.initialized);
    const auto notFound = [](const Result<PlumeVmBoundExternal>& bound) noexcept {
        return !bound && bound.Error() == ErrorCode::NotFound;
    };

    for (usize index = 0; index < ImmediateCount; ++index) {
        const ExpectedFunction& expected = ExpectedFunctions[index];
        CHECK(harness.TryBind(expected.name, expected.components));
        CHECK(notFound(harness.TryBind(expected.name, expected.components + 1)));
        CHECK(
            notFound(harness.TryBind(expected.name, expected.components, {}, OldFunctionVersion)));
        CHECK(
            notFound(harness.TryBind(expected.name, expected.components, {}, NextFunctionVersion)));
        PlumePortBindInfo withOutput;
        withOutput.function = expected.name;
        withOutput.functionVersion = names::FunctionVersion;
        withOutput.inputCount = expected.components;
        withOutput.outputCount = 1;
        CHECK(notFound(runtime.Bind(withOutput, harness.storage)));
        withOutput.outputCount = 0;
        CHECK(notFound(runtime.Bind(withOutput, nullptr)));
        // 즉시 함수 이름을 지속 specifier로 결합하면 NotFound다.
        CHECK(notFound(harness.BindPersistent(expected.name, expected.components, DrawKey)));
    }

    CHECK(notFound(harness.TryBind(UnknownFunction, 0)));
    CHECK(harness.State().shapeKeys.IsEmpty());

    for (usize index = ImmediateCount; index < FunctionCount; ++index) {
        const ExpectedFunction& expected = ExpectedFunctions[index];
        CHECK(notFound(harness.TryBind(expected.name, expected.components)));
        CHECK(notFound(harness.BindPersistent(expected.name, expected.components, StringView())));
        CHECK(notFound(harness.BindPersistent(expected.name, expected.components + 1, DrawKey)));
        harness.State().resolvedShapes = true;
        CHECK(harness.BindPersistent(expected.name, expected.components, DrawKey));
        CHECK(!harness.State().resolvedShapes);
    }

    CHECK(harness.State().shapeKeys.Size() == FunctionCount - ImmediateCount);
    // 같은 (key, 도형)은 하나다. 다른 key는 더한다.
    harness.State().resolvedShapes = true;
    CHECK(harness.BindPersistent(names::DrawLinePersistent, names::LinePersistentInputs, DrawKey));
    CHECK(harness.State().resolvedShapes);
    CHECK(harness.State().shapeKeys.Size() == FunctionCount - ImmediateCount);
    CHECK(harness.BindPersistent(names::DrawLinePersistent, names::LinePersistentInputs, OtherKey));
    CHECK(harness.State().shapeKeys.Size() == FunctionCount - ImmediateCount + 1);

    // specifier 모양: Identifier만·CompilerTagKey만·모르는 key 둘·차례 바꿈.
    PlumeCompiledSpecifierData identifier(allocator);
    PlumeCompiledSpecifierData key(allocator);
    PlumeCompiledSpecifierData stray(allocator);
    REQUIRE((identifier.key.TryAppend(names::IdentifierSpecifier) &&
             identifier.value.TryAppend("Draw") &&
             key.key.TryAppend(PlumeCompilerTagKeySpecifier) && key.value.TryAppend(DrawKey) &&
             stray.key.TryAppend("Other") && stray.value.TryAppend("Value")));
    const auto bindWith =
        [&](std::initializer_list<const PlumeCompiledSpecifierData*> list) noexcept {
            Array<PlumeCompiledSpecifierData> values(allocator);
            for (const PlumeCompiledSpecifierData* item : list) {
                PlumeCompiledSpecifierData copy(allocator);
                plume_hand_test::Need(copy.key.TryAppend(item->key.View()) &&
                                          copy.value.TryAppend(item->value.View()) &&
                                          values.TryPushBack(Move(copy)),
                                      "specifier copy failed");
            }

            return harness.TryBind(names::DrawBoxPersistent, names::BoxPersistentInputs,
                                   values.View());
        };
    CHECK(notFound(bindWith({&identifier})));
    CHECK(notFound(bindWith({&key})));
    CHECK(notFound(bindWith({&stray, &key})));
    CHECK(notFound(bindWith({&identifier, &stray})));
    CHECK(notFound(bindWith({&identifier, &key, &stray})));
    CHECK(bindWith({&key, &identifier}));
}

#if ROCKS_DEBUG_DRAWING

// 즉시 함수 golden: 경우마다 선 수·차례·좌표(경우 크기의 4 ulp)·색이 UE 식 모의와 같다. VM clamp
// 경계, 원기둥 칸 0·음수, 격자 칸 0, 겹친 격자, 색 clamp(−1·2·NaN)를 덮는다.
TEST(EnginePlumeDebugDrawPort_ImmediateGoldens) {
    SystemAllocator allocator;
    const DebugDrawPortRuntime runtime(allocator, 0);
    DebugDrawHarness harness(runtime, nullptr);
    REQUIRE(harness.initialized);
    for (const goldens::ImmediateCase& golden : goldens::ImmediateCases) {
        CHECK(!harness.Tick());
        CHECK(harness.Lines().IsEmpty());
        REQUIRE(harness.RunCase(golden));
        CHECK(MatchesImmediate(harness, golden));
    }
}

// Execute: 거짓 행은 그리지 않지만 그 행 입력을 소비한다(다음 행 값이 맞다). 앞 tick이 선을 비운다.
TEST(EnginePlumeDebugDrawPort_ExecuteRows) {
    SystemAllocator allocator;
    const DebugDrawPortRuntime runtime(allocator, 0);
    DebugDrawHarness harness(runtime, nullptr);
    REQUIRE(harness.initialized);
    const goldens::ImmediateCase& circle = ImmediateCaseNamed("CircleDefault");
    const goldens::ImmediateCase& rotated = ImmediateCaseNamed("BoxRotated");
    const goldens::ImmediateCase& box = ImmediateCaseNamed("BoxDefault");
    uint32 rows[2 * goldens::MaxImmediateInputs] = {};
    // 행 0: 다른 원(Execute 거짓), 행 1: 기본 원.
    const goldens::ImmediateCase& other = ImmediateCaseNamed("CircleThree");
    memcpy(rows, other.inputs, other.inputCount * sizeof(uint32));
    rows[0] = static_cast<uint32>(DebugDrawVmFalse);
    memcpy(rows + circle.inputCount, circle.inputs, circle.inputCount * sizeof(uint32));
    CHECK(!harness.Tick());
    REQUIRE(harness.Run(circle.function, circle.inputCount, circle.floatMask,
                        Span<const uint32>(rows, 2 * circle.inputCount), 2));
    CHECK(MatchesImmediate(harness, circle));

    // 상자 세 행(참·거짓·참): 앞 상자 다음에 회전 상자다.
    uint32 boxes[3 * goldens::MaxImmediateInputs] = {};
    memcpy(boxes, box.inputs, box.inputCount * sizeof(uint32));
    memcpy(boxes + box.inputCount, box.inputs, box.inputCount * sizeof(uint32));
    boxes[box.inputCount] = static_cast<uint32>(DebugDrawVmFalse);
    memcpy(boxes + 2 * box.inputCount, rotated.inputs, rotated.inputCount * sizeof(uint32));
    CHECK(!harness.Tick());
    REQUIRE(harness.Run(box.function, box.inputCount, box.floatMask,
                        Span<const uint32>(boxes, 3 * box.inputCount), 3));
    REQUIRE(harness.Lines().Size() == 2 * BoxLines);
    CHECK(LinesMatchGolden(harness.Lines().Slice(0, BoxLines), box.firstLine, BoxLines, BoxLines));
    CHECK(LinesMatchGolden(harness.Lines().Slice(BoxLines, BoxLines), rotated.firstLine, BoxLines,
                           BoxLines));
    CHECK(!harness.Tick());
    CHECK(harness.Lines().IsEmpty());
}

// 상한: overrideMaxLineInstances 5면 상자(12선) 뒤 선이 5개이고 다음 선도 더하지 않는다. 0이면
// 상한이 없다.
TEST(EnginePlumeDebugDrawPort_LineLimit) {
    SystemAllocator allocator;
    const goldens::ImmediateCase& box = ImmediateCaseNamed("BoxDefault");
    const goldens::ImmediateCase& line = ImmediateCaseNamed("LineDefault");
    {
        const DebugDrawPortRuntime runtime(allocator, LimitedLines);
        DebugDrawHarness harness(runtime, nullptr);
        REQUIRE(harness.initialized);
        CHECK(!harness.Tick());
        CHECK(harness.State().maxLines == LimitedLines);
        REQUIRE(harness.RunCase(box));
        CHECK(harness.Lines().Size() == LimitedLines);
        CHECK(LinesMatchGolden(harness.Lines(), box.firstLine, LimitedLines, LimitedLines));
        REQUIRE(harness.RunCase(line));
        CHECK(harness.Lines().Size() == LimitedLines);
    }

    const DebugDrawPortRuntime unlimited(allocator, 0);
    DebugDrawHarness harness(unlimited, nullptr);
    REQUIRE(harness.initialized);
    CHECK(!harness.Tick());
    CHECK(harness.State().maxLines == 0);
    REQUIRE(harness.RunCase(box));
    REQUIRE(harness.RunCase(box));
    CHECK(harness.Lines().Size() == 2 * BoxLines);

    const DebugDrawPortRuntime huge(allocator, NumericLimits<uint32>::Max());
    DebugDrawHarness clamped(huge, nullptr);
    REQUIRE(clamped.initialized);
    CHECK(!clamped.Tick());
    CHECK(clamped.State().maxLines == static_cast<uint32>(NumericLimits<int32>::Max()));
}

// CVar plume.debug_draw.enabled 0: 즉시 함수가 선을 더하지 않고 지속 도형도 그리지 않는다. 1로
// 되돌리면 다시 그린다.
TEST(EnginePlumeDebugDrawPort_CVarOff) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    DebugDrawVariables variables;
    SystemAllocator allocator;
    const DebugDrawPortRuntime runtime(allocator, 0);
    PlumeCompiledSystemData compiled;
    const goldens::PersistentCase& persistent = PersistentCaseNamed("BoxValid");
    AddCaseTags(compiled.systemUpdate, DrawKey, persistent);
    DebugDrawHarness harness(runtime, AddWorldEffect(fixture, fixture.data), &compiled);
    REQUIRE(harness.initialized);
    REQUIRE(harness.BindPersistent(persistent.function, PersistentInputs(persistent.function),
                                   DrawKey));
    const goldens::ImmediateCase& box = ImmediateCaseNamed("BoxDefault");
    REQUIRE(variables.Run("plume.debug_draw.enabled 0"));
    CHECK(engine_plume_variables::DebugDrawEnabledVar.GetOrDefault() == 0);
    CHECK(!harness.Tick());
    REQUIRE(harness.RunCase(box));
    CHECK(!harness.PostTick());
    CHECK(harness.Lines().IsEmpty());
    REQUIRE(variables.Run("plume.debug_draw.enabled 1"));
    CHECK(!harness.Tick());
    REQUIRE(harness.RunCase(box));
    CHECK(!harness.PostTick());
    CHECK(harness.Lines().Size() == 2 * BoxLines);
}

// 지속 도형 golden: 도형 11개의 태그가 다 있을 때와 유효 태그만 있을 때(그리기 기본값 — Sphere
// 반지름 1·칸 36 등) 선이 UE 식 모의와 같다. 그리는 조건이 거짓이면(Line 두 끝 같음, 좌표축 크기
// 없음, 격자 크기 없음) 선이 없다. Torus 칸 태그가 있어도 16·8이다(UE 타입 불일치 그대로).
TEST(EnginePlumeDebugDrawPort_PersistentGoldens) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    const DebugDrawPortRuntime runtime(allocator, 0);
    PlumeSystemInstance* instance = AddWorldEffect(fixture, fixture.data);
    REQUIRE(instance != nullptr);
    for (const goldens::PersistentCase& golden : goldens::PersistentCases) {
        PlumeCompiledSystemData compiled;
        AddCaseTags(compiled.systemUpdate, DrawKey, golden);
        DebugDrawHarness harness(runtime, instance, &compiled);
        REQUIRE(harness.initialized);
        DrawPersistent(harness, golden.function);
        CHECK(harness.State().resolvedShapes);
        CHECK(MatchesPersistent(harness, golden));
        // 다음 tick도 같은 선이다(찾기는 한 번, 그리기는 tick마다).
        CHECK(!harness.Tick());
        CHECK(!harness.PostTick());
        CHECK(MatchesPersistent(harness, golden));
    }
}

// 도형 세부: Sphere world 회전의 원천은 Radius Coordinate Space다(RotationCoordinateSpace를 바꿔도
// 선이 같고 Radius 공간을 바꾸면 달라진다). Torus NonUniform Scale은 선을 바꾸지 않는다. Box world
// 크기는 RotationCoordinateSpace가 Local이면 소유자 크기를 곱한다.
TEST(EnginePlumeDebugDrawPort_PersistentDetails) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    const DebugDrawPortRuntime runtime(allocator, 0);
    PlumeSystemInstance* instance = AddWorldEffect(fixture, fixture.data);
    REQUIRE(instance != nullptr);
    // 소유자: z 축 90° 회전, 크기 2.
    const Transform owner(Rotator<double>(0.0, 90.0, 0.0).ToQuaternion(), Vec3d::Zero(),
                          Vec3d(2.0, 2.0, 2.0));
    REQUIRE(instance->SetTransform(owner));
    auto spaceType = PlumeTypeRegistry::Find(PlumeCoordinateSpaceTypeName);
    REQUIRE(spaceType);

    const auto drawSphere = [&](int32 radiusSpace, int32 rotationSpace,
                                Array<DebugDrawPortLine>& out) noexcept {
        PlumeCompiledSystemData compiled;
        const float radius = SphereRadius;
        const int32 segments = 4;
        const Vec3 axis(0.0f, 1.0f, 0.0f);
        AddTag(compiled.systemUpdate, DrawKey, "Radius", PlumeTypes::Float, BytesOf(radius));
        AddTag(compiled.systemUpdate, DrawKey, "Num Segments", PlumeTypes::Int, BytesOf(segments));
        AddTag(compiled.systemUpdate, DrawKey, "Sphere Orientation Axis", PlumeTypes::Vec3,
               BytesOf(axis));
        AddTag(compiled.systemUpdate, DrawKey, "Radius Coordinate Space", spaceType.Value(),
               BytesOf(radiusSpace));
        AddTag(compiled.systemUpdate, DrawKey, "RotationCoordinateSpace", spaceType.Value(),
               BytesOf(rotationSpace));
        DebugDrawHarness harness(runtime, instance, &compiled);
        REQUIRE(harness.initialized);
        DrawPersistent(harness, names::DrawSpherePersistent);
        out.Clear();
        REQUIRE(out.TryAppend(harness.Lines()));
    };
    Array<DebugDrawPortLine> base(allocator);
    Array<DebugDrawPortLine> rotationChanged(allocator);
    Array<DebugDrawPortLine> radiusChanged(allocator);
    drawSphere(SpaceLocalValue, SpaceWorldValue, base);
    drawSphere(SpaceLocalValue, SpaceLocalValue, rotationChanged);
    drawSphere(SpaceWorldValue, SpaceWorldValue, radiusChanged);
    REQUIRE(!base.IsEmpty());
    REQUIRE(base.Size() == rotationChanged.Size());
    REQUIRE(base.Size() == radiusChanged.Size());
    CHECK(memcmp(base.Data(), rotationChanged.Data(), base.Size() * sizeof(DebugDrawPortLine)) ==
          0);
    CHECK(memcmp(base.Data(), radiusChanged.Data(), base.Size() * sizeof(DebugDrawPortLine)) != 0);

    const auto drawTorus = [&](const Vec3& scale, Array<DebugDrawPortLine>& out) noexcept {
        PlumeCompiledSystemData compiled;
        const float major = 10.0f;
        AddTag(compiled.systemUpdate, DrawKey, "MajorRadius", PlumeTypes::Float, BytesOf(major));
        AddTag(compiled.systemUpdate, DrawKey, "NonUniform Scale", PlumeTypes::Vec3,
               BytesOf(scale));
        DebugDrawHarness harness(runtime, instance, &compiled);
        REQUIRE(harness.initialized);
        DrawPersistent(harness, names::DrawTorusPersistent);
        out.Clear();
        REQUIRE(out.TryAppend(harness.Lines()));
    };
    Array<DebugDrawPortLine> unitTorus(allocator);
    Array<DebugDrawPortLine> scaledTorus(allocator);
    drawTorus(Vec3::One(), unitTorus);
    drawTorus(Vec3(3.0f, 0.5f, 7.0f), scaledTorus);
    REQUIRE(!unitTorus.IsEmpty());
    REQUIRE(unitTorus.Size() == scaledTorus.Size());
    CHECK(memcmp(unitTorus.Data(), scaledTorus.Data(),
                 unitTorus.Size() * sizeof(DebugDrawPortLine)) == 0);

    // Box: 축 0, 크기 2(반 1), RotationCoordinateSpace Local → world 회전·크기가 소유자 것이다.
    // 첫 선은 (1,1,1)→(−1,1,1)을 크기 2·z 90° 돌린 (−2,2,2)→(−2,−2,2)다(가운데 World 원점).
    PlumeCompiledSystemData compiled;
    const Vec3 extents(2.0f, 2.0f, 2.0f);
    const int32 local = SpaceLocalValue;
    const Vec3 center = Vec3::Zero();
    const int32 world = SpaceWorldValue;
    AddTag(compiled.systemUpdate, DrawKey, "Extents", PlumeTypes::Vec3, BytesOf(extents));
    AddTag(compiled.systemUpdate, DrawKey, "RotationCoordinateSpace", spaceType.Value(),
           BytesOf(local));
    AddTag(compiled.systemUpdate, DrawKey, "Center", PlumeTypes::Vec3, BytesOf(center));
    AddTag(compiled.systemUpdate, DrawKey, "CenterCoordinateSpace", spaceType.Value(),
           BytesOf(world));
    DebugDrawHarness harness(runtime, instance, &compiled);
    REQUIRE(harness.initialized);
    DrawPersistent(harness, names::DrawBoxPersistent);
    REQUIRE(harness.Lines().Size() == BoxLines);
    constexpr float BoxTolerance = 1.0e-5f;
    CHECK(Near(StartOf(harness, 0), Vec3(-2.0f, 2.0f, 2.0f), BoxTolerance));
    CHECK(Near(EndOf(harness, 0), Vec3(-2.0f, -2.0f, 2.0f), BoxTolerance));
}

// 좌표 공간(9.19.7절): 공간 태그가 없으면 Simulation(월드 이미터면 World), 벡터 태그가 없으면
// Local이다. 월드 이미터의 Local 원천은 시뮬레이션 변환을 거친다. Box 가운데는 World로 한 번 더
// 가고(월드 이미터는 그대로), Cylinder 가운데의 목적은 World다. 로컬 이미터의 World 원천은 Local로
// 돌아간다. 범위 밖 공간 값은 바꾸지 않고 경고 한 줄이다.
TEST(EnginePlumeDebugDrawPort_PersistentSpaces) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    const DebugDrawPortRuntime runtime(allocator, 0);
    PlumeSystemInstance* worldInstance = AddWorldEffect(fixture, fixture.data);
    REQUIRE(worldInstance != nullptr);
    const Transform owner(Quatd::Identity(), Vec3d(OwnerOffset, 0.0, 0.0), Vec3d::One());
    REQUIRE(worldInstance->SetTransform(owner));
    auto spaceType = PlumeTypeRegistry::Find(PlumeCoordinateSpaceTypeName);
    REQUIRE(spaceType);
    const float offset = static_cast<float>(OwnerOffset);
    const Vec3 start(1.0f, 2.0f, 3.0f);
    const Vec3 end(4.0f, 5.0f, 6.0f);

    // Line: 시작은 공간 태그 없음(그대로), 끝은 없음(Local 0 → 시뮬레이션 (100,0,0)).
    {
        PlumeCompiledSystemData compiled;
        AddTag(compiled.systemUpdate, DrawKey, "StartLocation", PlumeTypes::Vec3, BytesOf(start));
        DebugDrawHarness harness(runtime, worldInstance, &compiled);
        REQUIRE(harness.initialized);
        DrawPersistent(harness, names::DrawLinePersistent);
        REQUIRE(harness.Lines().Size() == 1);
        CHECK(StartOf(harness, 0) == start);
        CHECK(EndOf(harness, 0) == Vec3(offset, 0.0f, 0.0f));
    }

    // Line: 끝이 Local 태그 → +100, 시작은 World 태그 → 그대로.
    {
        PlumeCompiledSystemData compiled;
        const int32 local = SpaceLocalValue;
        const int32 world = SpaceWorldValue;
        AddTag(compiled.systemUpdate, DrawKey, "StartLocation", PlumeTypes::Vec3, BytesOf(start));
        AddTag(compiled.systemUpdate, DrawKey, "StartLocationCoordinateSpace", spaceType.Value(),
               BytesOf(world));
        AddTag(compiled.systemUpdate, DrawKey, "EndLocation", PlumeTypes::Vec3, BytesOf(end));
        AddTag(compiled.systemUpdate, DrawKey, "EndLocationCoordinateSpace", spaceType.Value(),
               BytesOf(local));
        DebugDrawHarness harness(runtime, worldInstance, &compiled);
        REQUIRE(harness.initialized);
        DrawPersistent(harness, names::DrawLinePersistent);
        REQUIRE(harness.Lines().Size() == 1);
        CHECK(StartOf(harness, 0) == start);
        CHECK(EndOf(harness, 0) == Vec3(end.x + offset, end.y, end.z));
    }

    // Cylinder: 가운데 Local 태그 → World 목적 +100(첫 선의 아래 점 = 가운데 + 반지름 y − 반 높이).
    {
        PlumeCompiledSystemData compiled;
        const int32 local = SpaceLocalValue;
        const float radius = 1.0f;
        const float height = 2.0f;
        AddTag(compiled.systemUpdate, DrawKey, "Center", PlumeTypes::Vec3, BytesOf(start));
        AddTag(compiled.systemUpdate, DrawKey, "CenterCoordinateSpace", spaceType.Value(),
               BytesOf(local));
        AddTag(compiled.systemUpdate, DrawKey, "Radius", PlumeTypes::Float, BytesOf(radius));
        AddTag(compiled.systemUpdate, DrawKey, "Height", PlumeTypes::Float, BytesOf(height));
        DebugDrawHarness harness(runtime, worldInstance, &compiled);
        REQUIRE(harness.initialized);
        DrawPersistent(harness, names::DrawCylinderPersistent);
        REQUIRE(!harness.Lines().IsEmpty());
        // 첫 반지름 칸(16칸)의 아래 점: (sin(2π/16), cos(2π/16), −1) + 가운데.
        constexpr float CylinderTolerance = 1.0e-4f;
        constexpr float CylinderSegments = 16.0f;
        const float angle = 2.0f * math::Pi<float> / CylinderSegments;
        const Vec3 expected(start.x + offset + math::Sin(angle), start.y + math::Cos(angle),
                            start.z - 1.0f);
        CHECK(Near(StartOf(harness, 0), expected, CylinderTolerance));
    }

    // 범위 밖 공간 값: 바꾸지 않고 경고 한 줄(두 번 그려도 한 줄).
    {
        PlumeCompiledSystemData compiled;
        const int32 unknown = UnknownSpaceValue;
        AddTag(compiled.systemUpdate, DrawKey, "StartLocation", PlumeTypes::Vec3, BytesOf(start));
        AddTag(compiled.systemUpdate, DrawKey, "StartLocationCoordinateSpace", spaceType.Value(),
               BytesOf(unknown));
        AddTag(compiled.systemUpdate, DrawKey, "EndLocation", PlumeTypes::Vec3, BytesOf(end));
        AddTag(compiled.systemUpdate, DrawKey, "EndLocationCoordinateSpace", spaceType.Value(),
               BytesOf(unknown));
        DebugDrawHarness harness(runtime, worldInstance, &compiled);
        REQUIRE(harness.initialized);
        DrawPersistent(harness, names::DrawLinePersistent);
        CHECK(!harness.Tick());
        CHECK(!harness.PostTick());
        REQUIRE(harness.Lines().Size() == 1);
        CHECK(StartOf(harness, 0) == start);
        CHECK(EndOf(harness, 0) == end);
        CHECK(logs.Count(UnknownSpaceWarning) == 1);
    }

    // 로컬 이미터(이미터 스크립트 태그): World 태그 시작은 Local로 −100, 공간 태그 없는 끝은
    // Simulation = Local이라 그대로. Box 가운데는 World로 한 번 더 간다(+100).
    RuntimeSource localSource;
    localSource.versionA.localSpace = true;
    PlumeSystemInstance* localInstance = AddWorldEffect(fixture, localSource.Make());
    REQUIRE(localInstance != nullptr);
    REQUIRE(localInstance->EmitterCount() >= 1);
    REQUIRE(localInstance->Emitter(0).Frame().localSpace);
    REQUIRE(localInstance->SetTransform(owner));
    {
        PlumeCompiledSystemData compiled;
        REQUIRE(compiled.emitters.TryEmplaceBack());
        compiled.emitters[0].enabled = true;
        const int32 world = SpaceWorldValue;
        AddTag(compiled.emitters[0].particleUpdate, DrawKey, "StartLocation", PlumeTypes::Vec3,
               BytesOf(start));
        AddTag(compiled.emitters[0].particleUpdate, DrawKey, "StartLocationCoordinateSpace",
               spaceType.Value(), BytesOf(world));
        AddTag(compiled.emitters[0].particleUpdate, DrawKey, "EndLocation", PlumeTypes::Vec3,
               BytesOf(end));
        DebugDrawHarness harness(runtime, localInstance, &compiled);
        REQUIRE(harness.initialized);
        DrawPersistent(harness, names::DrawLinePersistent);
        REQUIRE(harness.State().shapes.Size() == 1);
        CHECK(harness.State().shapes[0].simSpaceIsLocal);
        CHECK(harness.State().shapes[0].script == 3);
        REQUIRE(harness.Lines().Size() == 1);
        CHECK(StartOf(harness, 0) == Vec3(start.x - offset, start.y, start.z));
        CHECK(EndOf(harness, 0) == end);
    }

    {
        PlumeCompiledSystemData compiled;
        REQUIRE(compiled.emitters.TryEmplaceBack());
        compiled.emitters[0].enabled = true;
        const Vec3 extents(2.0f, 2.0f, 2.0f);
        AddTag(compiled.emitters[0].particleSpawn, DrawKey, "Extents", PlumeTypes::Vec3,
               BytesOf(extents));
        DebugDrawHarness harness(runtime, localInstance, &compiled);
        REQUIRE(harness.initialized);
        DrawPersistent(harness, names::DrawBoxPersistent);
        REQUIRE(harness.State().shapes.Size() == 1);
        CHECK(harness.State().shapes[0].script == 2);
        REQUIRE(harness.Lines().Size() == BoxLines);
        // 첫 선 (1,1,1)→(−1,1,1)이 +100 옮겨진다.
        CHECK(StartOf(harness, 0) == Vec3(1.0f + offset, 1.0f, 1.0f));
        CHECK(EndOf(harness, 0) == Vec3(-1.0f + offset, 1.0f, 1.0f));
    }
}

// 찾기: 한 key가 두 스크립트에 태그를 가지면 도형이 둘이다. 같은 (key, 도형)을 두 번 결합해도
// 하나이고, 다시 결합하면(새 key) 다시 찾는다. 즉시 상수 근원 value·User 값을 바꾸면 다음 tick
// 도형이 바뀐다.
TEST(EnginePlumeDebugDrawPort_PersistentResolve) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    const DebugDrawPortRuntime runtime(allocator, 0);
    PlumeSystemInstance* instance = AddWorldEffect(fixture, fixture.data);
    REQUIRE(instance != nullptr);
    const goldens::PersistentCase& circle = PersistentCaseNamed("CircleValid");
    {
        PlumeCompiledSystemData compiled;
        AddCaseTags(compiled.systemSpawn, DrawKey, circle);
        AddCaseTags(compiled.systemUpdate, DrawKey, circle);
        DebugDrawHarness harness(runtime, instance, &compiled);
        REQUIRE(harness.initialized);
        REQUIRE(harness.BindPersistent(circle.function, names::CirclePersistentInputs, DrawKey));
        REQUIRE(harness.BindPersistent(circle.function, names::CirclePersistentInputs, DrawKey));
        CHECK(harness.State().shapeKeys.Size() == 1);
        CHECK(!harness.Tick());
        CHECK(!harness.PostTick());
        REQUIRE(harness.State().shapes.Size() == 2);
        CHECK(harness.State().shapes[0].script == 0);
        CHECK(harness.State().shapes[1].script == 1);
        CHECK(harness.Lines().Size() == 2 * circle.lineCount);
        // 새 key를 결합하면 다시 찾는다(그 key의 태그는 없어 도형은 그대로 둘).
        REQUIRE(harness.BindPersistent(circle.function, names::CirclePersistentInputs, OtherKey));
        CHECK(!harness.State().resolvedShapes);
        CHECK(!harness.Tick());
        CHECK(!harness.PostTick());
        CHECK(harness.State().resolvedShapes);
        CHECK(harness.State().shapes.Size() == 2);
    }

    // 즉시 상수 근원: value를 바꾸면 다음 tick 반지름이 바뀐다(원 첫 점 = 반지름 x).
    {
        PlumeCompiledSystemData compiled;
        PlumeLiveConstant constant(DebugDrawVmAllocator());
        constant.type = PlumeTypes::Float;
        const float radius = SphereRadius;
        REQUIRE((constant.name.TryAppend(LiveRadiusName) &&
                 constant.defaultValue.TryAppend(BytesOf(radius)) &&
                 constant.value.TryAppend(BytesOf(radius)) &&
                 compiled.liveConstants.TryPushBack(Move(constant))));
        AddTag(compiled.systemUpdate, DrawKey, "Radius", PlumeTypes::Float, {}, LiveRadiusName);
        DebugDrawHarness harness(runtime, instance, &compiled);
        REQUIRE(harness.initialized);
        DrawPersistent(harness, names::DrawCirclePersistent);
        REQUIRE(harness.Lines().Size() == 1);
        CHECK(StartOf(harness, 0).x == SphereRadius);
        const float changed = ChangedRadius;
        memcpy(compiled.liveConstants[0].value.Data(), &changed, sizeof(changed));
        CHECK(!harness.Tick());
        CHECK(!harness.PostTick());
        REQUIRE(harness.Lines().Size() == 1);
        CHECK(StartOf(harness, 0).x == ChangedRadius);
    }

    // User 근원: 인스턴스 User 값을 바꾸면 다음 tick이 바뀐 값이다.
    {
        REQUIRE(instance->Users().AddParameter(UserRadiusName, PlumeTypes::Float));
        REQUIRE(instance->Users().SetFloat(UserRadiusName, SphereRadius));
        PlumeCompiledSystemData compiled;
        AddTag(compiled.systemUpdate, DrawKey, "Radius", PlumeTypes::Float, {}, UserRadiusName);
        DebugDrawHarness harness(runtime, instance, &compiled);
        REQUIRE(harness.initialized);
        DrawPersistent(harness, names::DrawCirclePersistent);
        REQUIRE(harness.Lines().Size() == 1);
        CHECK(StartOf(harness, 0).x == SphereRadius);
        REQUIRE(instance->Users().SetFloat(UserRadiusName, ChangedRadius));
        CHECK(!harness.Tick());
        CHECK(!harness.PostTick());
        REQUIRE(harness.Lines().Size() == 1);
        CHECK(StartOf(harness, 0).x == ChangedRadius);
    }
}

// 할당 실패: 선 더하기는 그 선을 버리고, 도형 key 더하기는 결합 OutOfMemory이며, 찾기 실패는 그
// 초기화의 도형을 비운다. 경고는 초기화마다 한 번이다.
TEST(EnginePlumeDebugDrawPort_AllocationFailure) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    DebugDrawSwitchAllocator allocator(DebugDrawVmAllocator());
    const DebugDrawPortRuntime runtime(allocator, 0);
    PlumeSystemInstance* instance = AddWorldEffect(fixture, fixture.data);
    REQUIRE(instance != nullptr);
    const goldens::ImmediateCase& box = ImmediateCaseNamed("BoxDefault");
    {
        DebugDrawHarness harness(runtime, instance);
        REQUIRE(harness.initialized);
        CHECK(!harness.Tick());
        allocator.failing = true;
        REQUIRE(harness.RunCase(box));
        REQUIRE(harness.RunCase(box));
        CHECK(harness.Lines().IsEmpty());
        CHECK(logs.Count(OutOfMemoryWarning) == 1);
        auto bound =
            harness.BindPersistent(names::DrawBoxPersistent, names::BoxPersistentInputs, DrawKey);
        CHECK((!bound && bound.Error() == ErrorCode::OutOfMemory));
        CHECK(harness.State().shapeKeys.IsEmpty());
        allocator.failing = false;
        REQUIRE(harness.RunCase(box));
        CHECK(harness.Lines().Size() == BoxLines);
    }

    // 찾기 실패: 도형 key는 있지만 이름 만들기가 실패한다 → 도형 없음, 경고 한 줄(새 초기화).
    const goldens::PersistentCase& valid = PersistentCaseNamed("BoxValid");
    PlumeCompiledSystemData compiled;
    AddCaseTags(compiled.systemUpdate, DrawKey, valid);
    DebugDrawHarness harness(runtime, instance, &compiled);
    REQUIRE(harness.initialized);
    REQUIRE(harness.BindPersistent(valid.function, names::BoxPersistentInputs, DrawKey));
    CHECK(!harness.Tick());
    allocator.failing = true;
    CHECK(!harness.PostTick());
    allocator.failing = false;
    CHECK(harness.State().resolvedShapes);
    CHECK(harness.State().shapes.IsEmpty());
    CHECK(logs.Count(OutOfMemoryWarning) == 2);
    CHECK(!harness.Tick());
    CHECK(!harness.PostTick());
    CHECK(harness.Lines().IsEmpty());
    CHECK(logs.Count(OutOfMemoryWarning) == 2);
}

#endif

} // namespace engine_plume_debug_draw_port_tests_file
