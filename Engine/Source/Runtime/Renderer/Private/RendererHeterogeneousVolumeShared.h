// 이종 볼륨 GPU pass 파일들이 같이 쓰는 도구다(Renderer 내부 — RendererHeterogeneousVolume.cpp와
// RendererHeterogeneousVolumeVoxelGrid.cpp, Docs/Design/Renderer 47.5b절·47.5f절 HV7b1): 단일 산란
// 쓰는 자원의 이름, R32Uint 버퍼, 묶음 수, 볼륨 pass 상수다.
#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Graphics/ShaderCode.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/HeterogeneousVolume.h>
#include <RendererShaders/RendererShaderParameters.h>

namespace rocks::render {

struct RenderView;

// 격자 래스터 CS가 쓰는 버퍼다(47.5f절 HV7b1): top, indirection, bottom 할당자, 소멸, 발광, 산란,
// raster tile, tile 할당자.
inline constexpr const char* HeterogeneousVolumeVoxelGridOutputs[] = {
    HeterogeneousVolumeGridTopOutputName,
    HeterogeneousVolumeGridIndirectionOutputName,
    HeterogeneousVolumeGridBottomAllocatorOutputName,
    HeterogeneousVolumeGridExtinctionOutputName,
    HeterogeneousVolumeGridEmissionOutputName,
    HeterogeneousVolumeGridScatteringOutputName,
    HeterogeneousVolumeGridRasterTilesOutputName,
    HeterogeneousVolumeGridRasterTileAllocatorOutputName};

// R32Uint 버퍼의 읽기·쓰기 view다(47.5e절 HV6b — AVSM list·view 버퍼, 47.5f절 격자 buffer).
struct HeterogeneousVolumeUintBuffer {
    GraphBufferView read;
    GraphBufferView write;
};

// 원소 count개(0이면 1) R32Uint 버퍼를 만든다(ShaderRead·ShaderWrite).
Result<HeterogeneousVolumeUintBuffer>
CreateHeterogeneousVolumeUintBuffer(RenderGraph& graph, uint64 count, const char* name) noexcept;

// 단일 산란 dispatch의 view 몫이다(47.5d절 HV5 — hvView·hvFeatures).
struct HeterogeneousVolumeDispatchFlags {
    int32 downsampleFactor = 1;
    bool offline = false;
    bool velocity = false;
};

// 묶음 수다(올림 — HeterogeneousVolumeGroupSize).
uint32 HeterogeneousVolumeGroups(int32 size) noexcept;

// 볼륨 하나의 pass 상수다(47.5b절 — translated world 행렬·상위 위치, local bounds, 해상도, step).
// hvGrid*는 0이다(격자 래스터만 채운다).
HeterogeneousVolumeConstants MakeHeterogeneousVolumeConstants(
    const HeterogeneousVolumeViewItem& item, const HeterogeneousVolumeSettings& settings,
    const RenderView& view, HeterogeneousVolumeLightingCache mode,
    const HeterogeneousVolumeDispatchFlags& flags, bool holdout) noexcept;

} // namespace rocks::render
