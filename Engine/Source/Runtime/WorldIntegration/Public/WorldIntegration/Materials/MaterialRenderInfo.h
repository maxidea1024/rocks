#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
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
    // desc.textures 칸마다 텍스처 에셋 id다(null이면 텍스처 없음 — 요청 실패 칸 포함). desc와 같은
    // 수명이다(Ready일 때만). UI 에셋 brush가 칸마다 자기 텍스처 기록을 잇는 데 쓴다(Docs/Design/
    // UiToolkit 41.16절 6항).
    Span<const AssetId> textureAssets;
    // textureAssets 칸마다 텍스처 요청 오류다(None이면 요청함 또는 원래 없는 칸). 요청이 실패한
    // 칸은 textureAssets가 null이고 여기 오류가 있다 — 장면은 그 텍스처 없이 그리고, UI 에셋
    // brush는 그 머티리얼을 Failed로 둔다(41.16절 6항). 수명은 textureAssets와 같다.
    Span<const ErrorCode> textureErrors;
};

} // namespace rocks
