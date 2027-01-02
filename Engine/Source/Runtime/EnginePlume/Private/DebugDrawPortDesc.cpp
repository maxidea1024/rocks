#include "DebugDrawPortDesc.h"

#include "DebugDrawPortInstanceData.h"
#include "DebugDrawPortNames.h"

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <EnginePlume/DebugDrawPort.generated.h>
#include <Plume/PlumeDataPort.generated.h>
#include <Plume/PlumeLibraryEnums.h>
#include <Plume/PlumePortArgument.h>
#include <Plume/PlumePortCallUpgrade.h>
#include <Plume/PlumePortClassFlags.h>
#include <Plume/PlumePortFunction.h>
#include <Plume/PlumePortFunctionFlags.h>
#include <Plume/PlumePortRuntimeFlags.h>
#include <Plume/PlumePortSpecifier.h>
#include <Plume/PlumePortTargets.h>

// DebugDrawPort
// 서술이다(Docs/Design/Plume/09-DataPorts/09.19-Pu8g2DebugDrawPort.ko.md 9.19.1·9.19.2절 — UE
// UNiagaraDataInterfaceDebugDraw::GetFunctionsInternal 차례·이름·기본값). UE 서명에는 설명이 없어
// 함수마다 영어 설명 한 줄을 둔다(입력 설명은 없다). 대상은 CPU다(GPU 결합은 PU9).
namespace rocks {

namespace {

namespace debug_names = debug_draw_port;

// 기본값 성분이다(UE SetValue — 9.19.2절 표).
constexpr float DefaultXAxis[] = {1.0f, 0.0f, 0.0f};
constexpr float DefaultYAxis[] = {0.0f, 1.0f, 0.0f};
constexpr float DefaultZAxis[] = {0.0f, 0.0f, 1.0f};
constexpr float DefaultZero3[] = {0.0f, 0.0f, 0.0f};
constexpr float DefaultOne3[] = {1.0f, 1.0f, 1.0f};
constexpr float DefaultTen2[] = {10.0f, 10.0f};
constexpr float DefaultFive2[] = {5.0f, 5.0f};
constexpr float DefaultTen3[] = {10.0f, 10.0f, 10.0f};
constexpr float DefaultTen[] = {10.0f};
constexpr float DefaultFive[] = {5.0f};
constexpr float DefaultZeroF[] = {0.0f};
constexpr float DefaultOneF[] = {1.0f};
constexpr float DefaultHundred[] = {100.0f};
constexpr float DefaultTwentyFive[] = {25.0f};
constexpr float DefaultIdentityQuat[] = {0.0f, 0.0f, 0.0f, 1.0f};
constexpr int32 DefaultOneI[] = {1};
constexpr int32 DefaultSix[] = {6};
constexpr int32 DefaultTwelve[] = {12};
constexpr int32 DefaultTrue[] = {1};
constexpr int32 DefaultFalse[] = {0};
constexpr int32 DefaultSpaceLocal[] = {2};
constexpr int32 DefaultSpaceSimulation[] = {0};
constexpr int32 DefaultAxisZ[] = {2};

constexpr PlumePortArgument DrawLineArgs[] = {
    {"Execute", "bool", {}, {}, DefaultTrue},
    {"Start Location", "vec3", {}, {}, {}},
    {"End Location", "vec3", {}, {}, {}},
    {"Color", "color", {}, {}, {}},
};

constexpr PlumePortArgument DrawRectangleArgs[] = {
    {"Execute", "bool", {}, {}, DefaultTrue},         {"Center", "vec3", {}, {}, {}},
    {"XAxis", "vec3", {}, DefaultXAxis, {}},          {"YAxis", "vec3", {}, DefaultYAxis, {}},
    {"Extents", "vec2", {}, DefaultTen2, {}},         {"NumXSegments", "int", {}, {}, DefaultOneI},
    {"NumYSegments", "int", {}, {}, DefaultOneI},     {"Color", "color", {}, {}, {}},
    {"UnboundedPlane", "bool", {}, {}, DefaultFalse},
};

constexpr PlumePortArgument DrawCircleArgs[] = {
    {"Execute", "bool", {}, {}, DefaultTrue}, {"Center", "vec3", {}, {}, {}},
    {"XAxis", "vec3", {}, DefaultXAxis, {}},  {"YAxis", "vec3", {}, DefaultYAxis, {}},
    {"Radius", "float", {}, DefaultTen, {}},  {"Num Segments", "int", {}, {}, DefaultSix},
    {"Color", "color", {}, {}, {}},
};

constexpr PlumePortArgument DrawBoxArgs[] = {
    {"Execute", "bool", {}, {}, DefaultTrue}, {"Center", "vec3", {}, {}, {}},
    {"Rotation", "quat", {}, {}, {}},         {"Extents", "vec3", {}, DefaultTen3, {}},
    {"Color", "color", {}, {}, {}},
};

constexpr PlumePortArgument DrawSphereArgs[] = {
    {"Execute", "bool", {}, {}, DefaultTrue}, {"Center", "vec3", {}, {}, {}},
    {"Radius", "float", {}, DefaultTen, {}},  {"Num Segments", "int", {}, {}, DefaultSix},
    {"Color", "color", {}, {}, {}},
};

constexpr PlumePortArgument DrawCylinderArgs[] = {
    {"Execute", "bool", {}, {}, DefaultTrue},
    {"Center", "vec3", {}, {}, {}},
    {"Axis", "vec3", {}, DefaultZAxis, {}},
    {"Height", "float", {}, DefaultTen, {}},
    {"Radius", "float", {}, DefaultTen, {}},
    {"NumHeightSegments", "int", {}, {}, DefaultOneI},
    {"NumRadiusSegments", "int", {}, {}, DefaultSix},
    {"Color", "color", {}, {}, {}},
};

constexpr PlumePortArgument DrawConeArgs[] = {
    {"Execute", "bool", {}, {}, DefaultTrue},
    {"Center", "vec3", {}, {}, {}},
    {"Axis", "vec3", {}, DefaultZAxis, {}},
    {"Height", "float", {}, DefaultTen, {}},
    {"RadiusTop", "float", {}, DefaultZeroF, {}},
    {"RadiusBottom", "float", {}, DefaultTen, {}},
    {"NumHeightSegments", "int", {}, {}, DefaultOneI},
    {"NumRadiusSegments", "int", {}, {}, DefaultSix},
    {"Color", "color", {}, {}, {}},
};

constexpr PlumePortArgument DrawTorusArgs[] = {
    {"Execute", "bool", {}, {}, DefaultTrue},
    {"Center", "vec3", {}, {}, {}},
    {"Axis", "vec3", {}, DefaultZAxis, {}},
    {"MajorRadius", "float", {}, DefaultHundred, {}},
    {"MinorRadius", "float", {}, DefaultTwentyFive, {}},
    {"MajorRadiusSegments", "int", {}, {}, DefaultTwelve},
    {"MinorRadiusSegments", "int", {}, {}, DefaultSix},
    {"Color", "color", {}, {}, {}},
};

constexpr PlumePortArgument DrawCoordinateSystemArgs[] = {
    {"Execute", "bool", {}, {}, DefaultTrue},
    {"Location", "vec3", {}, {}, {}},
    {"Rotation", "quat", {}, {}, {}},
    {"Scale", "float", {}, DefaultOneF, {}},
};

constexpr PlumePortArgument DrawGrid2DArgs[] = {
    {"Execute", "bool", {}, {}, DefaultTrue},
    {"Center", "vec3", {}, {}, {}},
    {"Rotation", "quat", {}, {}, {}},
    {"Extents", "vec2", {}, DefaultTen2, {}},
    {"NumCellsX", "int", {}, {}, DefaultOneI},
    {"NumCellsY", "int", {}, {}, DefaultOneI},
    {"Color", "color", {}, {}, {}},
};

constexpr PlumePortArgument DrawGrid3DArgs[] = {
    {"Execute", "bool", {}, {}, DefaultTrue},  {"Center", "vec3", {}, {}, {}},
    {"Rotation", "quat", {}, {}, {}},          {"Extents", "vec3", {}, DefaultTen3, {}},
    {"NumCellsX", "int", {}, {}, DefaultOneI}, {"NumCellsY", "int", {}, {}, DefaultOneI},
    {"NumCellsZ", "int", {}, {}, DefaultOneI}, {"Color", "color", {}, {}, {}},
};

constexpr PlumePortArgument DrawLinePersistentArgs[] = {
    {"StartLocation", "vec3", {}, {}, {}},
    {"StartLocationCoordinateSpace", PlumeCoordinateSpaceTypeName, {}, {}, DefaultSpaceLocal},
    {"EndLocation", "vec3", {}, {}, {}},
    {"EndLocationCoordinateSpace", PlumeCoordinateSpaceTypeName, {}, {}, DefaultSpaceLocal},
    {"Color", "color", {}, {}, {}},
};

constexpr PlumePortArgument DrawRectanglePersistentArgs[] = {
    {"Center", "vec3", {}, {}, {}},
    {"CenterCoordinateSpace", PlumeCoordinateSpaceTypeName, {}, {}, DefaultSpaceLocal},
    {"Offset", "vec3", {}, DefaultZero3, {}},
    {"OffsetCoordinateSpace", PlumeCoordinateSpaceTypeName, {}, {}, DefaultSpaceLocal},
    {"Extents", "vec2", {}, DefaultFive2, {}},
    {"HalfExtents", "bool", {}, {}, DefaultTrue},
    {"XAxis", "vec3", {}, DefaultXAxis, {}},
    {"YAxis", "vec3", {}, DefaultYAxis, {}},
    {"AxisVectorsCoordinateSpace", PlumeCoordinateSpaceTypeName, {}, {}, DefaultSpaceLocal},
    {"NumXSegments", "int", {}, {}, DefaultOneI},
    {"NumYSegments", "int", {}, {}, DefaultOneI},
    {"UnboundedPlane", "bool", {}, {}, DefaultFalse},
    {"Color", "color", {}, {}, {}},
};

constexpr PlumePortArgument DrawCirclePersistentArgs[] = {
    {"Center", "vec3", {}, {}, {}},
    {"CenterCoordinateSpace", PlumeCoordinateSpaceTypeName, {}, {}, DefaultSpaceLocal},
    {"Offset", "vec3", {}, DefaultZero3, {}},
    {"OffsetCoordinateSpace", PlumeCoordinateSpaceTypeName, {}, {}, DefaultSpaceLocal},
    {"Radius", "float", {}, DefaultTen, {}},
    {"XAxis", "vec3", {}, DefaultXAxis, {}},
    {"YAxis", "vec3", {}, DefaultYAxis, {}},
    {"AxisVectorsCoordinateSpace", PlumeCoordinateSpaceTypeName, {}, {}, DefaultSpaceLocal},
    {"NumSegments", "int", {}, {}, DefaultSix},
    {"Color", "color", {}, {}, {}},
};

constexpr PlumePortArgument DrawBoxPersistentArgs[] = {
    {"Center", "vec3", {}, {}, {}},
    {"CenterCoordinateSpace", PlumeCoordinateSpaceTypeName, {}, {}, DefaultSpaceLocal},
    {"Offset", "vec3", {}, DefaultZero3, {}},
    {"OffsetCoordinateSpace", PlumeCoordinateSpaceTypeName, {}, {}, DefaultSpaceLocal},
    {"Extents", "vec3", {}, DefaultTen3, {}},
    {"HalfExtents", "bool", {}, {}, DefaultTrue},
    {"RotationAxis", "vec3", {}, DefaultZAxis, {}},
    {"RotationNormalizedAngle", "float", {}, DefaultZeroF, {}},
    {"RotationCoordinateSpace", PlumeCoordinateSpaceTypeName, {}, {}, DefaultSpaceLocal},
    {"Color", "color", {}, {}, {}},
};

constexpr PlumePortArgument DrawSpherePersistentArgs[] = {
    {"Center", "vec3", {}, {}, {}},
    {"Center Coordinate Space", PlumeCoordinateSpaceTypeName, {}, {}, DefaultSpaceSimulation},
    {"Offset From Center", "vec3", {}, DefaultZero3, {}},
    {"Offset Coordinate Space", PlumeCoordinateSpaceTypeName, {}, {}, DefaultSpaceLocal},
    {"Radius", "float", {}, DefaultTen, {}},
    {"Radius Coordinate Space", PlumeCoordinateSpaceTypeName, {}, {}, DefaultSpaceLocal},
    {"Hemisphere X", "bool", {}, {}, DefaultTrue},
    {"Hemisphere Y", "bool", {}, {}, DefaultTrue},
    {"Hemisphere Z", "bool", {}, {}, DefaultTrue},
    {"Sphere Orientation Axis", "vec3", {}, DefaultZAxis, {}},
    {"RotationCoordinateSpace", PlumeCoordinateSpaceTypeName, {}, {}, DefaultSpaceLocal},
    {"Additional Rotation", "quat", {}, DefaultIdentityQuat, {}},
    {"NonUniform Scale", "vec3", {}, DefaultOne3, {}},
    {"Num Segments", "int", {}, {}, DefaultTwelve},
    {"Color", "color", {}, {}, {}},
};

constexpr PlumePortArgument DrawCylinderPersistentArgs[] = {
    {"Center", "vec3", {}, {}, {}},
    {"CenterCoordinateSpace", PlumeCoordinateSpaceTypeName, {}, {}, DefaultSpaceLocal},
    {"Offset", "vec3", {}, DefaultZero3, {}},
    {"OffsetCoordinateSpace", PlumeCoordinateSpaceTypeName, {}, {}, DefaultSpaceLocal},
    {"Radius", "float", {}, DefaultFive, {}},
    {"Height", "float", {}, DefaultTen, {}},
    {"IsHalfHeight", "bool", {}, {}, DefaultFalse},
    {"Hemisphere X", "bool", {}, {}, DefaultTrue},
    {"Hemisphere Y", "bool", {}, {}, DefaultTrue},
    {"Orientation Axis", PlumeOrientationAxisTypeName, {}, {}, DefaultAxisZ},
    {"OrientationAxisCoordinateSpace", PlumeCoordinateSpaceTypeName, {}, {}, DefaultSpaceLocal},
    {"NonUniform Scale", "vec3", {}, DefaultOne3, {}},
    {"Num Radius Segments", "int", {}, {}, DefaultTwelve},
    {"Num Height Segments", "int", {}, {}, DefaultOneI},
    {"Color", "color", {}, {}, {}},
};

constexpr PlumePortArgument DrawConePersistentArgs[] = {
    {"Center", "vec3", {}, {}, {}},
    {"CenterCoordinateSpace", PlumeCoordinateSpaceTypeName, {}, {}, DefaultSpaceLocal},
    {"Offset", "vec3", {}, DefaultZero3, {}},
    {"OffsetCoordinateSpace", PlumeCoordinateSpaceTypeName, {}, {}, DefaultSpaceLocal},
    {"Angle", "float", {}, DefaultTen, {}},
    {"Length", "float", {}, DefaultTen, {}},
    {"Orientation Axis", "vec3", {}, DefaultZAxis, {}},
    {"OrientationAxisCoordinateSpace", PlumeCoordinateSpaceTypeName, {}, {}, DefaultSpaceLocal},
    {"NonUniform Scale", "vec3", {}, DefaultOne3, {}},
    {"Num Radius Segments", "int", {}, {}, DefaultTwelve},
    {"Num Height Segments", "int", {}, {}, DefaultOneI},
    {"Color", "color", {}, {}, {}},
};

constexpr PlumePortArgument DrawTorusPersistentArgs[] = {
    {"Center", "vec3", {}, {}, {}},
    {"CenterCoordinateSpace", PlumeCoordinateSpaceTypeName, {}, {}, DefaultSpaceLocal},
    {"Offset", "vec3", {}, DefaultZero3, {}},
    {"OffsetCoordinateSpace", PlumeCoordinateSpaceTypeName, {}, {}, DefaultSpaceLocal},
    {"MajorRadius", "float", {}, DefaultHundred, {}},
    {"MinorRadius", "float", {}, DefaultTwentyFive, {}},
    {"Orientation Axis", "vec3", {}, DefaultZAxis, {}},
    {"OrientationAxisCoordinateSpace", PlumeCoordinateSpaceTypeName, {}, {}, DefaultSpaceLocal},
    {"NonUniform Scale", "vec3", {}, DefaultOne3, {}},
    {"MajorRadiusSegments", "int", {}, {}, DefaultTwelve},
    {"MinorRadiusSegments", "int", {}, {}, DefaultSix},
    {"Color", "color", {}, {}, {}},
};

constexpr PlumePortArgument DrawCoordinateSystemPersistentArgs[] = {
    {"Center", "vec3", {}, {}, {}},
    {"CenterCoordinateSpace", PlumeCoordinateSpaceTypeName, {}, {}, DefaultSpaceLocal},
    {"Offset", "vec3", {}, DefaultZero3, {}},
    {"OffsetCoordinateSpace", PlumeCoordinateSpaceTypeName, {}, {}, DefaultSpaceLocal},
    {"Rotation", "quat", {}, {}, {}},
    {"RotationCoordinateSpace", PlumeCoordinateSpaceTypeName, {}, {}, DefaultSpaceLocal},
    {"Scale", "float", {}, DefaultOneF, {}},
};

constexpr PlumePortArgument DrawGrid2DPersistentArgs[] = {
    {"Center", "vec3", {}, {}, {}},
    {"CenterCoordinateSpace", PlumeCoordinateSpaceTypeName, {}, {}, DefaultSpaceLocal},
    {"Offset", "vec3", {}, DefaultZero3, {}},
    {"OffsetCoordinateSpace", PlumeCoordinateSpaceTypeName, {}, {}, DefaultSpaceLocal},
    {"Rotation", "quat", {}, {}, {}},
    {"RotationCoordinateSpace", PlumeCoordinateSpaceTypeName, {}, {}, DefaultSpaceLocal},
    {"Extents", "vec2", {}, DefaultTen2, {}},
    {"NumCellsX", "int", {}, {}, DefaultOneI},
    {"NumCellsY", "int", {}, {}, DefaultOneI},
    {"Color", "color", {}, {}, {}},
};

constexpr PlumePortArgument DrawGrid3DPersistentArgs[] = {
    {"Center", "vec3", {}, {}, {}},
    {"CenterCoordinateSpace", PlumeCoordinateSpaceTypeName, {}, {}, DefaultSpaceLocal},
    {"Offset", "vec3", {}, DefaultZero3, {}},
    {"OffsetCoordinateSpace", PlumeCoordinateSpaceTypeName, {}, {}, DefaultSpaceLocal},
    {"Rotation", "quat", {}, {}, {}},
    {"RotationCoordinateSpace", PlumeCoordinateSpaceTypeName, {}, {}, DefaultSpaceLocal},
    {"Extents", "vec3", {}, DefaultTen3, {}},
    {"NumCellsX", "int", {}, {}, DefaultOneI},
    {"NumCellsY", "int", {}, {}, DefaultOneI},
    {"NumCellsZ", "int", {}, {}, DefaultOneI},
    {"Color", "color", {}, {}, {}},
};

// 지속 함수의 서명 specifier다(UE FunctionSpecifiers.Add("Identifier") — 값 None).
constexpr PlumePortSpecifier DebugDrawPersistentSpecifiers[] = {
    {debug_names::IdentifierSpecifier, ""},
};

// 공통 flag는 UE 기본 서명(member·RequiresExecPin·Experimental)이다. 즉시 함수는 선 배열에 쓰므로
// RequiresSerial을 더한다(PUD332).
constexpr PlumePortFunctionFlags DebugDrawCommonFlags = PlumePortFunctionFlags::Member |
                                                        PlumePortFunctionFlags::RequiresExecPin |
                                                        PlumePortFunctionFlags::Experimental;

constexpr PlumePortFunction ImmediateFunction(StringView name, Span<const PlumePortArgument> inputs,
                                              PlumePortText description) noexcept {
    return PlumePortFunction{.name = name,
                             .inputs = inputs,
                             .outputs = {},
                             .specifiers = {},
                             .description = description,
                             .experimentalMessage = {},
                             .version = debug_names::FunctionVersion,
                             .targets = PlumePortTargets::Cpu,
                             .roles = 0,
                             .flags = DebugDrawCommonFlags | PlumePortFunctionFlags::RequiresSerial,
                             .variadicTypes = {}};
}

// 지속 함수는 VM에서 아무것도 하지 않으므로 RequiresSerial이 없다. 컴파일 태그를 만든다(PUO19).
constexpr PlumePortFunction PersistentFunction(StringView name,
                                               Span<const PlumePortArgument> inputs,
                                               PlumePortText description) noexcept {
    return PlumePortFunction{.name = name,
                             .inputs = inputs,
                             .outputs = {},
                             .specifiers = DebugDrawPersistentSpecifiers,
                             .description = description,
                             .experimentalMessage = {},
                             .version = debug_names::FunctionVersion,
                             .targets = PlumePortTargets::Cpu,
                             .roles = 0,
                             .flags =
                                 DebugDrawCommonFlags | PlumePortFunctionFlags::CompileTagGenerator,
                             .variadicTypes = {}};
}

constexpr PlumePortFunction DebugDrawPortFunctions[] = {
    ImmediateFunction(debug_names::DrawLine, DrawLineArgs,
                      {"Plume.DebugDrawPort.DrawLine",
                       "Draws a line between two points every tick the row executes."}),
    ImmediateFunction(
        debug_names::DrawRectangle, DrawRectangleArgs,
        {"Plume.DebugDrawPort.DrawRectangle",
         "Draws a rectangle, optionally divided into segments, every tick the row executes."}),
    ImmediateFunction(debug_names::DrawCircle, DrawCircleArgs,
                      {"Plume.DebugDrawPort.DrawCircle",
                       "Draws a circle in the plane of two axes every tick the row executes."}),
    ImmediateFunction(
        debug_names::DrawBox, DrawBoxArgs,
        {"Plume.DebugDrawPort.DrawBox", "Draws a rotated box every tick the row executes."}),
    ImmediateFunction(
        debug_names::DrawSphere, DrawSphereArgs,
        {"Plume.DebugDrawPort.DrawSphere", "Draws a wire sphere every tick the row executes."}),
    ImmediateFunction(debug_names::DrawCylinder, DrawCylinderArgs,
                      {"Plume.DebugDrawPort.DrawCylinder",
                       "Draws a cylinder along an axis every tick the row executes."}),
    ImmediateFunction(debug_names::DrawCone, DrawConeArgs,
                      {"Plume.DebugDrawPort.DrawCone",
                       "Draws a cone along an axis every tick the row executes."}),
    ImmediateFunction(debug_names::DrawTorus, DrawTorusArgs,
                      {"Plume.DebugDrawPort.DrawTorus",
                       "Draws a torus around an axis every tick the row executes."}),
    ImmediateFunction(
        debug_names::DrawCoordinateSystem, DrawCoordinateSystemArgs,
        {"Plume.DebugDrawPort.DrawCoordinateSystem",
         "Draws the red, green and blue axes of a rotation every tick the row executes."}),
    ImmediateFunction(debug_names::DrawGrid2D, DrawGrid2DArgs,
                      {"Plume.DebugDrawPort.DrawGrid2D",
                       "Draws a flat grid of cells every tick the row executes."}),
    ImmediateFunction(debug_names::DrawGrid3D, DrawGrid3DArgs,
                      {"Plume.DebugDrawPort.DrawGrid3D",
                       "Draws a three-dimensional grid of cells every tick the row executes."}),
    PersistentFunction(debug_names::DrawLinePersistent, DrawLinePersistentArgs,
                       {"Plume.DebugDrawPort.DrawLinePersistent",
                        "Draws a line between two points every tick from the compiled values of "
                        "its inputs; the Identifier names the shape."}),
    PersistentFunction(debug_names::DrawRectanglePersistent, DrawRectanglePersistentArgs,
                       {"Plume.DebugDrawPort.DrawRectanglePersistent",
                        "Draws a rectangle, optionally divided into segments, every tick from the "
                        "compiled values of its inputs; the Identifier names the shape."}),
    PersistentFunction(debug_names::DrawCirclePersistent, DrawCirclePersistentArgs,
                       {"Plume.DebugDrawPort.DrawCirclePersistent",
                        "Draws a circle in the plane of two axes every tick from the compiled "
                        "values of its inputs; the Identifier names the shape."}),
    PersistentFunction(debug_names::DrawBoxPersistent, DrawBoxPersistentArgs,
                       {"Plume.DebugDrawPort.DrawBoxPersistent",
                        "Draws a rotated box every tick from the compiled values of its inputs; "
                        "the Identifier names the shape."}),
    PersistentFunction(debug_names::DrawSpherePersistent, DrawSpherePersistentArgs,
                       {"Plume.DebugDrawPort.DrawSpherePersistent",
                        "Draws a wire sphere every tick from the compiled values of its inputs; "
                        "the Identifier names the shape."}),
    PersistentFunction(debug_names::DrawCylinderPersistent, DrawCylinderPersistentArgs,
                       {"Plume.DebugDrawPort.DrawCylinderPersistent",
                        "Draws a cylinder along an axis every tick from the compiled values of its "
                        "inputs; the Identifier names the shape."}),
    PersistentFunction(debug_names::DrawConePersistent, DrawConePersistentArgs,
                       {"Plume.DebugDrawPort.DrawConePersistent",
                        "Draws a cone along an axis every tick from the compiled values of its "
                        "inputs; the Identifier names the shape."}),
    PersistentFunction(debug_names::DrawTorusPersistent, DrawTorusPersistentArgs,
                       {"Plume.DebugDrawPort.DrawTorusPersistent",
                        "Draws a torus around an axis every tick from the compiled values of its "
                        "inputs; the Identifier names the shape."}),
    PersistentFunction(debug_names::DrawCoordinateSystemPersistent,
                       DrawCoordinateSystemPersistentArgs,
                       {"Plume.DebugDrawPort.DrawCoordinateSystemPersistent",
                        "Draws the red, green and blue axes of a rotation every tick from the "
                        "compiled values of its inputs; the Identifier names the shape."}),
    PersistentFunction(debug_names::DrawGrid2DPersistent, DrawGrid2DPersistentArgs,
                       {"Plume.DebugDrawPort.DrawGrid2DPersistent",
                        "Draws a flat grid of cells every tick from the compiled values of its "
                        "inputs; the Identifier names the shape."}),
    PersistentFunction(debug_names::DrawGrid3DPersistent, DrawGrid3DPersistentArgs,
                       {"Plume.DebugDrawPort.DrawGrid3DPersistent",
                        "Draws a three-dimensional grid of cells every tick from the compiled "
                        "values of its inputs; the Identifier names the shape."}),
};

// UE UpgradeFunctionCall(2707–2735): 판이 6보다 낮은 22개 이름은 참이다. 핀은 새 서술로 다시 맞추고
// 기존 간선·값은 이름이 같은 핀에 남는다(값·간선 있는 옛 핀은 고아 핀 — 9.19.2절). 이름은 바꾸지
// 않는다.
Result<bool> UpgradeDebugDrawCall(StringView function, uint32 from,
                                  PlumePortCallUpgrade& edit) noexcept {
    (void)edit;
    if (from >= debug_names::FunctionVersion) {
        return Result<bool>::Success(false);
    }

    for (const PlumePortFunction& known : DebugDrawPortFunctions) {
        if (known.name == function) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

// 앞 tick은 선 비움·상한(UE PerInstanceTick), 뒤 tick은 지속 도형·넘기기(UE
// PerInstanceTickPostSimulate)다. User 포트 값만 바뀌면 그 근원만 다시 만든다(9.13.5절).
constexpr PlumePortClassDesc DebugDrawDesc{
    .objectType = TypeIdOf<DebugDrawPort>(),
    .memberPinName = debug_names::MemberPin,
    .functions = DebugDrawPortFunctions,
    .targets = PlumePortTargets::Cpu,
    .upgrade = &UpgradeDebugDrawCall,
    .instanceDataSize = static_cast<uint32>(sizeof(DebugDrawPortInstanceData)),
    .runtime = PlumePortRuntimeFlags::PreTick | PlumePortRuntimeFlags::PostTick |
               PlumePortRuntimeFlags::RefreshInPlace,
    .classFlags = PlumePortClassFlags::None,
    .issueKinds = {},
    .collectIssues = nullptr};

} // namespace

const PlumePortClassDesc& DebugDrawPortDesc() noexcept {
    return DebugDrawDesc;
}

} // namespace rocks
