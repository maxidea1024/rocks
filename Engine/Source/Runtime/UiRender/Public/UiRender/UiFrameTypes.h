#pragma once

#include <RenderBase/RenderHandle.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/Rendering/UiDrawTypes.h>
#include <UiCore/Rendering/UiMaterial.h>
#include <UiCore/Rendering/UiSceneRecord.h>

namespace rocks::ui {

// 명령 하나가 읽는 텍스처다. 게임 lane이 복사할 때 UiTextureId를 렌더 handle로 바꾼 값이다.
struct UiFrameTexture {
    render::RenderHandle handle{};
    UiTextureSampling sampling = UiTextureSampling::Image;
    // 부호화된 값을 담은 감마 렌더 타깃이다(53.8절 4항 — UI_SOURCE_GAMMA 셰이더로 읽는다).
    bool gammaSource = false;
    // UI 밖에서 만든 텍스처다(LaneUiRenderer::RegisterExternalTexture). 같은 그래프의 앞 pass가
    // 썼을 수 있다.
    bool external = false;
};

// 프레임 arena에 복사한 그리기 묶음 하나다(UiCore DrawBatch의 복사본). textures는 commands와 같은
// 길이이고 resource가 없는 명령은 빈 handle이다.
struct UiFrameBatch {
    Span<const DrawVertex> vertices;
    Span<const uint32> indices;
    Span<const DrawCommand> commands;
    Span<const UiFrameTexture> textures;
    // 유리 명령 값이다(DrawBatch::Glass의 복사본 — DrawCommand::glassIndex).
    Span<const GlassDraw> glass;
    // stencil clip zone이다(DrawBatch::ClipZones의 복사본 — DrawCommand::clipZoneFirst·
    // clipZoneCount, Docs/Design/UiToolkit 45.7절 SH-F4).
    Span<const ClipZone> clipZones;
};

// 대상 앞의 표면·장면 pass 하나다(UiSurfacePass의 복사본). scenes는 프레임 arena로 옮긴 장면
// packet이다.
struct UiFramePass {
    UiSurfacePassKind kind = UiSurfacePassKind::Retained;
    render::RenderHandle target{};
    // target의 혼합 공간이다(그 렌더 타깃의 형식 — 53.8절 1항).
    UiTargetBlendSpace blendSpace = UiTargetBlendSpace::Gamma;
    uint32 width = 0;
    uint32 height = 0;
    LinearColor clear{0, 0, 0, 0};
    UiFrameBatch content;
    Span<UiSceneRecord> scenes;
    // Blur pass의 원본 타깃(같은 묶음 앞 Retained pass의 타깃)과 σ(타깃 화소)다.
    render::RenderHandle source{};
    float sigma = 0.0f;
};

// 그리기 대상 하나다. window가 비었으면 renderTarget(오프스크린)에 그린다. surfacesOnly면 둘 다
// 없고 passes만 그린다(UiDrawBuffer::AddSurfaces).
struct UiFrameTarget {
    UiWindowSurfaceId window{};
    render::RenderHandle renderTarget{};
    // renderTarget의 혼합 공간이다(창은 렌더러를 연 형식이 정한다).
    UiTargetBlendSpace blendSpace = UiTargetBlendSpace::Gamma;
    uint32 width = 0;
    uint32 height = 0;
    bool surfacesOnly = false;
    LinearColor clear{0, 0, 0, 1};
    UiFrameBatch batch;
    Span<UiFramePass> passes;
    // 머티리얼 시간이다(UiDrawBuffer::MaterialTime의 복사 — 이 대상의 표면·장면 batch에도 쓴다).
    UiMaterialTime materialTime;
};

} // namespace rocks::ui
