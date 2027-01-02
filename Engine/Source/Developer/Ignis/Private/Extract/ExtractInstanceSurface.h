#pragma once

#include "../Material/BakeSupplyInstance.h"
#include "../Material/BakeSupplyMesh.h"

#include <IgnisCore/Scene/BakeSurfaceSampling.h>
#include <MaterialSchema/MaterialParameterMetadata.h>

namespace rocks {

struct BakeInstanceSurface;
struct BakeScene;
class NuggetKeyWriter;
struct StaticMeshBuildResult;

} // namespace rocks

namespace rocks::bake_extract {

struct ExtractState;
struct InstanceRecord;
struct MaterialRecord;

// 인스턴스 공간 표면 하나가 읽는 기하와 인스턴스 값이다(Docs/Design/Ignis 14.9.9절 "인스턴스 값").
// 평가와 캐시 키가 같은 것을 쓴다.
struct InstanceSurfaceInput {
    BakeSurfaceSampling sampling = BakeSurfaceSampling::Grid;
    // 격자 한 변(texel) 또는 메시 정점 수다.
    uint32 size = 0;
    // ExtractState::meshes 번호와 LOD, 그 빌드 결과다(빌린다).
    uint32 mesh = 0;
    uint32 lod = 0;
    const StaticMeshBuildResult* built = nullptr;
    // section의 삼각형이다(번호는 메시 전체 번호).
    uint32 firstTriangle = 0;
    uint32 triangleCount = 0;
    // 제약 뒤 라이트맵 UV 채널이다.
    uint32 lightmapChannel = 0;
    bake_material::BakeSupplyInstance instance;
};

// surface(scene.instanceSurfaces의 원소)의 입력이다. AssembleScene 뒤에 부른다.
//
// 예:
//   const InstanceSurfaceInput input = InstanceSurfaceInputOf(state, scene, surface);
InstanceSurfaceInput InstanceSurfaceInputOf(const ExtractState& state, const BakeScene& scene,
                                            const BakeInstanceSurface& surface) noexcept;

// record의 번역이 읽는 custom primitive data의 번호다(BakeMaterialScan::customPrimitiveData).
// 번역이 없으면(Volume) 0이다.
uint64 CustomPrimitiveDataReadsOf(const ExtractState& state, const MaterialRecord& record) noexcept;

// values에서 reads의 번호만 작은 번호부터 쓴다. 읽는 번호는 머티리얼의 요약이 정하므로 따로 쓰지
// 않는다. reads가 0이면 아무것도 쓰지 않는다.
void WriteCustomPrimitiveData(
    NuggetKeyWriter& writer, uint64 reads,
    const float (&values)[material::MaxCustomPrimitiveDataFloats]) noexcept;

// 인스턴스 하나의 공급 값이다.
bake_material::BakeSupplyInstance SupplyInstanceOf(const ExtractState& state,
                                                   const InstanceRecord& record) noexcept;

// 빌드 결과의 배열을 빌린다. lightmapChannel은 제약 뒤 라이트맵 UV 채널이다.
bake_material::BakeSupplyMesh SupplyMeshOf(const StaticMeshBuildResult& built,
                                           uint32 lightmapChannel) noexcept;

} // namespace rocks::bake_extract
