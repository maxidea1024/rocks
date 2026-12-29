#pragma once

#include "../Private/StaticMeshPortInstanceData.h"
#include "../Private/StaticMeshPortMeshFill.h"
#include "../Private/StaticMeshPortNames.h"
#include "../Private/StaticMeshPortRuntime.h"
#include "../Private/StaticMeshPortSocketText.h"
#include "../Private/StaticMeshPortTransforms.h"
#include "EnginePlumePortVmRun.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/WeightedAliasTable.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EnginePlume/EnginePlumePorts.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Mesh/StaticMesh/StaticMeshLodVertices.h>
#include <Mesh/Tests/StaticMeshLodTestSupport.h>
#include <Plume/PlumePortBindInfo.h>
#include <Plume/PlumePortClassDesc.h>
#include <Plume/PlumePortRegistry.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeTestFixtures/PlumeHandSystem.h>
#include <PlumeVm/PlumeVmDataSetBinding.h>
#include <PlumeVm/PlumeVmExecution.h>
#include <PlumeVm/PlumeVmExternal.h>
#include <PlumeVm/PlumeVmProgram.h>
#include <PlumeVm/PlumeVmProgramBuilder.h>

#include <string.h>

// StaticMesh 포트 VM 함수 시험의 장면이다(Docs/Design/Plume/09-DataPorts/
// 09.20.10-Pu8g3EditorTestsDecisions.ko.md "시험 메시"·"함수 golden"). 손으로 쓴 쿠킹 LOD 하나(섹션
// 다섯 — 삼각형 하나·삼각형 0 섹션 포함, 정점 18, UV 둘, 색)와 소켓 셋인 메시에서 인스턴스 칸을
// 초기화와 같은 채우기 함수(StaticMeshPortFill*)로 채우고, 변환은 StaticMeshPortApplyTransforms로
// 둔다. VM 함수는 서술의 입력·출력 타입대로 성분을 놓은 프로그램 하나로 부른다(행 난수 카운터
// flag는 서술 flag를 따른다).
namespace rocks::engine_plume_static_mesh_test {

using namespace static_mesh_lod_test_support;

inline constexpr uint32 SceneVertexCount = 18;
inline constexpr uint32 SceneTriangleCount = 6;
inline constexpr uint32 SceneSectionCount = 5;
inline constexpr uint32 SceneSocketCount = 3;
inline constexpr uint32 SceneUvChannels = 2;
inline constexpr float SceneDeltaSeconds = 0.5f;
// 접선이 법선과 같은 정점이다.
inline constexpr uint32 SceneDegenerateVertex = 17;
inline constexpr uint32 SceneVmMaxComponents = engine_plume_port_vm_test::PortVmMaxComponents;
inline constexpr int32 SceneVmTrue = engine_plume_port_vm_test::PortVmTrue;

// 섹션 하나다: 머티리얼 슬롯·삼각형 수(앞 섹션 뒤에 이어 붙는다).
struct SceneSection {
    uint32 slot = 0;
    uint32 triangles = 0;
};

// S0(슬롯 0, 넓이 1·3)·S1(슬롯 1, 하나)·S2(슬롯 0, 삼각형 0)·S3(슬롯 2, 넓이 1·3)·S4(슬롯 0,
// 하나)다. 슬롯 필터 [0]이면 걸러진 목록 [0, 4], 나머지 [1, 3]이다(삼각형 0 섹션은 빠짐).
inline constexpr SceneSection SceneSections[SceneSectionCount] = {
    {0, 2}, {1, 1}, {0, 0}, {2, 2}, {0, 1}};

// 삼각형마다 꼭짓점 셋이다(정점을 나누지 않는다 — 정점 3t·3t+1·3t+2).
inline constexpr float SceneCorners[SceneTriangleCount][3][3] = {
    {{0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 2.0f, 0.0f}},    // 넓이 1
    {{0.0f, 0.0f, 1.0f}, {3.0f, 0.0f, 1.0f}, {0.0f, 2.0f, 1.0f}},    // 넓이 3
    {{5.0f, 0.0f, 0.0f}, {6.0f, 0.0f, 0.0f}, {5.0f, 1.0f, 0.0f}},    // 넓이 0.5
    {{0.0f, 5.0f, 0.0f}, {2.0f, 5.0f, 0.0f}, {0.0f, 6.0f, 0.0f}},    // 넓이 1
    {{0.0f, 8.0f, 0.0f}, {2.0f, 8.0f, 0.0f}, {0.0f, 11.0f, 0.0f}},   // 넓이 3
    {{9.0f, 9.0f, 9.0f}, {10.0f, 9.0f, 9.0f}, {9.0f, 10.0f, 9.0f}}}; // 넓이 0.5

inline constexpr StringView SceneSocketNames[SceneSocketCount] = {"Muzzle", "Grip", "Scope"};

inline Allocator& SceneAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

using engine_plume_port_vm_test::BitsFloat;
using engine_plume_port_vm_test::FloatBits;
using engine_plume_port_vm_test::PortFunction;
using engine_plume_port_vm_test::RunPortVm;
using SceneVmResult = engine_plume_port_vm_test::PortVmResult;

// 정점 v의 접선·법선·부호·색·UV다(정점마다 다르게 — 기저가 단위축이 아니고 부호가 섞인다).
inline LodVertex SceneVertex(uint32 vertex) noexcept {
    LodVertex out;
    const uint32 triangle = vertex / 3;
    const uint32 corner = vertex % 3;
    out.position = Vec3(SceneCorners[triangle][corner][0], SceneCorners[triangle][corner][1],
                        SceneCorners[triangle][corner][2]);
    const float angle = 0.3f * static_cast<float>(vertex);
    out.tangent = Vec3(math::Cos(angle), math::Sin(angle), 0.0f);
    // 마지막 정점은 접선이 법선과 같아 |Y|² = 0이다(단위축 길 — 9.20.7절 접선 기저).
    if (vertex == SceneDegenerateVertex) {
        out.tangent = Vec3(0.0f, 0.0f, 1.0f);
    }

    out.normal = Vec3(0.0f, 0.0f, 1.0f);
    out.binormalSign = vertex % 2 == 0 ? 1.0f : -1.0f;
    out.color = Color(static_cast<uint8>(10 * vertex), static_cast<uint8>(200 - 7 * vertex),
                      static_cast<uint8>(128), static_cast<uint8>(255 - vertex));
    out.uvs[0] =
        Vec2(0.25f * static_cast<float>(vertex), 1.0f - 0.125f * static_cast<float>(corner));
    out.uvs[1] = Vec2(static_cast<float>(triangle), static_cast<float>(corner));
    return out;
}

// 시험 메시(정적 메시 객체 값 — Registry 밖)와 LOD byte, 소켓 이름표다.
struct StaticMeshScene {
    // areaWeighted면 면적 가중 표(삼각형 넓이 |e1 × e2| / 2, 섹션 합)를 넣는다.
    explicit StaticMeshScene(bool areaWeighted = false) noexcept
        : mesh(SceneAllocator()), bytes(SceneAllocator()), names(SceneAllocator()) {
        ready = names.Initialize().IsOk() && Build(areaWeighted);
    }

    bool Build(bool areaWeighted) noexcept {
        LodVertex vertices[SceneVertexCount];
        uint32 indices[SceneVertexCount];
        for (uint32 vertex = 0; vertex < SceneVertexCount; ++vertex) {
            vertices[vertex] = SceneVertex(vertex);
            indices[vertex] = vertex;
        }

        LodLayout layout;
        layout.texCoordChannels = SceneUvChannels;
        layout.colors = true;
        auto lod = mesh.renderData.lods.TryEmplaceBack(mesh.renderData.lods.GetAllocator());
        if (!lod || !WriteLod(*lod.Value(), bytes, Span<const LodVertex>(vertices),
                              Span<const uint32>(indices), layout)) {
            return false;
        }

        uint32 first = 0;
        for (const SceneSection& scene : SceneSections) {
            MeshRenderSection section;
            section.materialIndex = scene.slot;
            section.triangleCount = scene.triangles;
            section.firstIndex = scene.triangles == 0 ? 0 : first * 3;
            section.minVertex = scene.triangles == 0 ? 0 : first * 3;
            section.maxVertex = scene.triangles == 0 ? 0 : (first + scene.triangles) * 3 - 1;
            if (!lod.Value()->sections.TryPushBack(section)) {
                return false;
            }

            first += scene.triangles;
        }

        mesh.renderData.box = Box<double>(Vec3d(-1.0, -2.0, -3.0), Vec3d(11.0, 12.0, 13.0));
        mesh.negativeBoundsExtension = Vec3d(1.0, 0.0, 0.0);
        mesh.positiveBoundsExtension = Vec3d(0.0, 0.0, 2.0);
        return (!areaWeighted || AddAreaTables(*lod.Value())) && AddSockets();
    }

    static bool CopyTable(const math::WeightedAliasTable& table, MeshAliasTableData& out) noexcept {
        out.totalWeight = table.TotalWeight();
        return out.probabilities.TryAppend(table.Probabilities()) &&
               out.aliases.TryAppend(table.Aliases());
    }

    // 삼각형 넓이 표와 섹션 넓이 표다(쿠킹 처리기가 만드는 값과 같은 꼴 — MeshTools 시험이 그 값을
    // 본다).
    bool AddAreaTables(StaticMeshRenderLod& lod) noexcept {
        StaticMeshAreaSampling& sampling = lod.areaWeightedSampling;
        Array<float> sectionWeights(SceneAllocator());
        uint32 first = 0;
        for (const SceneSection& scene : SceneSections) {
            Array<float> weights(SceneAllocator());
            for (uint32 triangle = first; triangle < first + scene.triangles; ++triangle) {
                if (!weights.TryPushBack(TriangleArea(triangle))) {
                    return false;
                }
            }

            math::WeightedAliasTable table(SceneAllocator());
            auto added = sampling.sectionTriangles.TryEmplaceBack(SceneAllocator());
            if (!table.Build(weights.View()) || !added || !CopyTable(table, *added.Value()) ||
                !sectionWeights.TryPushBack(table.TotalWeight())) {
                return false;
            }

            first += scene.triangles;
        }

        math::WeightedAliasTable sections(SceneAllocator());
        return sections.Build(sectionWeights.View()).IsOk() &&
               CopyTable(sections, sampling.sections);
    }

    static float TriangleArea(uint32 triangle) noexcept {
        const float* a = SceneCorners[triangle][0];
        const float* b = SceneCorners[triangle][1];
        const float* c = SceneCorners[triangle][2];
        const Vec3 e1(b[0] - a[0], b[1] - a[1], b[2] - a[2]);
        const Vec3 e2(c[0] - a[0], c[1] - a[1], c[2] - a[2]);
        return Cross(e1, e2).Length() * 0.5f;
    }

    // 소켓 셋: 위치·회전(축마다 다른 각)·크기가 모두 다르다.
    bool AddSockets() noexcept {
        for (uint32 index = 0; index < SceneSocketCount; ++index) {
            auto name = names.TryIntern(SceneSocketNames[index]);
            auto added = mesh.sockets.TryEmplaceBack(SceneAllocator());
            if (!name || !added) {
                return false;
            }

            const auto step = static_cast<double>(index + 1);
            MeshSocket& socket = *added.Value();
            socket.name = name.Value();
            socket.relativeLocation = Vec3d(step, -2.0 * step, 0.5 * step);
            socket.relativeRotation = Rotator<double>(10.0 * step, 20.0 * step, -15.0 * step);
            socket.relativeScale = Vec3d(1.0 + step, 1.0, 0.5 * step);
        }

        return true;
    }

    SystemAllocator allocator;
    StaticMesh mesh;
    Array<uint8> bytes;
    NamePool names;
    bool ready = false;
};

// 장면 메시로 채운 인스턴스 칸이다. 시험이 칸을 고쳐도 된다(포트 실행 객체는 결합에만 쓴다).
struct StaticMeshSceneState {
    // allowedSlots·filters는 포트 칸(sectionFilter·filteredSockets)이다. withLod가 거짓이면 정점
    // 창을 열지 않는다(정점 없이 쿠킹한 메시 — 수 0).
    StaticMeshSceneState(const StaticMeshScene& scene, Span<const int32> allowedSlots = {},
                         Span<const String> filters = {}, bool withLod = true) noexcept
        : state(SceneAllocator()),
          runtime(SceneAllocator(), StaticMeshPortSettings(SceneAllocator())) {
        const StaticMeshRenderLod& lod = scene.mesh.renderData.lods[0];
        if (withLod) {
            auto opened = StaticMeshLodVertices::Open(scene.mesh.renderData, 0, scene.bytes.View());
            if (!opened) {
                return;
            }

            state.lod.Emplace(opened.Value());
        }

        state.renderLod = &lod;
        state.lodIndex = 0;
        state.lodCount = 1;
        state.meshValid = true;
        const StaticMeshPortSocketText text{"StaticMesh", AssetId{}, ObjectHandle{}};
        ready = StaticMeshPortFillSections(state, lod, allowedSlots, SceneAllocator()).IsOk() &&
                StaticMeshPortFillSockets(state, scene.mesh, const_cast<NamePool*>(&scene.names),
                                          filters, text)
                    .IsOk();
        StaticMeshPortFillBounds(state, scene.mesh);
        state.deltaSeconds = SceneDeltaSeconds;
    }

    // 이전 변환 previous로 한 번 채우고 옮긴 뒤 지금 변환 current로 채운다(앞 tick과 같은 차례).
    void SetTransforms(const Transform& previous, const Transform& current) noexcept {
        state.componentWorldTransform = previous;
        StaticMeshPortApplyTransforms(state);
        StaticMeshPortKeepPrevious(state);
        state.componentWorldTransform = current;
        StaticMeshPortApplyTransforms(state);
    }

    StaticMeshPortInstanceData state;
    StaticMeshPortRuntime runtime;
    bool ready = false;
};

// 서술의 함수 name이다(없으면 null).
inline const PlumePortFunction* SceneFunction(StringView name) noexcept {
    return PortFunction(static_mesh_port::Type, name);
}

// runtime으로 state를 결합한 name 함수를 rows 행으로 부른다(RunPortVm). World 시험은 효과
// 인스턴스에 붙인 실행 객체의 칸으로 부른다.
inline SceneVmResult RunPortFunction(const StaticMeshPortRuntime& runtime,
                                     StaticMeshPortInstanceData& state, StringView name,
                                     Span<const uint32> inputBits, int32 rows = 1) noexcept {
    return RunPortVm(static_mesh_port::Type, static_mesh_port::FunctionVersion, runtime, &state,
                     name, inputBits, rows);
}

// 장면 칸의 name 함수를 rows 행으로 부른다(RunPortFunction).
inline SceneVmResult RunSceneFunction(StaticMeshSceneState& scene, StringView name,
                                      Span<const uint32> inputBits, int32 rows = 1) noexcept {
    return RunPortFunction(scene.runtime, scene.state, name, inputBits, rows);
}

} // namespace rocks::engine_plume_static_mesh_test
