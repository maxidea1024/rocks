#pragma once

#include <Base/Types.h>
#include <Graphics/PipelineState.h>
#include <RenderData/RenderCustomDepth.h>
#include <RenderData/ViewCustomDepthSettings.h>
#include <RendererShaders/RendererShaderParameters.h>

// custom depth·stencil의 CPU 규칙이다(Docs/Design/Renderer 51.9.5절 PP6b — UE
// CustomDepthRendering.cpp). 켠 인스턴스를 장면과 따로 된 1표본 깊이·스텐실에 그리는 pass의 설정
// 검사, 순서, 파이프라인 상태, View 상수다. pass는 RendererGpu가 넣는다.
//
// 사용 예(RendererGpu):
//   const CustomDepthStencil stencil{CustomDepthWritesStencil(settings), batch.customStencilMask};
//   request.state.depthStencil = CustomDepthStencilState(stencil);
namespace rocks::render {

struct RenderView;

inline constexpr int32 MaxCustomDepthMode = 3;
inline constexpr int32 MaxCustomDepthOrder = 2;

// 범위 밖이면 이유(정적 문자열), 맞으면 null이다(mode 0–3, order 0–2).
ROCKS_RENDERER_API const char*
ValidateCustomDepthSettings(const ViewCustomDepthSettings& settings) noexcept;

// 스텐실도 쓰는가다(mode 3 — UE IsCustomDepthPassWritingStencil).
ROCKS_RENDERER_API bool CustomDepthWritesStencil(const ViewCustomDepthSettings& settings) noexcept;

// base pass 앞에 그리는가다(UE GetCustomDepthPassLocation). dbufferDecals는 그 view가 DBuffer
// decal을 쓰는가이고 order 2만 본다.
ROCKS_RENDERER_API bool CustomDepthBeforeBasePass(const ViewCustomDepthSettings& settings,
                                                  bool dbufferDecals) noexcept;

// 파이프라인마다 다른 스텐실 갈래다(기준 값은 그리기마다).
struct CustomDepthStencil {
    bool writes = false;
    RenderStencilMask mask = RenderStencilMask::Default;

    bool operator==(const CustomDepthStencil&) const noexcept = default;
};

// custom depth의 깊이·스텐실 상태다: 깊이 GreaterEqual 시험·쓰기, 스텐실은 writes일 때만 비교
// Always. Default는 통과한 픽셀만 바꾸고, 나머지 mask는 깊이 실패도 바꾼다. 쓰는 bit는
// Default·Mask255가 255, MaskN이 그 bit 하나다.
ROCKS_RENDERER_API graphics::DepthStencilState
CustomDepthStencilState(const CustomDepthStencil& stencil) noexcept;

// custom depth pass의 View 상수를 만든다: scene(그 view의 View 상수)에서 1표본으로 바꾸고,
// temporalAaJitter가 꺼진 TAA view면 jitter 없는 투영으로 바꾼다.
ROCKS_RENDERER_API void MakeCustomDepthViewConstants(const RenderView& view,
                                                     const ViewConstants& scene,
                                                     ViewConstants& out) noexcept;

} // namespace rocks::render
