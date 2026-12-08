#pragma once

#include <Graphics/PipelineState.h>
#include <RenderBase/RenderHandle.h>
#include <RenderData/MaterialEnums.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/Rendering/UiMaterial.h>

// UI 머티리얼 pass의 그리기 값이다(Docs/Design/UiToolkit 41.11절 b3b). UiLaneRenderer가 머티리얼
// 명령을 그릴 때 쓰고, 시험이 표·배치를 직접 확인한다.
namespace rocks::ui {

// 머티리얼을 그리는 대상의 종류다(41.11절 10항 블렌드 표).
enum class UiMaterialTargetKind : uint8 {
    // 창·장면 batch다(straight alpha 대상 — UE GetMaterialBlendState 그대로).
    Window,
    // 보관 표면·오프스크린 대상이다(premultiplied로 합성된다).
    Offscreen
};

// 블렌드 모드와 대상 종류의 색 대상 블렌드다(41.11절 10항 표). 창은 UE GetMaterialBlendState와
// 같고, 오프스크린 Opaque·Masked는 Translucent 식, Additive는 대상 알파를 유지한다(One·One /
// Zero·One). 표에 없는 모드(TranslucentColoredTransmittance)는 UE처럼 Opaque로 본다.
//
// 사용 예:
//   desc.blend[0] = UiMaterialBlend(row.state.blendMode, UiMaterialTargetKind::Offscreen);
ROCKS_UIRENDER_API graphics::ColorTargetBlend UiMaterialBlend(BlendMode mode,
                                                              UiMaterialTargetKind target) noexcept;

// UiMaterial.rsf UiMaterialConstants다(루트 상수 96 byte — float4 여섯, 41.11절 b3b 9항).
struct UiMaterialConstants {
    // 픽셀 → clip 변환(xy 배율, zw 이동)이다.
    Vec4 screen;
    // 대상 크기와 그 역수(폭, 높이, 1/폭, 1/높이)다.
    Vec4 target;
    // (time, realTime, deltaTime, 0)이다.
    Vec4 time;
    // RoundedBox 모양: (0, 외곽선 두께, 상자 로컬 크기 x, y)다.
    Vec4 params;
    // RoundedBox 모양의 모서리 반경이다.
    Vec4 radii;
    // RoundedBox 모양의 외곽선 색(linear)이다.
    LinearColor outline;
};

// UiMaterialConstants의 byte 수다(파이프라인 drawConstantBytes — 셰이더 선언과 같아야 한다).
inline constexpr uint32 UiMaterialConstantBytes = 96;
static_assert(sizeof(UiMaterialConstants) == UiMaterialConstantBytes,
              "UiMaterialConstants must match UiMaterial.rsf");

// 명령 하나의 루트 상수를 만든다. screen은 대상의 픽셀 → clip 변환, width·height는 대상 크기(0이
// 아니다)다. 둥근 상자 값은 command.roundedBox일 때만 채운다(아니면 0).
ROCKS_UIRENDER_API UiMaterialConstants MakeUiMaterialConstants(const Vec4& screen, uint32 width,
                                                               uint32 height,
                                                               const UiMaterialTime& time,
                                                               const DrawCommand& command) noexcept;

// 머티리얼 텍스처 렌더 handle 상태다(UiMaterialContext::textureState hook — 41.11절 b3b 1항). 표에
// 없는 handle(StaleHandle 등 조회 실패)은 Failed다.
ROCKS_UIRENDER_API render::RenderResourceState
UiMaterialTextureState(const render::RenderHandleTable& handles,
                       render::RenderHandle texture) noexcept;

} // namespace rocks::ui
