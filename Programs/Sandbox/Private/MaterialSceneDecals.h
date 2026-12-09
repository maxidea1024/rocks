#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>
#include <RenderBase/RenderHandle.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RenderView.h>
#include <Renderer/RendererGpu.h>

// 머티리얼 장면 self-test의 decal 몫이다(Docs/Design/Renderer 30.5절 RS7d2b). 장면 E Deferred
// view의 decal 없는 기준 프레임과 decal 셋을 더한 프레임을 읽어 GBuffer A·B·C를 CPU 참조 블렌드(UE
// 블렌드 식 — Renderer/DecalRendering.h)와 대조하고, emissive decal 픽셀은 장면 색 차이가 emissive
// × pre-exposure × opacity인지, 그 밖(decal 밖·수신 끔 인스턴스)은 기준과 bit 단위로 같은지 본다.
namespace sandbox {

// decal 프레임 하나의 readback이다(view bufferSize 그대로).
struct DecalFrameReadback {
    explicit DecalFrameReadback(rocks::Allocator& allocator) noexcept
        : color(allocator), depth(allocator), stencil(allocator), gbufferA(allocator),
          gbufferB(allocator), gbufferC(allocator) {
    }

    bool present = false;
    rocks::render::RenderView view;
    // RGBA16Float 장면 색, float 깊이(D32FloatS8Uint plane 0)와 스텐실(plane 1), GBuffer A
    // (RGB10A2)·B(RGBA8)·C(RGBA8 sRGB)다.
    rocks::Array<rocks::uint8> color;
    rocks::Array<rocks::uint8> depth;
    rocks::Array<rocks::uint8> stencil;
    rocks::Array<rocks::uint8> gbufferA;
    rocks::Array<rocks::uint8> gbufferB;
    rocks::Array<rocks::uint8> gbufferC;
};

// export 자리 수(장면 색·깊이·GBuffer A·B·C)다.
inline constexpr rocks::uint32 DecalExportCount = 5;

// Deferred view 출력의 decal 대조 텍스처를 export한다.
bool ExportDecalFrame(rocks::render::RenderGraph& graph,
                      const rocks::render::RendererSceneOutput& output,
                      rocks::render::RenderHandle (&exported)[DecalExportCount]) noexcept;

// export를 읽는다(실패하면 present 거짓 — 이유를 출력한다).
void ReadDecalFrame(rocks::graphics::Device& device, rocks::render::RenderHandleTable& handles,
                    const rocks::render::RendererGpu& gpu,
                    const rocks::render::RenderHandle (&exported)[DecalExportCount],
                    DecalFrameReadback& out) noexcept;

// 시험 decal 종류다(TestContent M_DecalBaseColor·M_DecalNormalRoughness·M_DecalEmissive).
enum class DecalTestKind : rocks::uint8 {
    BaseColor,
    NormalRoughness,
    Emissive
};

struct DecalTestSpec {
    DecalTestKind kind = DecalTestKind::BaseColor;
    rocks::Mat4d decalToWorld;
};

// 장면 E 벽(world x = 600 cm, 카메라를 향함)에 걸친 decal 셋이다(겹치지 않는다 — 투영 축 X, 상자 반
// 두께 30 cm).
rocks::Span<const DecalTestSpec> DecalTestSpecs() noexcept;

// 수신 끔 cube(첫 decal 상자 안, 벽 바로 앞 — 30.5절 RS7d0 RenderInstanceNoDecals)의 local →
// world다.
rocks::Mat4d DecalReceiveOffCube() noexcept;

using DecalCheck = void (*)(bool condition, const char* what) noexcept;

// 기준·decal 프레임을 대조한다.
void CheckDecalFrames(const char* label, const DecalFrameReadback& baseline,
                      const DecalFrameReadback& decals, rocks::Allocator& allocator,
                      DecalCheck check) noexcept;

} // namespace sandbox
