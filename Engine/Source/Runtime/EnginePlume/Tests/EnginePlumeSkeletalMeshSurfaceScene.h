#pragma once

#include "../Private/PlumeSkinningData.h"
#include "../Private/SkeletalMeshPortInstanceData.h"
#include "EnginePlumeSkeletalMeshScene.h"

#include <AnimationRuntime/SkinVertexCpu.h>
#include <AnimationRuntime/SkinningMatrix.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/WeightedAliasTable.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <EnginePlume/PlumeSkeletalMeshSkinningMode.h>
#include <Mesh/Common/MeshAliasTableData.h>
#include <Mesh/Common/MeshRenderSection.h>
#include <Mesh/SkeletalMesh/SkeletalMeshRegionSampling.h>
#include <Mesh/SkeletalMesh/SkeletalMeshRenderData.h>
#include <Mesh/SkeletalMesh/SkinnedMeshLodVertices.h>
#include <Mesh/SkeletalMesh/SkinnedRenderLod.h>
#include <Mesh/Tests/SkinnedLodTestSupport.h>

// SkeletalMesh 포트 삼각형·정점 함수 시험의 장면이다(Docs/Design/Plume/09-DataPorts/
// 09.21.9-Pu8g4EditorTestsDecisions.ko.md 9.21.12절 "함수 golden"). 뼈 목록·변환은 뼈 시험 장면
// (SkeletalMeshSceneState)을 그대로 쓰고, 렌더 LOD 하나(정점 여덟·삼각형 넷)를 시험 도구
// (WriteSkinnedLod)로 byte에서 만들어 정점 창을 연다. 인스턴스 칸(정점 창·영역·필터 모드·면적
// 가중·영역 표)은 초기화(SkeletalMeshPortMeshData.cpp FillRegions)와 같은 규칙으로 손으로 둔다.
//
// 메시: 섹션 셋 — S0 삼각형 0(정점 0–2), S1 빈 섹션, S2 삼각형 1–3(정점 3–7 부채꼴). 정점 0–2는
// boneMap 0(root), 정점 3–7은 boneMap 1(spine)에 무게 255 하나다. LOD 면적 표 무게는 삼각형마다
// {1, 3, 2, 2}다. 영역(쿠킹 차례): A(삼각형 0·정점 0–2, 표 {2}), B(삼각형 1–3·정점 3–7, 표 {1, 3,
// 2}), Empty(삼각형·정점 없음 — 초기화가 막는 방어 길).
namespace rocks::engine_plume_skeletal_mesh_test {

using skinned_lod_test_support::SkinnedLodLayout;
using skinned_lod_test_support::SkinnedLodVertex;

inline constexpr uint32 SurfaceVertexCount = 8;
inline constexpr int32 SurfaceTriangleCount = 4;
inline constexpr uint32 SurfaceIndices[] = {0, 1, 2, 3, 4, 5, 3, 5, 6, 3, 6, 7};
// 메시 뼈 수(가상 뼈 뺌)와 boneMap 크기다.
inline constexpr usize SurfaceMeshBones = 5;
inline constexpr usize SurfaceBoneMapSize = 2;
inline constexpr int32 RegionA = 0;
inline constexpr int32 RegionB = 1;
inline constexpr int32 RegionEmpty = 2;
inline constexpr float LodWeights[] = {1.0f, 3.0f, 2.0f, 2.0f};
inline constexpr float RegionAWeights[] = {2.0f};
inline constexpr float RegionBWeights[] = {1.0f, 3.0f, 2.0f};
// PreSkin 값에 더하는 표지다(정점 창 스키닝이 아니라 PreSkin 값을 읽었음을 가린다).
inline constexpr float PreSkinMarker = 100.0f;

// 정점 원본 값이다(정점 차례). 접선·법선은 축이라 저장 압축(8비트 snorm)에서 그대로 읽힌다.
inline constexpr float SurfacePositions[SurfaceVertexCount][3] = {
    {0.0f, 0.0f, 0.0f},  {10.0f, 0.0f, 0.0f},  {0.0f, 10.0f, 0.0f},  {20.0f, 0.0f, 0.0f},
    {40.0f, 0.0f, 0.0f}, {40.0f, 20.0f, 0.0f}, {20.0f, 20.0f, 0.0f}, {20.0f, 30.0f, 5.0f}};
inline constexpr float SurfaceTangents[SurfaceVertexCount][3] = {
    {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f},
    {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f, 0.0f}};
inline constexpr float SurfaceNormals[SurfaceVertexCount][3] = {
    {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f, 0.0f}, {1.0f, 0.0f, 0.0f},
    {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}};
inline constexpr float SurfaceSigns[SurfaceVertexCount] = {1.0f, -1.0f, 1.0f, 1.0f,
                                                           1.0f, -1.0f, 1.0f, 1.0f};
// UV 두 채널이다(half로 저장해도 그대로인 값).
inline constexpr float SurfaceUv0[SurfaceVertexCount][2] = {
    {0.0f, 0.0f}, {0.25f, 0.0f}, {0.0f, 0.25f}, {0.5f, 0.0f},
    {1.0f, 0.0f}, {1.0f, 0.5f},  {0.5f, 0.5f},  {0.5f, 0.75f}};
inline constexpr float SurfaceUv1[SurfaceVertexCount][2] = {
    {1.0f, 0.0f}, {0.75f, 0.125f}, {1.0f, 0.25f}, {0.5f, 0.375f},
    {0.0f, 0.5f}, {0.0f, 0.625f},  {0.5f, 0.75f}, {0.5f, 0.875f}};

inline const float* SurfaceUv(uint32 channel, uint32 vertex) noexcept {
    return channel == 0 ? SurfaceUv0[vertex] : SurfaceUv1[vertex];
}

// 정점 색(RGBA)이다. 정점 0의 파랑 128은 sRGB 풀기 여부를 가린다.
inline constexpr uint8 SurfaceColors[SurfaceVertexCount][4] = {
    {255, 0, 128, 255}, {0, 255, 128, 64},  {32, 64, 128, 255}, {96, 0, 16, 255},
    {0, 0, 255, 255},   {200, 100, 50, 25}, {10, 20, 30, 40},   {255, 255, 255, 0}};
// boneMap 번호다(무게 255 하나).
inline constexpr uint16 SurfaceBones[SurfaceVertexCount] = {0, 0, 0, 1, 1, 1, 1, 1};

// 행 벡터 행렬이다(성분 i = dot((p, 1), columns[i])). 회전 없는 이동이다.
inline SkinningMatrix SurfaceTranslation(const Vec3& offset) noexcept {
    SkinningMatrix matrix;
    const float values[3] = {offset.x, offset.y, offset.z};
    for (int column = 0; column < SkinningMatrixColumns; ++column) {
        matrix.columns[column][column] = 1.0f;
        matrix.columns[column][3] = values[column];
    }

    return matrix;
}

// Z축 90도 회전((x, y, z) → (−y, x, z)) 뒤 offset 이동이다.
inline SkinningMatrix SurfaceQuarterTurn(const Vec3& offset) noexcept {
    SkinningMatrix matrix = SurfaceTranslation(offset);
    matrix.columns[0][0] = 0.0f;
    matrix.columns[0][1] = -1.0f;
    matrix.columns[1][0] = 1.0f;
    matrix.columns[1][1] = 0.0f;
    return matrix;
}

// skinning 행렬(boneMap 차례): 이전은 이동만, 지금은 root 이동·spine Z 90° 회전 + 이동이다.
inline SkinningMatrix SurfaceMatrix(usize bone, bool previous) noexcept {
    if (previous) {
        return SurfaceTranslation(bone == 0 ? Vec3(1.0f, 2.0f, 3.0f) : Vec3(0.0f, 0.0f, -2.0f));
    }

    return bone == 0 ? SurfaceTranslation(Vec3(3.0f, 2.0f, 1.0f))
                     : SurfaceQuarterTurn(Vec3(0.0f, 0.0f, 5.0f));
}

// 무게 weights의 alias 표를 table에 둔다(쿠킹과 같은 표 — math::WeightedAliasTable).
inline bool FillSurfaceTable(MeshAliasTableData& table, Span<const float> weights) noexcept {
    math::WeightedAliasTable built(SceneAllocator());
    if (!built.Build(weights)) {
        return false;
    }

    for (int32 index = 0; index < built.Count(); ++index) {
        if (!table.probabilities.TryPushBack(built.Probabilities()[static_cast<usize>(index)]) ||
            !table.aliases.TryPushBack(built.Aliases()[static_cast<usize>(index)])) {
            return false;
        }
    }

    table.totalWeight = built.TotalWeight();
    return true;
}

// 장면 선택이다. regions는 인스턴스 영역 목록(쿠킹 영역 번호)이다.
struct SurfaceOptions {
    Span<const int32> regions;
    // 영역 모드의 면적 가중(영역이 모두 면적 가중 — UE bSupportUniformlyDistributedSampling)이다.
    bool areaWeighted = false;
    // LOD 면적 표를 둔다(영역 없는 모드의 면적 가중 — 9.21.4절).
    bool lodTable = true;
    bool colors = true;
    uint32 uvChannels = 2;
    // 정점 창을 연다(거짓이면 "정점 창 없음" 결합 — 서버 쿠킹 메시와 같다).
    bool vertices = true;
};

struct SkeletalMeshSurface {
    explicit SkeletalMeshSurface(const SurfaceOptions& options = {}) noexcept
        : data(SceneAllocator()), bytes(SceneAllocator()), scene(skeleton) {
        ready = skeleton.ready && scene.ready && Build(options) && Fill(options);
    }

    bool Build(const SurfaceOptions& options) noexcept {
        SkinnedLodVertex vertices[SurfaceVertexCount];
        for (uint32 index = 0; index < SurfaceVertexCount; ++index) {
            SkinnedLodVertex& vertex = vertices[index];
            vertex.base.position = Vec3(SurfacePositions[index][0], SurfacePositions[index][1],
                                        SurfacePositions[index][2]);
            vertex.base.tangent = Vec3(SurfaceTangents[index][0], SurfaceTangents[index][1],
                                       SurfaceTangents[index][2]);
            vertex.base.normal =
                Vec3(SurfaceNormals[index][0], SurfaceNormals[index][1], SurfaceNormals[index][2]);
            vertex.base.binormalSign = SurfaceSigns[index];
            for (uint32 channel = 0; channel < 2; ++channel) {
                const float* uv = SurfaceUv(channel, index);
                vertex.base.uvs[channel] = Vec2(uv[0], uv[1]);
            }

            const uint8* color = SurfaceColors[index];
            vertex.base.color = Color(color[0], color[1], color[2], color[3]);
            vertex.bones[0] = SurfaceBones[index];
            vertex.weights[0] = 255;
        }

        SkinnedLodLayout layout;
        layout.base.texCoordChannels = options.uvChannels;
        layout.base.colors = options.colors;
        layout.boneMapSize = SurfaceBoneMapSize;
        auto lod = data.lods.TryEmplaceBack(SceneAllocator());
        if (!lod || !skinned_lod_test_support::WriteSkinnedLod(
                        *lod.Value(), bytes, Span<const SkinnedLodVertex>(vertices),
                        Span<const uint32>(SurfaceIndices), layout)) {
            return false;
        }

        SkinnedRenderLod& target = *lod.Value();
        target.sections.Clear();
        MeshRenderSection first;
        first.triangleCount = 1;
        first.maxVertex = 2;
        MeshRenderSection empty;
        empty.materialIndex = 1;
        empty.firstIndex = 3;
        MeshRenderSection fan;
        fan.firstIndex = 3;
        fan.triangleCount = 3;
        fan.minVertex = 3;
        fan.maxVertex = SurfaceVertexCount - 1;
        if (!target.sections.TryPushBack(first) || !target.sections.TryPushBack(empty) ||
            !target.sections.TryPushBack(fan)) {
            return false;
        }

        if (options.lodTable &&
            !FillSurfaceTable(target.areaWeightedSampling, Span<const float>(LodWeights))) {
            return false;
        }

        data.box = Box<double>(Vec3d(-50.0, -50.0, -50.0), Vec3d(50.0, 50.0, 50.0));
        data.sphereRadius = 100.0;
        return AddRegion(0, 1, 0, 3, Span<const float>(RegionAWeights)) &&
               AddRegion(1, 3, 3, 5, Span<const float>(RegionBWeights)) &&
               AddRegion(0, 0, 0, 0, {});
    }

    bool AddRegion(int32 firstTriangle, int32 triangles, int32 firstVertex, int32 vertices,
                   Span<const float> weights) noexcept {
        SkeletalMeshRegionSampling region(SceneAllocator());
        region.lod = 0;
        region.lodTriangleCount = static_cast<uint32>(SurfaceTriangleCount);
        for (int32 index = 0; index < triangles; ++index) {
            if (!region.triangles.TryPushBack(firstTriangle + index)) {
                return false;
            }
        }

        for (int32 index = 0; index < vertices; ++index) {
            if (!region.vertices.TryPushBack(firstVertex + index)) {
                return false;
            }
        }

        return (weights.IsEmpty() || FillSurfaceTable(region.areaWeighted, weights)) &&
               data.samplingRegions.TryPushBack(Move(region));
    }

    // 인스턴스 칸이다(SkeletalMeshPortMeshData.cpp 메시 검사 3·FillRegions와 같은 규칙).
    bool Fill(const SurfaceOptions& options) noexcept {
        auto opened = SkinnedMeshLodVertices::Open(data, SurfaceMeshBones, {}, 0, bytes.View());
        if (!opened) {
            return false;
        }

        window.Emplace(opened.Value());
        SkeletalMeshPortInstanceData& state = scene.state;
        if (options.vertices) {
            state.lod.Emplace(opened.Value());
        }

        state.lodIndex = 0;
        state.renderData = &data;
        for (const int32 region : options.regions) {
            if (!state.samplingRegions.TryPushBack(region)) {
                return false;
            }
        }

        const usize count = options.regions.Size();
        state.filterMode = count == 0   ? SkeletalMeshPortFilterMode::None
                           : count == 1 ? SkeletalMeshPortFilterMode::SingleRegion
                                        : SkeletalMeshPortFilterMode::MultiRegion;
        if (count == 0) {
            state.areaWeighted = !data.lods[0].areaWeightedSampling.probabilities.IsEmpty();
            return true;
        }

        state.areaWeighted = options.areaWeighted;
        if (count < 2 || !options.areaWeighted) {
            return true;
        }

        Array<float> weights(SceneAllocator());
        for (const int32 region : options.regions) {
            if (!weights.TryPushBack(
                    data.samplingRegions[static_cast<usize>(region)].areaWeighted.totalWeight)) {
                return false;
            }
        }

        return state.regionTable.Build(weights.View()).IsOk();
    }

    // 공유 skinning 항목을 손으로 만들어 쥔다(등록 기록 — LOD 0 행렬, PreSkin이면 PreSkin 값도).
    // 지금 쪽은 1이다. PreSkin 값은 행렬 스키닝 값 + (0, 0, PreSkinMarker)다(기저는 스키닝 값).
    bool UseSkinning(PlumeSkeletalMeshSkinningMode mode) noexcept {
        auto made = SharedPtr<PlumeSkinningData>::TryMake(SceneAllocator(), SceneAllocator());
        if (!made) {
            return false;
        }

        PlumeSkinningData& skinning = *made.Value();
        skinning.current = 1;
        skinning.valid = true;
        auto lod = skinning.lods.TryEmplaceBack(SceneAllocator());
        if (!lod) {
            return false;
        }

        PlumeSkinningLod& entry = *lod.Value();
        entry.matrixUsers = 1;
        for (uint32 side = 0; side < 2; ++side) {
            const bool previous = side != skinning.Current();
            for (usize bone = 0; bone < SurfaceBoneMapSize; ++bone) {
                if (!entry.matrices[side].TryPushBack(SurfaceMatrix(bone, previous))) {
                    return false;
                }
            }
        }

        const bool preSkin = mode == PlumeSkeletalMeshSkinningMode::PreSkin;
        if (preSkin) {
            entry.preSkinUsers = 1;
            for (uint32 side = 0; side < 2; ++side) {
                const Span<const SkinningMatrix> matrices = entry.matrices[side].View();
                for (uint32 vertex = 0; vertex < SurfaceVertexCount; ++vertex) {
                    Vec3 x;
                    Vec3 y;
                    Vec3 z;
                    SkinVertexBasisCpu(*window, vertex, matrices, x, y, z);
                    const Vec3 position = SkinVertexPositionCpu(*window, vertex, matrices) +
                                          Vec3(0.0f, 0.0f, PreSkinMarker);
                    if (!entry.preSkinned.positions[side].TryPushBack(position) ||
                        !entry.preSkinned.tangentX[side].TryPushBack(x) ||
                        !entry.preSkinned.tangentY[side].TryPushBack(y) ||
                        !entry.preSkinned.tangentZ[side].TryPushBack(z)) {
                        return false;
                    }
                }
            }
        }

        SkeletalMeshPortInstanceData& state = scene.state;
        state.skinning = Move(made.Value());
        state.skinningMode = mode;
        state.registeredLod = 0;
        state.registeredMatrix = true;
        state.registeredPreSkin = preSkin;
        return true;
    }

    const SkinnedMeshLodVertices& Window() const noexcept {
        return *window;
    }

    PortVmResult Run(StringView function, Span<const uint32> inputs, int32 rows = 1) noexcept {
        return scene.Run(function, inputs, rows);
    }

    SkeletalMeshScene skeleton;
    SkeletalMeshRenderData data;
    Array<uint8> bytes;
    SkeletalMeshSceneState scene;
    // 기준 식이 읽는 정점 창이다(인스턴스 칸과 별개 — 정점 창 없음 결합에서도 연다).
    Optional<SkinnedMeshLodVertices> window;
    bool ready = false;
};

} // namespace rocks::engine_plume_skeletal_mesh_test
