#pragma once

#include <Core/Result.h>
#include <RenderData/RenderMaterialDesc.h>

// 머티리얼 렌더 캐시 항목의 상태·표시 값이다(Docs/Design/Renderer 23.7절 RS0b4b —
// MaterialRenderCache).
namespace rocks {

enum class MaterialRenderState : uint8 {
    // 에셋을 기다린다.
    Loading,
    // 참조 텍스처의 렌더 handle을 기다린다(텍스처 캐시가 Uploading·Ready·Failed·CpuPlaceholder가 될
    // 때까지).
    WaitingTextures,
    // 기술이 정해졌다(렌더러에 보낼 수 있다).
    Ready,
    // 로드·해석 실패다(장면은 null 머티리얼 — 엔진 기본 머티리얼로 대체된다).
    Failed
};

ROCKS_WORLDINTEGRATION_API const char* MaterialRenderStateName(MaterialRenderState state) noexcept;

// desc는 Ready일 때만 있고 그 항목이 지워질 때까지(마지막 Release·Shutdown) 유효하다. desc의
// artifact span은 캐시가 잡은 lease가 살린다(RenderMaterialDesc 수명 규칙).
struct MaterialRenderInfo {
    MaterialRenderState state = MaterialRenderState::Loading;
    ErrorCode error = ErrorCode::None;
    const render::RenderMaterialDesc* desc = nullptr;
};

} // namespace rocks
