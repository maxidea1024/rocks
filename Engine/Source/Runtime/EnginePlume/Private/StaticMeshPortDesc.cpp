#include "StaticMeshPortDesc.h"

#include "MeshPortIssueCollect.h"
#include "StaticMeshPortInstanceData.h"
#include "StaticMeshPortNames.h"

#include <Base/Compiler.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <EnginePlume/StaticMeshPort.generated.h>
#include <Plume/PlumePortArgument.h>
#include <Plume/PlumePortCallUpgrade.h>
#include <Plume/PlumePortClassFlags.h>
#include <Plume/PlumePortFunction.h>
#include <Plume/PlumePortFunctionFlags.h>
#include <Plume/PlumePortRoles.h>
#include <Plume/PlumePortRuntimeFlags.h>
#include <Plume/PlumePortTargets.h>

// StaticMeshPort 서술이다(Docs/Design/Plume/09-DataPorts/09.20-Pu8g3StaticMeshPort.ko.md 9.20.3절 —
// UE GetFunctionsInternal 1940–2503 차례 — UV 찾기 셋은 SetInstanceIndex 뒤, 거리장 질의는 PU9가
// 더한다). UE에 설명이 없는 함수는 영어 한 줄이다. 대상은 모두 CPU다(GPU 함수는 PU9).
namespace rocks {

namespace {

namespace names = static_mesh_port;

// UE 서명 기본값 FVector3f(1.0f / 3.0f)다.
constexpr float ThirdBary[] = {1.0f / 3.0f, 1.0f / 3.0f, 1.0f / 3.0f};

constexpr PlumePortArgument VertexInArgs[] = {
    {"Vertex", "int", {}, {}, {}},
};

constexpr PlumePortArgument RandInArgs[] = {
    {"RandomInfo", "PlumeRandInfo", {}, {}, {}},
};

constexpr PlumePortArgument ValidOutArgs[] = {
    {"Valid", "bool", {}, {}, {}},
};

constexpr PlumePortArgument VertexOutArgs[] = {
    {"Vertex", "int", {}, {}, {}},
};

constexpr PlumePortArgument CountOutArgs[] = {
    {"Count", "int", {}, {}, {}},
};

constexpr PlumePortArgument SurfaceLocalOutArgs[] = {
    {"Position", "position", {}, {}, {}},
    {"Velocity",
     "vec3",
     {"Plume.StaticMeshPort.LocalVelocity",
      "Local space velocity is always zero as the mesh does not have any local deformation."},
     {},
     {}},
    {"Normal", "vec3", {}, {}, {}},
    {"Bitangent", "vec3", {}, {}, {}},
    {"Tangent", "vec3", {}, {}, {}},
};

constexpr PlumePortArgument SurfaceOutArgs[] = {
    {"Position", "position", {}, {}, {}}, {"Velocity", "vec3", {}, {}, {}},
    {"Normal", "vec3", {}, {}, {}},       {"Bitangent", "vec3", {}, {}, {}},
    {"Tangent", "vec3", {}, {}, {}},
};

constexpr PlumePortArgument VertexInterpInArgs[] = {
    {"Vertex", "int", {}, {}, {}},
    {"Interp", "float", {}, {}, {}},
};

constexpr PlumePortArgument ColorOutArgs[] = {
    {"Color", "color", {}, {}, {}},
};

constexpr PlumePortArgument VertexUvInArgs[] = {
    {"Vertex", "int", {}, {}, {}},
    {"UV Set", "int", {}, {}, {}},
};

constexpr PlumePortArgument UvOutArgs[] = {
    {"UV", "vec2", {}, {}, {}},
};

constexpr PlumePortArgument TriangleInArgs[] = {
    {"Triangle", "int", {}, {}, {}},
};

constexpr PlumePortArgument IndexInArgs[] = {
    {"Index", "int", {}, {}, {}},
};

constexpr PlumePortArgument TriangleSampleOutArgs[] = {
    {"Triangle", "int", {}, {}, {}},
    {"BaryCoord", "vec3", {}, {}, {}},
};

constexpr PlumePortArgument TriangleOutArgs[] = {
    {"Triangle", "int", {}, {}, {}},
};

constexpr PlumePortArgument TriangleBaryInArgs[] = {
    {"Triangle", "int", {}, {}, {}},
    {"BaryCoord", "vec3", {}, ThirdBary, {}},
};

constexpr PlumePortArgument TriangleBaryInterpInArgs[] = {
    {"Triangle", "int", {}, {}, {}},
    {"BaryCoord", "vec3", {}, ThirdBary, {}},
    {"Interp", "float", {}, {}, {}},
};

constexpr PlumePortArgument TriangleBaryUvInArgs[] = {
    {"Triangle", "int", {}, {}, {}},
    {"BaryCoord", "vec3", {}, ThirdBary, {}},
    {"UV Set", "int", {}, {}, {}},
};

constexpr PlumePortArgument IndicesOutArgs[] = {
    {"Index0", "int", {}, {}, {}},
    {"Index1", "int", {}, {}, {}},
    {"Index2", "int", {}, {}, {}},
};

constexpr PlumePortArgument NumOutArgs[] = {
    {"Num", "int", {}, {}, {}},
};

constexpr PlumePortArgument IndexOutArgs[] = {
    {"Index", "int", {}, {}, {}},
};

constexpr PlumePortArgument SocketLocalOutArgs[] = {
    {"Position", "position", {}, {}, {}},
    {"Rotation", "quat", {}, {}, {}},
    {"Scale", "vec3", {}, {}, {}},
    {"Velocity",
     "vec3",
     {"Plume.StaticMeshPort.LocalVelocity",
      "Local space velocity is always zero as the mesh does not have any local deformation."},
     {},
     {}},
};

constexpr PlumePortArgument SocketOutArgs[] = {
    {"Position", "position", {}, {}, {}},
    {"Rotation", "quat", {}, {}, {}},
    {"Scale", "vec3", {}, {}, {}},
    {"Velocity", "vec3", {}, {}, {}},
};

constexpr PlumePortArgument IndexInterpInArgs[] = {
    {"Index", "int", {}, {}, {}},
    {"Interp", "float", {}, {}, {}},
};

constexpr PlumePortArgument SocketIndexOutArgs[] = {
    {"SocketIndex", "int", {}, {}, {}},
};

constexpr PlumePortArgument SectionInArgs[] = {
    {"Section", "int", {}, {}, {}},
};

constexpr PlumePortArgument RandSectionInArgs[] = {
    {"RandomInfo", "PlumeRandInfo", {}, {}, {}},
    {"Section", "int", {}, {}, {}},
};

constexpr PlumePortArgument SectionIndexInArgs[] = {
    {"Section", "int", {}, {}, {}},
    {"Index", "int", {}, {}, {}},
};

constexpr PlumePortArgument SectionOutArgs[] = {
    {"Section", "int", {}, {}, {}},
};

constexpr PlumePortArgument LocalBoundsOutArgs[] = {
    {"Center",
     "vec3",
     {"Plume.StaticMeshPort.LocalBoundsCenter",
      "Center of the mesh vertices bounding box, i.e. ((max - min) * 0.5) + min"},
     {},
     {}},
    {"ExtentsMin",
     "vec3",
     {"Plume.StaticMeshPort.LocalBoundsMin", "Min of the mesh vertices."},
     {},
     {}},
    {"ExtentsMax",
     "vec3",
     {"Plume.StaticMeshPort.LocalBoundsMax", "Max of the mesh vertices."},
     {},
     {}},
    {"Extents",
     "vec3",
     {"Plume.StaticMeshPort.LocalBoundsExtents",
      "Extents of the mesh vertices bounding box, i.e. max - min"},
     {},
     {}},
    {"Half Extents",
     "vec3",
     {"Plume.StaticMeshPort.LocalBoundsHalfExtents",
      "Extents * 0.5f of the mesh vertices bounding box, i.e. (max - min) * 0.5"},
     {},
     {}},
};

constexpr PlumePortArgument MeshBoundsOutArgs[] = {
    {"Center", "position", {}, {}, {}},
    {"ExtentsMin", "vec3", {}, {}, {}},
    {"ExtentsMax", "vec3", {}, {}, {}},
    {"Extents", "vec3", {}, {}, {}},
    {"Half Extents", "vec3", {}, {}, {}},
    {"OwnerToMeshVector",
     "vec3",
     {"Plume.StaticMeshPort.OwnerToMeshVector",
      "Offset vector to the Source Mesh Component from the Plume instances location."},
     {},
     {}},
};

constexpr PlumePortArgument MatrixOutArgs[] = {
    {"Matrix", "matrix", {}, {}, {}},
};

constexpr PlumePortArgument VelocityOutArgs[] = {
    {"Velocity", "vec3", {}, {}, {}},
};

constexpr PlumePortArgument CoordInArgs[] = {
    {"Coord", "PlumeMeshTriCoordinate", {}, {}, {}},
};

constexpr PlumePortArgument CoordUvInArgs[] = {
    {"Coord", "PlumeMeshTriCoordinate", {}, {}, {}},
    {"UV Set", "int", {}, {}, {}},
};

constexpr PlumePortArgument CoordOutArgs[] = {
    {"Coord", "PlumeMeshTriCoordinate", {}, {}, {}},
};

constexpr PlumePortArgument PositionVec3OutArgs[] = {
    {"Position", "vec3", {}, {}, {}},
};

constexpr PlumePortArgument PositionVelocityOutArgs[] = {
    {"Position", "vec3", {}, {}, {}},
    {"Velocity", "vec3", {}, {}, {}},
};

constexpr PlumePortArgument TangentsOutArgs[] = {
    {"Tangent", "vec3", {}, {}, {}},
    {"Binormal", "vec3", {}, {}, {}},
    {"Normal", "vec3", {}, {}, {}},
};

constexpr PlumePortArgument NormalOutArgs[] = {
    {"Normal", "vec3", {}, {}, {}},
};

// UE 서명 기본값: Enabled 참(bool 저장 값 1), Tolerance KINDA_SMALL_NUMBER(1e−4).
constexpr int32 EnabledDefault[] = {1};
constexpr float UvToleranceDefault[] = {1.0e-4f};

constexpr PlumePortArgument UvAtInArgs[] = {
    {"Enabled", "bool", {}, {}, EnabledDefault},
    {"UV", "vec2", {}, {}, {}},
    {"Tolerance", "float", {}, UvToleranceDefault, {}},
};

constexpr PlumePortArgument UvInAabbInArgs[] = {
    {"Enabled", "bool", {}, {}, EnabledDefault},
    {"UvMin", "vec2", {}, {}, {}},
    {"UvMax", "vec2", {}, {}, {}},
};

constexpr PlumePortArgument UvLookupOutArgs[] = {
    {"Triangle", "int", {}, {}, {}},
    {"BaryCoord", "vec3", {}, {}, {}},
    {"IsValid", "bool", {}, {}, {}},
};

constexpr PlumePortArgument UvSetInArgs[] = {
    {"UvSet", "int", {}, {}, {}},
};

// UE ENiagaraScriptUsageMask::System(BuildUvMapping — 시스템 단계만)이다.
constexpr uint32 SystemRoles = PlumePortRoleBit(PlumeScriptRole::SystemSpawn) |
                               PlumePortRoleBit(PlumeScriptRole::SystemUpdate);

constexpr PlumePortFunction
StaticMeshFunction(StringView name, Span<const PlumePortArgument> inputs,
                   Span<const PlumePortArgument> outputs, PlumePortText description,
                   PlumePortFunctionFlags flags, uint32 roles = 0) noexcept {
    return PlumePortFunction{.name = name,
                             .inputs = inputs,
                             .outputs = outputs,
                             .specifiers = {},
                             .description = description,
                             .experimentalMessage = {},
                             .version = names::FunctionVersion,
                             .targets = PlumePortTargets::Cpu,
                             .roles = roles,
                             .flags = flags,
                             .variadicTypes = {}};
}

constexpr PlumePortFunction StaticMeshPortFunctions[] = {
    StaticMeshFunction(names::IsValidVertex, VertexInArgs, ValidOutArgs,
                       {"Plume.StaticMeshPort.IsValidVertex",
                        "Returns true if the vertex index is valid for the mesh LOD."},
                       PlumePortFunctionFlags::Member),
    StaticMeshFunction(
        names::RandomVertex, RandInArgs, VertexOutArgs,
        {"Plume.StaticMeshPort.RandomVertex", "Returns a random vertex index from the mesh LOD."},
        PlumePortFunctionFlags::Member | PlumePortFunctionFlags::UsesRandomCounter),
    StaticMeshFunction(
        names::GetVertexCount, {}, CountOutArgs,
        {"Plume.StaticMeshPort.GetVertexCount", "Returns the number of vertices in the mesh LOD."},
        PlumePortFunctionFlags::Member),
    StaticMeshFunction(names::GetVertex, VertexInArgs, SurfaceLocalOutArgs,
                       {"Plume.StaticMeshPort.GetVertex",
                        "Returns the vertex position and tangent basis in local space."},
                       PlumePortFunctionFlags::Member),
    StaticMeshFunction(names::GetVertexWS, VertexInArgs, SurfaceOutArgs,
                       {"Plume.StaticMeshPort.GetVertexWS",
                        "Returns the vertex position, velocity and tangent basis in world space."},
                       PlumePortFunctionFlags::Member),
    StaticMeshFunction(names::GetVertexWSInterpolated, VertexInterpInArgs, SurfaceOutArgs,
                       {"Plume.StaticMeshPort.GetVertexWSInterpolated",
                        "Returns the vertex position, velocity and tangent basis in world space, "
                        "interpolated between the previous and current frame transforms."},
                       PlumePortFunctionFlags::Member),
    StaticMeshFunction(names::GetVertexColor, VertexInArgs, ColorOutArgs,
                       {"Plume.StaticMeshPort.GetVertexColor",
                        "Returns the vertex color, or white when the mesh has no vertex colors."},
                       PlumePortFunctionFlags::Member),
    StaticMeshFunction(names::GetVertexUV, VertexUvInArgs, UvOutArgs,
                       {"Plume.StaticMeshPort.GetVertexUV",
                        "Returns the vertex texture coordinate of the UV set."},
                       PlumePortFunctionFlags::Member),
    StaticMeshFunction(names::IsValidTriangle, TriangleInArgs, ValidOutArgs,
                       {"Plume.StaticMeshPort.IsValidTriangle",
                        "Returns true if the triangle index is valid for the mesh LOD."},
                       PlumePortFunctionFlags::Member),
    StaticMeshFunction(names::RandomTriangle, RandInArgs, TriangleSampleOutArgs,
                       {"Plume.StaticMeshPort.RandomTriangle",
                        "Returns a random triangle and barycentric coordinate, area weighted when "
                        "the mesh supports uniformly distributed sampling."},
                       PlumePortFunctionFlags::Member | PlumePortFunctionFlags::UsesRandomCounter),
    StaticMeshFunction(names::GetTriangleCount, {}, CountOutArgs,
                       {"Plume.StaticMeshPort.GetTriangleCount",
                        "Returns the number of triangles in the mesh LOD."},
                       PlumePortFunctionFlags::Member),
    StaticMeshFunction(
        names::IsValidFilteredTriangle, IndexInArgs, ValidOutArgs,
        {"Plume.StaticMeshPort.IsValidFilteredTriangle",
         "Returns true if the index is valid for the triangles of the filtered sections."},
        PlumePortFunctionFlags::Member),
    StaticMeshFunction(
        names::RandomFilteredTriangle, RandInArgs, TriangleSampleOutArgs,
        {"Plume.StaticMeshPort.RandomFilteredTriangle",
         "Returns a random triangle and barycentric coordinate from the filtered sections."},
        PlumePortFunctionFlags::Member | PlumePortFunctionFlags::UsesRandomCounter),
    StaticMeshFunction(names::GetFilteredTriangleCount, {}, CountOutArgs,
                       {"Plume.StaticMeshPort.GetFilteredTriangleCount",
                        "Returns the number of triangles in the filtered sections."},
                       PlumePortFunctionFlags::Member),
    StaticMeshFunction(names::GetFilteredTriangleAt, IndexInArgs, TriangleOutArgs,
                       {"Plume.StaticMeshPort.GetFilteredTriangleAt",
                        "Returns the triangle at the index within the filtered sections."},
                       PlumePortFunctionFlags::Member),
    StaticMeshFunction(
        names::IsValidUnfilteredTriangle, IndexInArgs, ValidOutArgs,
        {"Plume.StaticMeshPort.IsValidUnfilteredTriangle",
         "Returns true if the index is valid for the triangles of the unfiltered sections."},
        PlumePortFunctionFlags::Member),
    StaticMeshFunction(
        names::RandomUnfilteredTriangle, RandInArgs, TriangleSampleOutArgs,
        {"Plume.StaticMeshPort.RandomUnfilteredTriangle",
         "Returns a random triangle and barycentric coordinate from the unfiltered sections."},
        PlumePortFunctionFlags::Member | PlumePortFunctionFlags::UsesRandomCounter),
    StaticMeshFunction(names::GetUnfilteredTriangleCount, {}, CountOutArgs,
                       {"Plume.StaticMeshPort.GetUnfilteredTriangleCount",
                        "Returns the number of triangles in the unfiltered sections."},
                       PlumePortFunctionFlags::Member),
    StaticMeshFunction(names::GetUnfilteredTriangleAt, IndexInArgs, TriangleOutArgs,
                       {"Plume.StaticMeshPort.GetUnfilteredTriangleAt",
                        "Returns the triangle at the index within the unfiltered sections."},
                       PlumePortFunctionFlags::Member),
    StaticMeshFunction(names::GetTriangle, TriangleBaryInArgs, SurfaceLocalOutArgs,
                       {"Plume.StaticMeshPort.GetTriangle",
                        "Returns the position and tangent basis on the triangle in local space."},
                       PlumePortFunctionFlags::Member),
    StaticMeshFunction(
        names::GetTriangleWS, TriangleBaryInArgs, SurfaceOutArgs,
        {"Plume.StaticMeshPort.GetTriangleWS",
         "Returns the position, velocity and tangent basis on the triangle in world space."},
        PlumePortFunctionFlags::Member),
    StaticMeshFunction(names::GetTriangleWSInterpolated, TriangleBaryInterpInArgs, SurfaceOutArgs,
                       {"Plume.StaticMeshPort.GetTriangleWSInterpolated",
                        "Returns the position, velocity and tangent basis on the triangle in world "
                        "space, interpolated between the previous and current frame transforms."},
                       PlumePortFunctionFlags::Member),
    StaticMeshFunction(names::GetTriangleColor, TriangleBaryInArgs, ColorOutArgs,
                       {"Plume.StaticMeshPort.GetTriangleColor",
                        "Returns the interpolated vertex color on the triangle, or white when the "
                        "mesh has no vertex colors."},
                       PlumePortFunctionFlags::Member),
    StaticMeshFunction(
        names::GetTriangleUV, TriangleBaryUvInArgs, UvOutArgs,
        {"Plume.StaticMeshPort.GetTriangleUV",
         "Returns the interpolated texture coordinate of the UV set on the triangle."},
        PlumePortFunctionFlags::Member),
    StaticMeshFunction(names::GetTriangleIndices, TriangleInArgs, IndicesOutArgs,
                       {"Plume.StaticMeshPort.GetTriangleIndices",
                        "Returns the three vertex indices of the triangle."},
                       PlumePortFunctionFlags::Member),
    StaticMeshFunction(
        names::GetSocketCount, {}, NumOutArgs,
        {"Plume.StaticMeshPort.GetSocketCount", "Returns the number of sockets on the mesh."},
        PlumePortFunctionFlags::Member),
    StaticMeshFunction(
        names::GetFilteredSocketCount, {}, NumOutArgs,
        {"Plume.StaticMeshPort.GetFilteredSocketCount", "Returns the number of filtered sockets."},
        PlumePortFunctionFlags::Member),
    StaticMeshFunction(names::GetUnfilteredSocketCount, {}, NumOutArgs,
                       {"Plume.StaticMeshPort.GetUnfilteredSocketCount",
                        "Returns the number of unfiltered sockets."},
                       PlumePortFunctionFlags::Member),
    StaticMeshFunction(names::RandomSocket, RandInArgs, IndexOutArgs,
                       {"Plume.StaticMeshPort.RandomSocket",
                        "Returns a random socket index, or -1 when the mesh has no sockets."},
                       PlumePortFunctionFlags::Member | PlumePortFunctionFlags::UsesRandomCounter),
    StaticMeshFunction(names::RandomFilteredSocket, RandInArgs, IndexOutArgs,
                       {"Plume.StaticMeshPort.RandomFilteredSocket",
                        "Returns a random filtered socket index, or -1 when there are none."},
                       PlumePortFunctionFlags::Member | PlumePortFunctionFlags::UsesRandomCounter),
    StaticMeshFunction(names::RandomUnfilteredSocket, RandInArgs, IndexOutArgs,
                       {"Plume.StaticMeshPort.RandomUnfilteredSocket",
                        "Returns a random unfiltered socket index, or -1 when there are none."},
                       PlumePortFunctionFlags::Member | PlumePortFunctionFlags::UsesRandomCounter),
    StaticMeshFunction(
        names::GetSocketTransform, IndexInArgs, SocketLocalOutArgs,
        {"Plume.StaticMeshPort.GetSocketTransform", "Returns the socket transform in local space."},
        PlumePortFunctionFlags::Member),
    StaticMeshFunction(names::GetSocketTransformWS, IndexInArgs, SocketOutArgs,
                       {"Plume.StaticMeshPort.GetSocketTransformWS",
                        "Returns the socket transform and velocity in world space."},
                       PlumePortFunctionFlags::Member),
    StaticMeshFunction(names::GetSocketTransformWSInterpolated, IndexInterpInArgs, SocketOutArgs,
                       {"Plume.StaticMeshPort.GetSocketTransformWSInterpolated",
                        "Returns the socket transform and velocity in world space, interpolated "
                        "between the previous and current frame transforms."},
                       PlumePortFunctionFlags::Member),
    StaticMeshFunction(names::GetFilteredSocketTransform, IndexInArgs, SocketLocalOutArgs,
                       {"Plume.StaticMeshPort.GetFilteredSocketTransform",
                        "Returns the filtered socket transform in local space."},
                       PlumePortFunctionFlags::Member),
    StaticMeshFunction(names::GetFilteredSocketTransformWS, IndexInArgs, SocketOutArgs,
                       {"Plume.StaticMeshPort.GetFilteredSocketTransformWS",
                        "Returns the filtered socket transform and velocity in world space."},
                       PlumePortFunctionFlags::Member),
    StaticMeshFunction(names::GetFilteredSocketTransformWSInterpolated, IndexInterpInArgs,
                       SocketOutArgs,
                       {"Plume.StaticMeshPort.GetFilteredSocketTransformWSInterpolated",
                        "Returns the filtered socket transform and velocity in world space, "
                        "interpolated between the previous and current frame transforms."},
                       PlumePortFunctionFlags::Member),
    StaticMeshFunction(names::GetUnfilteredSocketTransform, IndexInArgs, SocketLocalOutArgs,
                       {"Plume.StaticMeshPort.GetUnfilteredSocketTransform",
                        "Returns the unfiltered socket transform in local space."},
                       PlumePortFunctionFlags::Member),
    StaticMeshFunction(names::GetUnfilteredSocketTransformWS, IndexInArgs, SocketOutArgs,
                       {"Plume.StaticMeshPort.GetUnfilteredSocketTransformWS",
                        "Returns the unfiltered socket transform and velocity in world space."},
                       PlumePortFunctionFlags::Member),
    StaticMeshFunction(names::GetUnfilteredSocketTransformWSInterpolated, IndexInterpInArgs,
                       SocketOutArgs,
                       {"Plume.StaticMeshPort.GetUnfilteredSocketTransformWSInterpolated",
                        "Returns the unfiltered socket transform and velocity in world space, "
                        "interpolated between the previous and current frame transforms."},
                       PlumePortFunctionFlags::Member),
    StaticMeshFunction(
        names::GetFilteredSocket, IndexInArgs, SocketIndexOutArgs,
        {"Plume.StaticMeshPort.GetFilteredSocket",
         "Returns the socket index of the filtered socket, or -1 when there are none."},
        PlumePortFunctionFlags::Member),
    StaticMeshFunction(
        names::GetUnfilteredSocket, IndexInArgs, SocketIndexOutArgs,
        {"Plume.StaticMeshPort.GetUnfilteredSocket",
         "Returns the socket index of the unfiltered socket, or -1 when there are none."},
        PlumePortFunctionFlags::Member),
    StaticMeshFunction(names::IsValidSection, IndexInArgs, ValidOutArgs,
                       {"Plume.StaticMeshPort.IsValidSection",
                        "Returns true if the section index is valid for the mesh LOD."},
                       PlumePortFunctionFlags::Member),
    StaticMeshFunction(names::GetSectionTriangleCount, SectionInArgs, CountOutArgs,
                       {"Plume.StaticMeshPort.GetSectionTriangleCount",
                        "Returns the number of triangles in the section."},
                       PlumePortFunctionFlags::Member),
    StaticMeshFunction(names::RandomSectionTriangle, RandSectionInArgs, TriangleSampleOutArgs,
                       {"Plume.StaticMeshPort.RandomSectionTriangle",
                        "Returns a random triangle and barycentric coordinate from the section."},
                       PlumePortFunctionFlags::Member | PlumePortFunctionFlags::UsesRandomCounter),
    StaticMeshFunction(names::GetSectionTriangleAt, SectionIndexInArgs, TriangleOutArgs,
                       {"Plume.StaticMeshPort.GetSectionTriangleAt",
                        "Returns the triangle at the index within the section."},
                       PlumePortFunctionFlags::Member),
    StaticMeshFunction(names::GetFilteredSectionAt, SectionInArgs, CountOutArgs,
                       {"Plume.StaticMeshPort.GetFilteredSectionAt",
                        "Returns the section index at the position in the filtered section list."},
                       PlumePortFunctionFlags::Member),
    StaticMeshFunction(
        names::GetUnfilteredSectionAt, SectionInArgs, CountOutArgs,
        {"Plume.StaticMeshPort.GetUnfilteredSectionAt",
         "Returns the section index at the position in the unfiltered section list."},
        PlumePortFunctionFlags::Member),
    StaticMeshFunction(
        names::GetSectionCount, {}, CountOutArgs,
        {"Plume.StaticMeshPort.GetSectionCount", "Returns the number of sections in the mesh LOD."},
        PlumePortFunctionFlags::Member),
    StaticMeshFunction(names::GetFilteredSectionCount, {}, CountOutArgs,
                       {"Plume.StaticMeshPort.GetFilteredSectionCount",
                        "Returns the number of filtered sections."},
                       PlumePortFunctionFlags::Member),
    StaticMeshFunction(names::GetUnfilteredSectionCount, {}, CountOutArgs,
                       {"Plume.StaticMeshPort.GetUnfilteredSectionCount",
                        "Returns the number of unfiltered sections."},
                       PlumePortFunctionFlags::Member),
    StaticMeshFunction(names::RandomSection, RandInArgs, SectionOutArgs,
                       {"Plume.StaticMeshPort.RandomSection",
                        "Returns a random section, area weighted when the "
                        "mesh supports uniformly distributed sampling."},
                       PlumePortFunctionFlags::Member | PlumePortFunctionFlags::UsesRandomCounter),
    StaticMeshFunction(
        names::RandomFilteredSection, RandInArgs, SectionOutArgs,
        {"Plume.StaticMeshPort.RandomFilteredSection", "Returns a random filtered section."},
        PlumePortFunctionFlags::Member | PlumePortFunctionFlags::UsesRandomCounter),
    StaticMeshFunction(
        names::RandomUnfilteredSection, RandInArgs, SectionOutArgs,
        {"Plume.StaticMeshPort.RandomUnfilteredSection", "Returns a random unfiltered section."},
        PlumePortFunctionFlags::Member | PlumePortFunctionFlags::UsesRandomCounter),
    StaticMeshFunction(
        names::IsValid, {}, ValidOutArgs,
        {"Plume.StaticMeshPort.IsValid", "Returns true if the port found a valid mesh."},
        PlumePortFunctionFlags::Member),
    StaticMeshFunction(names::GetPreSkinnedLocalBounds, {}, LocalBoundsOutArgs,
                       {"Plume.StaticMeshPort.GetPreSkinnedLocalBounds",
                        "Returns the bounding information of the mesh vertices."},
                       PlumePortFunctionFlags::Member),
    StaticMeshFunction(names::GetMeshBounds, {}, MeshBoundsOutArgs,
                       {"Plume.StaticMeshPort.GetMeshBounds",
                        "Returns the bounding information of the mesh in local space."},
                       PlumePortFunctionFlags::Member),
    StaticMeshFunction(names::GetMeshBoundsWS, {}, MeshBoundsOutArgs,
                       {"Plume.StaticMeshPort.GetMeshBoundsWS",
                        "Returns the bounding information of the mesh in world space."},
                       PlumePortFunctionFlags::Member),
    StaticMeshFunction(names::GetLocalToWorld, {}, MatrixOutArgs,
                       {"Plume.StaticMeshPort.GetLocalToWorld",
                        "Returns the mesh local to world transform matrix."},
                       PlumePortFunctionFlags::Member),
    StaticMeshFunction(
        names::GetLocalToWorldInverseTransposed, {}, MatrixOutArgs,
        {"Plume.StaticMeshPort.GetLocalToWorldInverseTransposed",
         "Returns the inverse transposed mesh local to world matrix, used to transform normals."},
        PlumePortFunctionFlags::Member),
    StaticMeshFunction(names::GetWorldVelocity, {}, VelocityOutArgs,
                       {"Plume.StaticMeshPort.GetWorldVelocity",
                        "Returns the world velocity of the mesh component."},
                       PlumePortFunctionFlags::Member),
    StaticMeshFunction(names::SetInstanceIndex, IndexInArgs, {},
                       {"Plume.StaticMeshPort.SetInstanceIndex",
                        "Sets the instance of the instanced static mesh component to read from."},
                       PlumePortFunctionFlags::Member | PlumePortFunctionFlags::RequiresExecPin |
                           PlumePortFunctionFlags::RequiresSerial),
    StaticMeshFunction(names::GetTriangleCoordAtUV, UvAtInArgs, UvLookupOutArgs,
                       {"Plume.StaticMeshPort.GetTriangleCoordAtUV",
                        "Returns the first triangle and barycentric coordinate at the UV."},
                       PlumePortFunctionFlags::Member),
    StaticMeshFunction(names::GetTriangleCoordInAabb, UvInAabbInArgs, UvLookupOutArgs,
                       {"Plume.StaticMeshPort.GetTriangleCoordInAabb",
                        "Returns the first triangle overlapping the UV box."},
                       PlumePortFunctionFlags::Member),
    StaticMeshFunction(names::BuildUvMapping, UvSetInArgs, {},
                       {"Plume.StaticMeshPort.BuildUvMapping",
                        "Builds the UV mapping used by the UV lookup functions."},
                       PlumePortFunctionFlags::Member | PlumePortFunctionFlags::RequiresExecPin |
                           PlumePortFunctionFlags::RequiresSerial,
                       SystemRoles),
    StaticMeshFunction(
        names::DeprecatedGetTriColor, CoordInArgs, ColorOutArgs,
        {"Plume.StaticMeshPort.DeprecatedGetTriColor", "Deprecated, use GetTriangleColor."},
        PlumePortFunctionFlags::Member | PlumePortFunctionFlags::SoftDeprecated),
    StaticMeshFunction(
        names::DeprecatedGetTriUV, CoordUvInArgs, UvOutArgs,
        {"Plume.StaticMeshPort.DeprecatedGetTriUV", "Deprecated, use GetTriangleUV."},
        PlumePortFunctionFlags::Member | PlumePortFunctionFlags::SoftDeprecated),
    StaticMeshFunction(
        names::DeprecatedRandomSection, {}, SectionOutArgs,
        {"Plume.StaticMeshPort.DeprecatedRandomSection", "Deprecated, use RandomFilteredSection."},
        PlumePortFunctionFlags::Member | PlumePortFunctionFlags::SoftDeprecated),
    StaticMeshFunction(
        names::DeprecatedRandomTriCoord, {}, CoordOutArgs,
        {"Plume.StaticMeshPort.DeprecatedRandomTriCoord", "Deprecated, use RandomTriangle."},
        PlumePortFunctionFlags::Member | PlumePortFunctionFlags::SoftDeprecated),
    StaticMeshFunction(names::DeprecatedRandomTriCoordOnSection, SectionInArgs, CoordOutArgs,
                       {"Plume.StaticMeshPort.DeprecatedRandomTriCoordOnSection",
                        "Deprecated, use RandomSectionTriangle."},
                       PlumePortFunctionFlags::Member | PlumePortFunctionFlags::SoftDeprecated),
    StaticMeshFunction(
        names::DeprecatedGetVertexPosition, VertexInArgs, PositionVec3OutArgs,
        {"Plume.StaticMeshPort.DeprecatedGetVertexPosition", "Deprecated, use GetVertex."},
        PlumePortFunctionFlags::Member | PlumePortFunctionFlags::SoftDeprecated),
    StaticMeshFunction(
        names::DeprecatedGetVertexPositionWS, VertexInArgs, PositionVec3OutArgs,
        {"Plume.StaticMeshPort.DeprecatedGetVertexPositionWS", "Deprecated, use GetVertexWS."},
        PlumePortFunctionFlags::Member | PlumePortFunctionFlags::SoftDeprecated),
    StaticMeshFunction(
        names::DeprecatedGetTriPosition, CoordInArgs, PositionVec3OutArgs,
        {"Plume.StaticMeshPort.DeprecatedGetTriPosition", "Deprecated, use GetTriangle."},
        PlumePortFunctionFlags::Member | PlumePortFunctionFlags::SoftDeprecated),
    StaticMeshFunction(
        names::DeprecatedGetTriPositionWS, CoordInArgs, PositionVec3OutArgs,
        {"Plume.StaticMeshPort.DeprecatedGetTriPositionWS", "Deprecated, use GetTriangleWS."},
        PlumePortFunctionFlags::Member | PlumePortFunctionFlags::SoftDeprecated),
    StaticMeshFunction(names::DeprecatedGetTriPositionAndVelocityWS, CoordInArgs,
                       PositionVelocityOutArgs,
                       {"Plume.StaticMeshPort.DeprecatedGetTriPositionAndVelocityWS",
                        "Deprecated, use GetTriangleWS."},
                       PlumePortFunctionFlags::Member | PlumePortFunctionFlags::SoftDeprecated),
    StaticMeshFunction(
        names::DeprecatedGetTriTangents, CoordInArgs, TangentsOutArgs,
        {"Plume.StaticMeshPort.DeprecatedGetTriTangents", "Deprecated, use GetTriangle."},
        PlumePortFunctionFlags::Member | PlumePortFunctionFlags::SoftDeprecated),
    StaticMeshFunction(
        names::DeprecatedGetTriTangentsWS, CoordInArgs, TangentsOutArgs,
        {"Plume.StaticMeshPort.DeprecatedGetTriTangentsWS", "Deprecated, use GetTriangleWS."},
        PlumePortFunctionFlags::Member | PlumePortFunctionFlags::SoftDeprecated),
    StaticMeshFunction(
        names::DeprecatedGetTriNormal, CoordInArgs, NormalOutArgs,
        {"Plume.StaticMeshPort.DeprecatedGetTriNormal", "Deprecated, use GetTriangle."},
        PlumePortFunctionFlags::Member | PlumePortFunctionFlags::SoftDeprecated),
    StaticMeshFunction(
        names::DeprecatedGetTriNormalWS, CoordInArgs, NormalOutArgs,
        {"Plume.StaticMeshPort.DeprecatedGetTriNormalWS", "Deprecated, use GetTriangleWS."},
        PlumePortFunctionFlags::Member | PlumePortFunctionFlags::SoftDeprecated),
};

// 판 0 이름 표다(UE UpgradeFunctionCall 2556–2575 — 앞에 Deprecated를 붙인 이름과 Inverse
// Transposed 개명). RandomTriCoordUsingVertexColorFilter는 넣지 않는다: 바뀐 이름이 서술에 없어
// renamedTo가 될 수 없다(UE에도 서명이 없다 — 9.20.3절). 그 호출은 판만 올라가고 결합·컴파일이
// "모르는 함수"다.
struct StaticMeshRename {
    StringView from;
    StringView to;
};

constexpr StaticMeshRename VersionZeroRenames[] = {
    {"RandomSection", names::DeprecatedRandomSection},
    {"RandomTriCoord", names::DeprecatedRandomTriCoord},
    {"RandomTriCoordOnSection", names::DeprecatedRandomTriCoordOnSection},
    {"GetVertexPosition", names::DeprecatedGetVertexPosition},
    {"GetVertexPositionWS", names::DeprecatedGetVertexPositionWS},
    {"GetTriPosition", names::DeprecatedGetTriPosition},
    {"GetTriPositionWS", names::DeprecatedGetTriPositionWS},
    {"GetTriNormal", names::DeprecatedGetTriNormal},
    {"GetTriNormalWS", names::DeprecatedGetTriNormalWS},
    {"GetTriTangents", names::DeprecatedGetTriTangents},
    {"GetTriTangentsWS", names::DeprecatedGetTriTangentsWS},
    {"GetTriColor", names::DeprecatedGetTriColor},
    {"GetTriUV", names::DeprecatedGetTriUV},
    {"GetTriPositionAndVelocityWS", names::DeprecatedGetTriPositionAndVelocityWS},
    {"GetMeshLocalToWorldInverseTransposed", names::GetLocalToWorldInverseTransposed},
};

// UE UpgradeFunctionCall(2546)이다. 판 < 1은 이름을 바꾸고, 판 2·3의 Position 타입·소켓 Velocity는
// 핀 다시 맞추기가 새 서술로 고친다(9.14.5절 길 — 여기서 할 일이 없다). 판 < 4이면 이름이 표에
// 없어도 참이다(UE 2622–2624 — 판만 올린다).
Result<bool> UpgradeStaticMeshCall(StringView function, uint32 from,
                                   PlumePortCallUpgrade& edit) noexcept {
    if (from >= names::FunctionVersion) {
        return Result<bool>::Success(false);
    }

    if (from < names::RefactoredVersion) {
        for (const StaticMeshRename& rename : VersionZeroRenames) {
            if (rename.from == function) {
                edit.renamedTo = rename.to;
                break;
            }
        }
    }

    return Result<bool>::Success(true);
}

// 앞 tick만 쓴다(UE HasPreSimulateTick 참·HasPostSimulateTick 거짓 — 9.20.5절). User override가
// 바뀌면 이 인스턴스만 다시 만든다.
constexpr PlumePortClassDesc StaticMeshDesc{
    .objectType = TypeIdOf<StaticMeshPort>(),
    .memberPinName = names::MemberPin,
    .functions = StaticMeshPortFunctions,
    .targets = PlumePortTargets::Cpu,
    .upgrade = &UpgradeStaticMeshCall,
    .instanceDataSize = static_cast<uint32>(sizeof(StaticMeshPortInstanceData)),
    .runtime = PlumePortRuntimeFlags::PreTick | PlumePortRuntimeFlags::RefreshInPlace,
    .classFlags = PlumePortClassFlags::None,
#if ROCKS_WITH_EDITOR_DATA
    .issueKinds = detail::StaticMeshIssueKinds,
    .collectIssues = &detail::CollectStaticMeshPortIssues,
#else
    .issueKinds = {},
    .collectIssues = nullptr,
#endif
};

} // namespace

const PlumePortClassDesc& StaticMeshPortDesc() noexcept {
    return StaticMeshDesc;
}

} // namespace rocks
