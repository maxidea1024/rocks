// 이종 볼륨 GPU pass 파일들이 같이 쓰는 도구다(Renderer 내부 — RendererHeterogeneousVolume.cpp와
// RendererHeterogeneousVolumeVoxelGrid.cpp, Docs/Design/Renderer 47.5b절·47.5f절 HV7b1): 단일 산란
// 이름 표, R32Uint 버퍼, 묶음 수, 볼륨 pass 상수다.
#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Graphics/ShaderCode.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/HeterogeneousVolume.h>
#include <RendererShaders/RendererShaderParameters.h>

namespace rocks::render {

struct RenderView;

// 단일 산란 CS의 파이프라인 이름 표다(메시 pass 이름에서 skin slot이 광원 번호 목록, 쓰기 slot
// 0–3이 휘도·holdout·velocity·Beer 카메라 텍스처).
graphics::PipelineBindingNames HeterogeneousVolumeBindingNames() noexcept;

// 격자 래스터 CS의 이름 표다(47.5f절 HV7b1 — 단일 산란 이름에서 쓰기 텍스처를 비우고 쓰기 버퍼
// slot 0–7이 top·indirection·bottom 할당자·소멸·발광·산란·raster tile·tile 할당자).
graphics::PipelineBindingNames HeterogeneousVolumeVoxelGridBindingNames() noexcept;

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
