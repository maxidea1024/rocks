#include "SkeletalMeshPortDesc.h"

#include "MeshPortIssueCollect.h"
#include "SkeletalMeshPortInstanceData.h"
#include "SkeletalMeshPortNames.h"

#include <Base/Compiler.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <EnginePlume/SkeletalMeshPort.generated.h>
#include <Plume/PlumePortArgument.h>
#include <Plume/PlumePortCallUpgrade.h>
#include <Plume/PlumePortClassFlags.h>
#include <Plume/PlumePortFunction.h>
#include <Plume/PlumePortFunctionFlags.h>
#include <Plume/PlumePortRuntimeFlags.h>
#include <Plume/PlumePortTargets.h>

// SkeletalMeshPort 서술이다(Docs/Design/Plume/09-DataPorts/09.21-Pu8g4SkeletalMeshPort.ko.md
// 9.21.3절 — UE GetFunctionsInternal 2612 차례: bounds → 삼각형 → 정점 → 뼈). 설명은 UE 서명
// 설명이고, UE에 설명이 없는 함수는 영어 한 줄이다. 대상은 모두 CPU다(GPU 전용 둘은 PU9).
namespace rocks {

namespace skeletal_mesh_port_desc_file {

namespace {

namespace skeletal_names = skeletal_mesh_port;

// UE 서명 기본값 FVector3f(1.0f / 3.0f)다.
constexpr float ThirdBary[] = {1.0f / 3.0f, 1.0f / 3.0f, 1.0f / 3.0f};
constexpr int32 EnabledDefault[] = {1};
// UE KINDA_SMALL_NUMBER다.
constexpr float UvToleranceDefault[] = {1.0e-4f};

constexpr PlumePortArgument LocalBoundsOutArgs[] = {
    {"Center", "vec3", {}, {}, {}},       {"ExtentsMin", "vec3", {}, {}, {}},
    {"ExtentsMax", "vec3", {}, {}, {}},   {"Extents", "vec3", {}, {}, {}},
    {"Half Extents", "vec3", {}, {}, {}},
};

constexpr PlumePortArgument RandInArgs[] = {
    {"RandomInfo", "PlumeRandInfo", {}, {}, {}},
};

constexpr PlumePortArgument CoordInArgs[] = {
    {"Coord", "PlumeMeshTriCoordinate", {}, {}, {}},
};

constexpr PlumePortArgument CoordInterpInArgs[] = {
    {"Coord", "PlumeMeshTriCoordinate", {}, {}, {}},
    {"Interp", "float", {}, {}, {}},
};

constexpr PlumePortArgument CoordUvInArgs[] = {
    {"Coord", "PlumeMeshTriCoordinate", {}, {}, {}},
    {"UV Set", "int", {}, {}, {}},
};

constexpr PlumePortArgument CoordOutArgs[] = {
    {"Coord", "PlumeMeshTriCoordinate", {}, {}, {}},
};

constexpr PlumePortArgument IsValidOutArgs[] = {
    {"IsValid", "bool", {}, {}, {}},
};

constexpr PlumePortArgument CountOutArgs[] = {
    {"Count", "int", {}, {}, {}},
};

constexpr PlumePortArgument BindPoseOutArgs[] = {
    {"Position", "position", {}, {}, {}},
    {"Normal", "vec3", {}, {}, {}},
    {"Binormal", "vec3", {}, {}, {}},
    {"Tangent", "vec3", {}, {}, {}},
};

constexpr PlumePortArgument SkinnedOutArgs[] = {
    {"Position", "position", {}, {}, {}}, {"Velocity", "vec3", {}, {}, {}},
    {"Normal", "vec3", {}, {}, {}},       {"Binormal", "vec3", {}, {}, {}},
    {"Tangent", "vec3", {}, {}, {}},
};

constexpr PlumePortArgument TriangleInArgs[] = {
    {"Triangle", "int", {}, {}, {}},
};

constexpr PlumePortArgument TriangleInterpInArgs[] = {
    {"Triangle", "int", {}, {}, {}},
    {"Interp", "float", {}, {}, {}},
};

constexpr PlumePortArgument IndicesOutArgs[] = {
    {"Index0", "int", {}, {}, {}},
    {"Index1", "int", {}, {}, {}},
    {"Index2", "int", {}, {}, {}},
};

constexpr PlumePortArgument TriangleVertexOutArgs[] = {
    {"Position 0", "position", {}, {}, {}}, {"Velocity 0", "vec3", {}, {}, {}},
    {"Normal 0", "vec3", {}, {}, {}},       {"Binormal 0", "vec3", {}, {}, {}},
    {"Tangent 0", "vec3", {}, {}, {}},      {"Position 1", "position", {}, {}, {}},
    {"Velocity 1", "vec3", {}, {}, {}},     {"Normal 1", "vec3", {}, {}, {}},
    {"Binormal 1", "vec3", {}, {}, {}},     {"Tangent 1", "vec3", {}, {}, {}},
    {"Position 2", "position", {}, {}, {}}, {"Velocity 2", "vec3", {}, {}, {}},
    {"Normal 2", "vec3", {}, {}, {}},       {"Binormal 2", "vec3", {}, {}, {}},
    {"Tangent 2", "vec3", {}, {}, {}},
};

constexpr PlumePortArgument ColorOutArgs[] = {
    {"Color", "color", {}, {}, {}},
};

constexpr PlumePortArgument UvOutArgs[] = {
    {"UV", "vec2", {}, {}, {}},
};

constexpr PlumePortArgument TriangleIndexInArgs[] = {
    {"TriangleIndex", "int", {}, {}, {}},
};

constexpr PlumePortArgument TriangleVerticesOutArgs[] = {
    {"Vertex 0", "int", {}, {}, {}},
    {"Vertex 1", "int", {}, {}, {}},
    {"Vertex 2", "int", {}, {}, {}},
};

constexpr PlumePortArgument FilteredTriangleInArgs[] = {
    {"Index", "int", {}, {}, {}},
    {"BaryCoord", "vec3", {}, ThirdBary, {}},
};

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
    {"Coord", "PlumeMeshTriCoordinate", {}, {}, {}},
    {"IsValid", "bool", {}, {}, {}},
};

constexpr PlumePortArgument VertexInArgs[] = {
    {"Vertex", "int", {}, {}, {}},
};

constexpr PlumePortArgument VertexInterpInArgs[] = {
    {"Vertex", "int", {}, {}, {}},
    {"Interp", "float", {}, {}, {}},
};

constexpr PlumePortArgument VertexUvInArgs[] = {
    {"Vertex", "int", {}, {}, {}},
    {"UV Set", "int", {}, {}, {}},
};

constexpr PlumePortArgument VertexOutArgs[] = {
    {"Vertex", "int", {}, {}, {}},
};

constexpr PlumePortArgument FilteredIndexInArgs[] = {
    {"Filtered Index", "int", {}, {}, {}},
};

constexpr PlumePortArgument BoneInArgs[] = {
    {"Bone", "int", {}, {}, {}},
};

constexpr PlumePortArgument BoneInterpInArgs[] = {
    {"Bone", "int", {}, {}, {}},
    {"Interpolation", "float", {}, {}, {}},
};

constexpr PlumePortArgument BoneDataOutArgs[] = {
    {"Position", "position", {}, {}, {}},
    {"Rotation", "quat", {}, {}, {}},
    {"Scale", "vec3", {}, {}, {}},
    {"Velocity", "vec3", {}, {}, {}},
};

constexpr PlumePortArgument BoneOutArgs[] = {
    {"Bone", "int", {}, {}, {}},
};

constexpr PlumePortArgument BoneIndexInArgs[] = {
    {"BoneIndex", "int", {}, {}, {}},
};

constexpr PlumePortArgument ParentOutArgs[] = {
    {"ParentIndex", "int", {}, {}, {}},
};

constexpr PlumePortArgument SpacedBoneIndexInArgs[] = {
    {"Bone Index", "int", {}, {}, {}},
};

constexpr PlumePortArgument SocketBoneOutArgs[] = {
    {"Socket Bone", "int", {}, {}, {}},
};

constexpr PlumePortArgument SocketIndexInArgs[] = {
    {"Socket Index", "int", {}, {}, {}},
};

constexpr PlumePortArgument SocketTransformInArgs[] = {
    {"Socket Index", "int", {}, {}, {}},
    {"Apply World Transform", "bool", {}, {}, {}},
};

constexpr PlumePortArgument SocketTransformOutArgs[] = {
    {"Socket Translation", "vec3", {}, {}, {}},
    {"Socket Rotation", "quat", {}, {}, {}},
    {"Socket Scale", "vec3", {}, {}, {}},
};

constexpr PlumePortArgument SocketOrBoneIndexInArgs[] = {
    {"Socket Or Bone Index", "int", {}, {}, {}},
};

constexpr PlumePortFunctionFlags Member = PlumePortFunctionFlags::Member;
constexpr PlumePortFunctionFlags Random =
    PlumePortFunctionFlags::Member | PlumePortFunctionFlags::UsesRandomCounter;

constexpr PlumePortFunction SkeletalMeshFunction(StringView name,
                                                 Span<const PlumePortArgument> inputs,
                                                 Span<const PlumePortArgument> outputs,
                                                 PlumePortText description,
                                                 PlumePortFunctionFlags flags) noexcept {
    return PlumePortFunction{.name = name,
                             .inputs = inputs,
                             .outputs = outputs,
                             .specifiers = {},
                             .description = description,
                             .experimentalMessage = {},
                             .version = skeletal_names::FunctionVersion,
                             .targets = PlumePortTargets::Cpu,
                             .roles = 0,
                             .flags = flags,
                             .variadicTypes = {}};
}

constexpr PlumePortFunction SkeletalMeshPortFunctions[] = {
    SkeletalMeshFunction(skeletal_names::GetPreSkinnedLocalBounds, {}, LocalBoundsOutArgs,
                         {"Plume.SkeletalMeshPort.GetPreSkinnedLocalBounds",
                          "Returns the local bounds of the Skeletal Mesh"},
                         Member),
    // 삼각형(UE GetTriangleSamplingFunctions).
    SkeletalMeshFunction(skeletal_names::RandomTriCoord, RandInArgs, CoordOutArgs,
                         {"Plume.SkeletalMeshPort.RandomTriCoord",
                          "Returns a random filtered triangle coordinate, area weighted when the "
                          "regions or the LOD support uniformly distributed sampling."},
                         Random),
    SkeletalMeshFunction(skeletal_names::IsValidTriCoord, CoordInArgs, IsValidOutArgs,
                         {"Plume.SkeletalMeshPort.IsValidTriCoord",
                          "Determine if this tri coordinate's triangle index is valid for this "
                          "mesh. Note that this only checks the mesh index buffer size and does "
                          "not include any filtering settings."},
                         Member),
    SkeletalMeshFunction(
        skeletal_names::GetTriangleData, CoordInArgs, BindPoseOutArgs,
        {"Plume.SkeletalMeshPort.GetTriangleData", "Returns bind pose triangle data."}, Member),
    SkeletalMeshFunction(skeletal_names::GetTriangleIndices, TriangleInArgs, IndicesOutArgs,
                         {"Plume.SkeletalMeshPort.GetTriangleIndices",
                          "Returns the three vertex indices of the triangle."},
                         Member),
    SkeletalMeshFunction(skeletal_names::GetSkinnedTriangleData, CoordInArgs, SkinnedOutArgs,
                         {"Plume.SkeletalMeshPort.GetSkinnedTriangleData",
                          "Returns skinning dependant data for the passed MeshTriCoord in local "
                          "space. All outputs are optional and you will incur zero to minimal "
                          "cost if they are not connected."},
                         Member),
    SkeletalMeshFunction(skeletal_names::GetSkinnedTriangleDataWS, CoordInArgs, SkinnedOutArgs,
                         {"Plume.SkeletalMeshPort.GetSkinnedTriangleDataWS",
                          "Returns skinning dependant data for the passed MeshTriCoord in world "
                          "space. All outputs are optional and you will incur zero to minimal "
                          "cost if they are not connected."},
                         Member),
    SkeletalMeshFunction(skeletal_names::GetSkinnedTriangleDataInterpolated, CoordInterpInArgs,
                         SkinnedOutArgs,
                         {"Plume.SkeletalMeshPort.GetSkinnedTriangleDataInterpolated",
                          "Returns skinning dependant data for the passed MeshTriCoord in local "
                          "space. Interpolates between previous and current frame. All outputs "
                          "are optional and you will incur zero to minimal cost if they are not "
                          "connected."},
                         Member),
    SkeletalMeshFunction(skeletal_names::GetSkinnedTriangleDataWSInterpolated, CoordInterpInArgs,
                         SkinnedOutArgs,
                         {"Plume.SkeletalMeshPort.GetSkinnedTriangleDataWSInterpolated",
                          "Returns skinning dependant data for the passed MeshTriCoord in world "
                          "space. Interpolates between previous and current frame. All outputs "
                          "are optional and you will incur zero to minimal cost if they are not "
                          "connected."},
                         Member),
    SkeletalMeshFunction(skeletal_names::GetSkinnedTriangleVertexData, TriangleInArgs,
                         TriangleVertexOutArgs,
                         {"Plume.SkeletalMeshPort.GetSkinnedTriangleVertexData",
                          "Returns the skinned data of the three vertices of the triangle in local "
                          "space."},
                         Member),
    SkeletalMeshFunction(skeletal_names::GetSkinnedTriangleVertexDataWS, TriangleInArgs,
                         TriangleVertexOutArgs,
                         {"Plume.SkeletalMeshPort.GetSkinnedTriangleVertexDataWS",
                          "Returns the skinned data of the three vertices of the triangle in world "
                          "space."},
                         Member),
    SkeletalMeshFunction(skeletal_names::GetSkinnedTriangleVertexDataInterpolated,
                         TriangleInterpInArgs, TriangleVertexOutArgs,
                         {"Plume.SkeletalMeshPort.GetSkinnedTriangleVertexDataInterpolated",
                          "Returns the skinned data of the three vertices of the triangle in local "
                          "space, interpolated between the previous and current frame."},
                         Member),
    SkeletalMeshFunction(skeletal_names::GetSkinnedTriangleVertexDataWSInterpolated,
                         TriangleInterpInArgs, TriangleVertexOutArgs,
                         {"Plume.SkeletalMeshPort.GetSkinnedTriangleVertexDataWSInterpolated",
                          "Returns the skinned data of the three vertices of the triangle in world "
                          "space, interpolated between the previous and current frame."},
                         Member),
    SkeletalMeshFunction(skeletal_names::GetTriColor, CoordInArgs, ColorOutArgs,
                         {"Plume.SkeletalMeshPort.GetTriColor",
                          "Returns the interpolated vertex color at the triangle coordinate, white "
                          "when the mesh has no vertex colors."},
                         Member),
    SkeletalMeshFunction(skeletal_names::GetTriUV, CoordUvInArgs, UvOutArgs,
                         {"Plume.SkeletalMeshPort.GetTriUV",
                          "Returns the interpolated UV of the UV set at the triangle coordinate."},
                         Member),
    SkeletalMeshFunction(skeletal_names::GetTriCoordVertices, TriangleIndexInArgs,
                         TriangleVerticesOutArgs,
                         {"Plume.SkeletalMeshPort.GetTriCoordVertices",
                          "Takes the TriangleIndex from a MeshTriCoord and returns the vertices "
                          "for that triangle."},
                         Member),
    SkeletalMeshFunction(skeletal_names::RandomTriangle, RandInArgs, CoordOutArgs,
                         {"Plume.SkeletalMeshPort.RandomTriangle",
                          "Returns a random triangle coordinate from the whole LOD, area weighted "
                          "when the LOD supports uniformly distributed sampling."},
                         Random),
    SkeletalMeshFunction(
        skeletal_names::GetTriangleCount, {}, CountOutArgs,
        {"Plume.SkeletalMeshPort.GetTriangleCount", "Returns the number of triangles in the LOD."},
        Member),
    SkeletalMeshFunction(skeletal_names::RandomFilteredTriangle, RandInArgs, CoordOutArgs,
                         {"Plume.SkeletalMeshPort.RandomFilteredTriangle",
                          "Returns a random triangle coordinate from the sampling regions, or the "
                          "whole LOD when there are none."},
                         Random),
    SkeletalMeshFunction(skeletal_names::GetFilteredTriangleCount, {}, CountOutArgs,
                         {"Plume.SkeletalMeshPort.GetFilteredTriangleCount",
                          "Returns the number of triangles in the sampling regions, or the whole "
                          "LOD when there are none."},
                         Member),
    SkeletalMeshFunction(skeletal_names::GetFilteredTriangle, FilteredTriangleInArgs, CoordOutArgs,
                         {"Plume.SkeletalMeshPort.GetFilteredTriangle",
                          "Returns the triangle coordinate at the index in the filtered triangle "
                          "list."},
                         Member),
    SkeletalMeshFunction(skeletal_names::GetTriangleCoordAtUV, UvAtInArgs, UvLookupOutArgs,
                         {"Plume.SkeletalMeshPort.GetTriangleCoordAtUV",
                          "Returns the first triangle coordinate at the UV."},
                         Member),
    SkeletalMeshFunction(skeletal_names::GetTriangleCoordInAabb, UvInAabbInArgs, UvLookupOutArgs,
                         {"Plume.SkeletalMeshPort.GetTriangleCoordInAabb",
                          "Returns the first triangle coordinate overlapping the UV box."},
                         Member),
    // 정점(UE GetVertexSamplingFunctions).
    SkeletalMeshFunction(
        skeletal_names::GetVertexData, VertexInArgs, BindPoseOutArgs,
        {"Plume.SkeletalMeshPort.GetVertexData", "Returns bind pose for the vertex"}, Member),
    SkeletalMeshFunction(skeletal_names::GetSkinnedVertexData, VertexInArgs, SkinnedOutArgs,
                         {"Plume.SkeletalMeshPort.GetSkinnedVertexData",
                          "Returns skinning dependant data for the passed vertex in local space. "
                          "All outputs are optional and you will incur zero to minimal cost if "
                          "they are not connected."},
                         Member),
    SkeletalMeshFunction(skeletal_names::GetSkinnedVertexDataWS, VertexInArgs, SkinnedOutArgs,
                         {"Plume.SkeletalMeshPort.GetSkinnedVertexDataWS",
                          "Returns skinning dependant data for the passed vertex in world space. "
                          "All outputs are optional and you will incur zero to minimal cost if "
                          "they are not connected."},
                         Member),
    SkeletalMeshFunction(skeletal_names::GetSkinnedVertexDataInterpolated, VertexInterpInArgs,
                         SkinnedOutArgs,
                         {"Plume.SkeletalMeshPort.GetSkinnedVertexDataInterpolated",
                          "Returns skinning dependant data for the passed vertex in local space, "
                          "interpolated between the previous and current frame. All outputs are "
                          "optional and you will incur zero to minimal cost if they are not "
                          "connected."},
                         Member),
    SkeletalMeshFunction(skeletal_names::GetSkinnedVertexDataInterpolatedWS, VertexInterpInArgs,
                         SkinnedOutArgs,
                         {"Plume.SkeletalMeshPort.GetSkinnedVertexDataInterpolatedWS",
                          "Returns skinning dependant data for the passed vertex in world space, "
                          "interpolated between the previous and current frame. All outputs are "
                          "optional and you will incur zero to minimal cost if they are not "
                          "connected."},
                         Member),
    SkeletalMeshFunction(skeletal_names::GetVertexColor, VertexInArgs, ColorOutArgs,
                         {"Plume.SkeletalMeshPort.GetVertexColor",
                          "Returns the vertex color, white when the mesh has no vertex colors."},
                         Member),
    SkeletalMeshFunction(
        skeletal_names::GetVertexUV, VertexUvInArgs, UvOutArgs,
        {"Plume.SkeletalMeshPort.GetVertexUV", "Returns the UV of the UV set at the vertex."},
        Member),
    SkeletalMeshFunction(skeletal_names::IsValidVertex, VertexInArgs, IsValidOutArgs,
                         {"Plume.SkeletalMeshPort.IsValidVertex",
                          "Returns true if the vertex index is valid for the LOD."},
                         Member),
    SkeletalMeshFunction(
        skeletal_names::RandomVertex, RandInArgs, VertexOutArgs,
        {"Plume.SkeletalMeshPort.RandomVertex", "Returns a random vertex of the LOD."}, Random),
    SkeletalMeshFunction(
        skeletal_names::GetVertexCount, {}, CountOutArgs,
        {"Plume.SkeletalMeshPort.GetVertexCount", "Returns the number of vertices in the LOD."},
        Member),
    SkeletalMeshFunction(skeletal_names::IsValidFilteredVertex, VertexInArgs, IsValidOutArgs,
                         {"Plume.SkeletalMeshPort.IsValidFilteredVertex",
                          "Returns true if the vertex index is valid for the LOD."},
                         Member),
    SkeletalMeshFunction(skeletal_names::RandomFilteredVertex, RandInArgs, VertexOutArgs,
                         {"Plume.SkeletalMeshPort.RandomFilteredVertex",
                          "Returns a random vertex from the sampling regions, or the whole LOD "
                          "when there are none."},
                         Random),
    SkeletalMeshFunction(skeletal_names::GetFilteredVertexCount, {}, CountOutArgs,
                         {"Plume.SkeletalMeshPort.GetFilteredVertexCount",
                          "Returns the number of vertices in the sampling regions, or the whole "
                          "LOD when there are none."},
                         Member),
    SkeletalMeshFunction(skeletal_names::GetFilteredVertex, FilteredIndexInArgs, VertexOutArgs,
                         {"Plume.SkeletalMeshPort.GetFilteredVertex",
                          "Returns the vertex at the index in the filtered vertex list."},
                         Member),
    // 뼈(UE GetSkeletonSamplingFunctions).
    SkeletalMeshFunction(skeletal_names::GetSkinnedBoneData, BoneInArgs, BoneDataOutArgs,
                         {"Plume.SkeletalMeshPort.GetSkinnedBoneData",
                          "Returns skinning dependant data for the bone in local space. All "
                          "outputs are optional and you will incur zero to minimal cost if they "
                          "are not connected."},
                         Member),
    SkeletalMeshFunction(skeletal_names::GetSkinnedBoneDataWS, BoneInArgs, BoneDataOutArgs,
                         {"Plume.SkeletalMeshPort.GetSkinnedBoneDataWS",
                          "Returns skinning dependant data for the bone in world space. All "
                          "outputs are optional and you will incur zero to minimal cost if they "
                          "are not connected."},
                         Member),
    SkeletalMeshFunction(skeletal_names::GetSkinnedBoneDataInterpolated, BoneInterpInArgs,
                         BoneDataOutArgs,
                         {"Plume.SkeletalMeshPort.GetSkinnedBoneDataInterpolated",
                          "Returns skinning dependant data for the bone in local space. "
                          "Interpolated between this frame and the previous based on passed "
                          "interpolation factor. All outputs are optional and you will incur zero "
                          "to minimal cost if they are not connected."},
                         Member),
    SkeletalMeshFunction(skeletal_names::GetSkinnedBoneDataWSInterpolated, BoneInterpInArgs,
                         BoneDataOutArgs,
                         {"Plume.SkeletalMeshPort.GetSkinnedBoneDataWSInterpolated",
                          "Returns skinning dependant data for the bone in world space. "
                          "Interpolated between this frame and the previous based on passed "
                          "interpolation factor. All outputs are optional and you will incur zero "
                          "to minimal cost if they are not connected."},
                         Member),
    SkeletalMeshFunction(skeletal_names::IsValidBone, BoneInArgs, IsValidOutArgs,
                         {"Plume.SkeletalMeshPort.IsValidBone",
                          "Determine if this bone index is valid for this mesh's skeleton."},
                         Member),
    SkeletalMeshFunction(
        skeletal_names::RandomBone, RandInArgs, BoneOutArgs,
        {"Plume.SkeletalMeshPort.RandomBone", "Returns a random bone, skipping the excluded bone."},
        Random),
    SkeletalMeshFunction(skeletal_names::GetBoneCount, {}, CountOutArgs,
                         {"Plume.SkeletalMeshPort.GetBoneCount",
                          "Returns the number of bones in the skeletal mesh."},
                         Member),
    SkeletalMeshFunction(skeletal_names::GetParentBone, BoneIndexInArgs, ParentOutArgs,
                         {"Plume.SkeletalMeshPort.GetParentBone",
                          "Returns the parent bone index for the given bone, -1 if no parent "
                          "exists."},
                         Member),
    SkeletalMeshFunction(skeletal_names::RandomFilteredBone, RandInArgs, BoneOutArgs,
                         {"Plume.SkeletalMeshPort.RandomFilteredBone",
                          "Returns a random bone from the filtered bone list."},
                         Random),
    SkeletalMeshFunction(skeletal_names::GetFilteredBoneCount, {}, CountOutArgs,
                         {"Plume.SkeletalMeshPort.GetFilteredBoneCount",
                          "Returns the number of filtered bones in the DI list."},
                         Member),
    SkeletalMeshFunction(skeletal_names::GetFilteredBone, SpacedBoneIndexInArgs, BoneOutArgs,
                         {"Plume.SkeletalMeshPort.GetFilteredBone",
                          "Gets the bone at the passed index in the DI's filter bones list."},
                         Member),
    SkeletalMeshFunction(skeletal_names::RandomUnfilteredBone, RandInArgs, BoneOutArgs,
                         {"Plume.SkeletalMeshPort.RandomUnfilteredBone",
                          "Returns a random bone that is not in the filtered bone list, skipping "
                          "the excluded bone."},
                         Random),
    SkeletalMeshFunction(skeletal_names::GetUnfilteredBoneCount, {}, CountOutArgs,
                         {"Plume.SkeletalMeshPort.GetUnfilteredBoneCount",
                          "Returns the number of unfiltered bones (i.e. the exclusion of filtered "
                          "bones) in the DI list."},
                         Member),
    SkeletalMeshFunction(skeletal_names::GetUnfilteredBone, SpacedBoneIndexInArgs, BoneOutArgs,
                         {"Plume.SkeletalMeshPort.GetUnfilteredBone",
                          "Gets the bone at the passed index from the exclusion of the DI's "
                          "filter bones list."},
                         Member),
    // 소켓.
    SkeletalMeshFunction(skeletal_names::RandomFilteredSocket, RandInArgs, SocketBoneOutArgs,
                         {"Plume.SkeletalMeshPort.RandomFilteredSocket",
                          "Gets the bone for a random socket in the DI's filtered socket list."},
                         Random),
    SkeletalMeshFunction(skeletal_names::GetFilteredSocketCount, {}, CountOutArgs,
                         {"Plume.SkeletalMeshPort.GetFilteredSocketCount",
                          "Returns the number of filtered Sockets in the DI list."},
                         Member),
    SkeletalMeshFunction(skeletal_names::GetFilteredSocket, SocketIndexInArgs, SocketBoneOutArgs,
                         {"Plume.SkeletalMeshPort.GetFilteredSocket",
                          "Gets the bone for the socket at the passed index in the DI's filtered "
                          "socket list."},
                         Member),
    SkeletalMeshFunction(skeletal_names::GetFilteredSocketTransform, SocketTransformInArgs,
                         SocketTransformOutArgs,
                         {"Plume.SkeletalMeshPort.GetFilteredSocketTransform",
                          "Gets the transform for the socket at the passed index in the DI's "
                          "filtered socket list, in component space or with the world transform "
                          "applied."},
                         Member),
    SkeletalMeshFunction(skeletal_names::RandomFilteredSocketOrBone, RandInArgs, BoneOutArgs,
                         {"Plume.SkeletalMeshPort.RandomFilteredSocketOrBone",
                          "Gets the bone for a random filtered socket or bone from the DI's "
                          "list."},
                         Random),
    SkeletalMeshFunction(skeletal_names::GetFilteredSocketOrBoneCount, {}, CountOutArgs,
                         {"Plume.SkeletalMeshPort.GetFilteredSocketOrBoneCount",
                          "Gets the total filtered socket and bone count from the DI's list."},
                         Member),
    SkeletalMeshFunction(skeletal_names::GetFilteredSocketOrBone, SocketOrBoneIndexInArgs,
                         BoneOutArgs,
                         {"Plume.SkeletalMeshPort.GetFilteredSocketOrBone",
                          "Gets a filtered socket or bone from the DI's list."},
                         Member),
};

// 판 < 1 이름 표다(UE UpgradeFunctionCall 3389–3405 — IsValidBone → IsValidBone은 같은 이름이라
// 뺀다).
struct SkeletalMeshRename {
    StringView from;
    StringView to;
};

constexpr SkeletalMeshRename VersionZeroRenames[] = {
    {"RandomSpecificBone", skeletal_names::RandomFilteredBone},
    {"GetSpecificBoneCount", skeletal_names::GetFilteredBoneCount},
    {"GetSpecificBone", skeletal_names::GetFilteredBone},
    {"RandomSpecificSocketBone", skeletal_names::RandomFilteredSocket},
    {"GetSpecificSocketCount", skeletal_names::GetFilteredSocketCount},
    {"GetSpecificSocketTransform", skeletal_names::GetFilteredSocketTransform},
    {"GetSpecificSocketBone", skeletal_names::GetFilteredSocket},
    {"RandomFilteredSocketBone", skeletal_names::RandomFilteredSocket},
};

bool IsDescribed(StringView function) noexcept {
    for (const PlumePortFunction& entry : SkeletalMeshPortFunctions) {
        if (entry.name == function) {
            return true;
        }
    }

    return false;
}

// UE UpgradeFunctionCall(3377)이다(9.21.3절 — PUD383). 이름만 고친다: 판 < 1 표, 이어서(바뀐
// 이름으로) 판 < 2 RandomVertex → RandomFilteredVertex, 판 < 3 GetFilteredSocketBone →
// GetFilteredSocket. 핀 더하기·끼우기·타입은 판을 올린 뒤 새 서술로 핀을 다시 맞추는 단계가 한다.
// 서술에 있는 함수(바뀐 이름 포함)면 참이다(거짓이면 노드가 옛 판에 남아 결합이 실패한다).
Result<bool> UpgradeSkeletalMeshCall(StringView function, uint32 from,
                                     PlumePortCallUpgrade& edit) noexcept {
    if (from >= skeletal_names::FunctionVersion) {
        return Result<bool>::Success(false);
    }

    StringView name = function;
    if (from < skeletal_names::RandomInfoVersion) {
        for (const SkeletalMeshRename& rename : VersionZeroRenames) {
            if (rename.from == name) {
                name = rename.to;
                break;
            }
        }
    }

    if (from < skeletal_names::FilteredVertexVersion && name == skeletal_names::RandomVertex) {
        name = skeletal_names::RandomFilteredVertex;
    }

    if (from < skeletal_names::FilteredSocketVersion && name == "GetFilteredSocketBone") {
        name = skeletal_names::GetFilteredSocket;
    }

    if (!IsDescribed(name)) {
        return Result<bool>::Success(false);
    }

    if (name != function) {
        edit.renamedTo = name;
    }

    return Result<bool>::Success(true);
}

// 앞 tick만 쓰고(UE HasPreSimulateTick 참·HasPostSimulateTick 거짓 — 9.21.2절) tick 그룹 요구가
// 있다(9.21.5절 tick 차례). User override가 바뀌면 이 인스턴스만 다시 만든다.
constexpr PlumePortClassDesc SkeletalMeshDesc{
    .objectType = TypeIdOf<SkeletalMeshPort>(),
    .memberPinName = skeletal_names::MemberPin,
    .functions = SkeletalMeshPortFunctions,
    .targets = PlumePortTargets::Cpu,
    .upgrade = &UpgradeSkeletalMeshCall,
    .instanceDataSize = static_cast<uint32>(sizeof(SkeletalMeshPortInstanceData)),
    .runtime = PlumePortRuntimeFlags::PreTick | PlumePortRuntimeFlags::RefreshInPlace |
               PlumePortRuntimeFlags::TickGroups,
    .classFlags = PlumePortClassFlags::None,
#if ROCKS_WITH_EDITOR_DATA
    .issueKinds = detail::SkeletalMeshIssueKinds,
    .collectIssues = &detail::CollectSkeletalMeshPortIssues,
#else
    .issueKinds = {},
    .collectIssues = nullptr,
#endif
};

} // namespace

} // namespace skeletal_mesh_port_desc_file

const PlumePortClassDesc& SkeletalMeshPortDesc() noexcept {
    return skeletal_mesh_port_desc_file::SkeletalMeshDesc;
}

} // namespace rocks
