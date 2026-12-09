#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>
#include <RenderBase/RenderHandle.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RenderView.h>
#include <Renderer/RendererGpu.h>

// 머티리얼 장면 self-test의 decal 몫이다(Docs/Design/Renderer 30.5절 RS7d2b·RS7d3b·RS7d4). 장면 E
// 두 view의 decal 없는 기준 프레임과 decal 셋을 더한 프레임, 화면 AO를 켠 기준 프레임과 AO decal을
// 더한 프레임을 읽는다.
// - Deferred: GBuffer A·B·C를 CPU 참조 블렌드(UE 블렌드 식 — Renderer/DecalRendering.h)와 대조한다.
// - Forward+: DBuffer A·B·C를 CPU 참조 블렌드와 대조하고, base pass가 적용한 장면 색 변화가
// Deferred
//   경로의 변화와 같은 범위인지 본다.
// 두 경로 모두 emissive decal 픽셀은 장면 색 차이가 emissive × pre-exposure × fading인지, 그
// 밖(decal 밖·수신 끔 인스턴스)은 기준과 bit 단위로 같은지, 깊이·스텐실은 두 프레임이 같은지 본다.
// AO decal(Deferred만)은 화면 AO가 기준 × lerp(1, AO, fading)인지, Forward+ 장면 색은 그대로인지
// 본다.
namespace sandbox {

// decal 프레임 하나의 readback이다(view bufferSize 그대로).
struct DecalFrameReadback {
    explicit DecalFrameReadback(rocks::Allocator& allocator) noexcept
        : color(allocator), depth(allocator), stencil(allocator), gbufferA(allocator),
          gbufferB(allocator), gbufferC(allocator), dbufferA(allocator), dbufferB(allocator),
          dbufferC(allocator), screenAmbientOcclusion(allocator) {
    }

    bool present = false;
    rocks::render::RenderView view;
    // RGBA16Float 장면 색, float 깊이(D32FloatS8Uint plane 0)와 스텐실(plane 1)이다.
    rocks::Array<rocks::uint8> color;
    rocks::Array<rocks::uint8> depth;
    rocks::Array<rocks::uint8> stencil;
    // Deferred: GBuffer A(RGB10A2)·B(RGBA8)·C(RGBA8 sRGB)다(Forward+는 비어 있다).
    rocks::Array<rocks::uint8> gbufferA;
    rocks::Array<rocks::uint8> gbufferB;
    rocks::Array<rocks::uint8> gbufferC;
    // Forward+ decal 프레임: DBuffer A(RGBA8 sRGB)·B·C(RGBA8)다(DBuffer decal이 없으면 비어 있다).
    rocks::Array<rocks::uint8> dbufferA;
    rocks::Array<rocks::uint8> dbufferB;
    rocks::Array<rocks::uint8> dbufferC;
    // 화면 AO(RGBA8 — R)다(화면 AO가 없는 view는 비어 있다).
    rocks::Array<rocks::uint8> screenAmbientOcclusion;
};

// export 자리 수(장면 색·깊이·GBuffer A·B·C·DBuffer A·B·C·화면 AO)다.
inline constexpr rocks::uint32 DecalExportCount = 9;

// decal 기준·decal 프레임 view의 pre-exposure다(1이 아니어야 emissive 식의 pre-exposure 곱을 본다).
inline constexpr float DecalTestPreExposure = 0.5f;

// view 출력의 decal 대조 텍스처를 export한다(없는 출력 — Forward+의 GBuffer, Deferred·기준
// 프레임의 DBuffer — 은 건너뛴다). 화면 AO는 withAmbientOcclusion일 때만 export한다(AO가 꺼진
// view들은 같은 1×1 흰 텍스처를 나눠 쓰므로 두 view가 모두 export하면 graph가 거부한다).
bool ExportDecalFrame(rocks::render::RenderGraph& graph,
                      const rocks::render::RendererSceneOutput& output, bool withAmbientOcclusion,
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

// 시험 decal 수다(종류마다 하나).
inline constexpr rocks::uint32 DecalTestSpecCount = 3;

// 장면 E 벽(world x = 600 cm, 카메라를 향함)에 걸친 decal 셋이다(겹치지 않는다 — 투영 축 X, 상자 반
// 두께 30 cm). 법선 decal은 벽이 상자 깊이 끝 쪽(local x 0.85 — fading 0.6)에 오게 둔다.
rocks::Span<const DecalTestSpec> DecalTestSpecs() noexcept;

// 수신 끔 cube(base color decal 상자 안, 벽 바로 앞 — 30.5절 RS7d0 RenderInstanceNoDecals)의 local
// → world다.
rocks::Mat4d DecalReceiveOffCube() noexcept;

// decal 프레임의 시험 광원 수와 광원이다(30.5절 개정 149): kind decal 상자 위에서 벽을 스치듯
// 비추는 점광원(그림자 없음, 감쇠 반경 안에 다른 decal 상자가 없다)이다. 시험은 base color·법선
// decal 위에 하나씩 두어 decal이 바꾼 반사율·법선이 장면 색을 경로 허용의 두 배보다 크게 바꾼다.
inline constexpr rocks::uint32 DecalTestLightCount = 2;
inline constexpr DecalTestKind DecalTestLightKinds[DecalTestLightCount] = {
    DecalTestKind::BaseColor, DecalTestKind::NormalRoughness};
rocks::render::RenderLightDesc DecalTestLight(DecalTestKind kind) noexcept;

// AO decal(TestContent M_DecalOcclusion — AO 0.25, RS7d4) 상자다(벽의 빈 자리, 다른 decal과 겹치지
// 않는다).
rocks::Mat4d AmbientOcclusionDecalBox() noexcept;

// AO decal 상자 안 벽 앞 수신 끔 cube(첫째와 같은 크기 — 30.5절 개정 148, AO stage 수신 스텐실)다.
rocks::Mat4d AmbientOcclusionReceiveOffCube() noexcept;

// capture decal 프레임의 반사 capture readback(30.5절 RS7d5)이다: 다시 찍은 capture slot의 mip 0
// 여섯 면(RGBA16Float, face × size × size), face 크기, capture 시점(world cm)이다.
struct CaptureDecalReadback {
    explicit CaptureDecalReadback(rocks::Allocator& allocator) noexcept : faces(allocator) {
    }

    rocks::Array<rocks::uint8> faces;
    rocks::uint32 size = 0;
    rocks::Vec3d position;
    bool present = false;
};

using DecalCheck = void (*)(bool condition, const char* what) noexcept;

// capture decal 두 프레임(decal 없음·decal 넷)을 대조한다(30.5절 RS7d5·개정 149): 모두 유한하다.
// decal 셋(DecalTestSpecs — AO decal은 Forward+ capture에 stage가 없어 넣지 않는다)의 보수 구마다
// 그 구만 가까운 texel의 바뀐 비율이 하한 이상이다(dbufferDecals 끔이면 base color·법선 구는 바뀐
// texel이 없다). 모든 구에서 필터 여유 각 밖은 꼬리 허용 안, 그 두 배 밖은 bit 단위로 같다.
void CheckCaptureDecalFrames(const char* label, const CaptureDecalReadback& baseline,
                             const CaptureDecalReadback& decals, bool dbufferDecals,
                             DecalCheck check) noexcept;

// Deferred view의 기준·decal 프레임을 대조한다(GBuffer decal — RS7d2b).
void CheckDecalFrames(const char* label, const DecalFrameReadback& baseline,
                      const DecalFrameReadback& decals, DecalCheck check) noexcept;

// Forward+ view의 기준·decal 프레임을 대조한다(DBuffer·Emissive decal — RS7d3b). deferredBaseline·
// deferredDecals는 같은 카메라 Deferred view의 두 프레임(base pass 적용 결과를 경로 사이로
// 대조)이다. dbufferDecals는 렌더러 설정 render.dbuffer다(끔이면 DBuffer가 없고 base color·법선
// decal 픽셀이 기준과 같아야 한다).
void CheckForwardDecalFrames(const char* label, const DecalFrameReadback& baseline,
                             const DecalFrameReadback& decals,
                             const DecalFrameReadback& deferredBaseline,
                             const DecalFrameReadback& deferredDecals, bool dbufferDecals,
                             DecalCheck check) noexcept;

// AO 기준·AO decal 프레임을 대조한다(RS7d4 — Deferred 화면 AO에 곱, Forward+는 그리지 않는다).
void CheckAmbientOcclusionDecalFrames(const char* label, const DecalFrameReadback& baseline,
                                      const DecalFrameReadback& decals,
                                      const DecalFrameReadback& forwardBaseline,
                                      const DecalFrameReadback& forwardDecals,
                                      DecalCheck check) noexcept;

} // namespace sandbox
