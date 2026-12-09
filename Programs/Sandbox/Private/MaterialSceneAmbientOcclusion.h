#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>
#include <Renderer/AmbientOcclusion.h>
#include <Renderer/RenderView.h>

// 머티리얼 장면 self-test의 화면 AO 몫이다(Docs/Design/Renderer 30.4절 RS7c1·RS7c2·RS7c3). 장면 E
// Deferred·Forward+ view에 AO를 켠 프레임을 읽어 단계마다(SSAO setup·step·final, GTAO Combined·공간
// 필터·시간 필터·upsample) 앞 단계의 GPU 결과를 입력으로 CPU 참조와 대조하고, AO를 끈 앞 프레임
// 장면 색과 비교해 조명이 AO를 쓰는지 본다.
namespace sandbox {

// AO 프레임 하나의 readback이다(view bufferSize·계획 extent 그대로).
struct AmbientOcclusionFrameReadback {
    explicit AmbientOcclusionFrameReadback(rocks::Allocator& allocator) noexcept
        : depth(allocator), gbufferA(allocator), gbufferC(allocator), color(allocator),
          screen(allocator), gtaoCombined(allocator), gtaoFiltered(allocator),
          gtaoTemporal(allocator), velocity(allocator), stencil(allocator), hzb(allocator),
          setup{rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator)},
          step{rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator)} {
    }

    // 읽기를 모두 마쳤는가다.
    bool present = false;
    // 화면 AO가 있어야 하는가다(prepass 없는 Forward+ view는 AO가 없다 — 장면 색만 읽는다, 30.4절
    // RS7c2).
    bool screenExpected = true;
    // view(설정·투영·사각형·경로)와 계획이다.
    rocks::render::RenderView view;
    rocks::render::AmbientOcclusionPlan plan;
    // 현재 → 이전 clip(RenderViewResult — GTAO 시간 필터 재투영, 30.4절 RS7c3b)이다.
    rocks::Mat4d clipToPrevClip = rocks::Mat4d::Identity();
    // 깊이(깊이 plane float — D32FloatS8Uint), GBuffer A(RGB10A2Unorm — Deferred만), 장면
    // 색(RGBA16Float), 화면 AO(RGBA8Unorm)다.
    rocks::Array<rocks::uint8> depth;
    rocks::Array<rocks::uint8> gbufferA;
    // GBuffer C(RGBA8UnormSrgb — a가 머티리얼 AO, 선형 — Deferred만)다.
    rocks::Array<rocks::uint8> gbufferC;
    rocks::Array<rocks::uint8> color;
    rocks::Array<rocks::uint8> screen;
    // GTAO Combined·공간 필터·시간 필터 출력(RGBA8Unorm — gtao 계획만, 아니면 비어 있음)과
    // velocity(RG16Float — gtao 계획이고 velocity가 있는 view만, historyReset이면 비어 있음)다.
    rocks::Array<rocks::uint8> gtaoCombined;
    rocks::Array<rocks::uint8> gtaoFiltered;
    rocks::Array<rocks::uint8> gtaoTemporal;
    rocks::Array<rocks::uint8> velocity;
    // 장면 깊이의 스텐실 plane(texel마다 1 byte — decal 수신 bit, 30.5절 RS7d0)이다.
    rocks::Array<rocks::uint8> stencil;
    // furthest HZB mip 사슬(mip 0부터 이어 붙인 float)과 mip 0 크기다.
    rocks::Array<float> hzb;
    rocks::IntVec2 hzbSize;
    // setup(RGBA16Float)과 step(RGBA8Unorm) — [0] ½, [1] ¼(없는 level은 비어 있음)이다.
    rocks::Array<rocks::uint8> setup[2];
    rocks::Array<rocks::uint8> step[2];
};

// HZB mip 사슬(R16Float·R32Float)을 float로 읽는다. 실패하면 거짓이다.
bool ReadAmbientOcclusionHzb(rocks::graphics::Device& device,
                             rocks::graphics::TextureHandle texture,
                             rocks::graphics::PixelFormat format, rocks::IntVec2 size,
                             rocks::Array<float>& out) noexcept;

using AmbientOcclusionCheck = void (*)(bool condition, const char* what) noexcept;

// AO 프레임 하나를 대조한다. baselineColor는 AO를 끈 같은 장면·같은 view의 장면
// 색(RGBA16Float)이다. materialOcclusion이면 장면에 머티리얼 AO < 1(specular 0)인 표면이 있어 AO
// 결합을 확인한다: Deferred는 min(GBuffer AO, 화면 AO)라 화면 AO ≥ GBuffer AO인 픽셀이 기준과 bit
// 단위로 같고(30.4절 개정 121), Forward+는 곱이라 그 픽셀이 어두워진다(RS7c2). Forward+ 프레임의
// 머티리얼 AO는 materialMask(같은 카메라 Deferred 프레임의 GBuffer C)에서 읽는다(Deferred 프레임은
// nullptr). gtaoHistory는 같은 view의 직전 GTAO 프레임(그 시간 필터 출력이 이번 프레임 이력
// — 30.4절 RS7c3b)이고 nullptr면 이력이 없다(흰 1×1).
void CheckAmbientOcclusionFrame(const char* label, const AmbientOcclusionFrameReadback& frame,
                                const rocks::Array<rocks::uint8>& baselineColor,
                                bool materialOcclusion,
                                const rocks::Array<rocks::uint8>* materialMask,
                                const AmbientOcclusionFrameReadback* gtaoHistory,
                                rocks::Allocator& allocator, AmbientOcclusionCheck check) noexcept;

// 같은 카메라·같은 설정(1 level)의 Deferred·Forward+ 화면 AO를 비교한다(30.4절 RS7c2 — 두 경로
// 대조). GBuffer 법선과 깊이 재구성 법선이 거의 같은 픽셀만 본다.
void CheckAmbientOcclusionPaths(const char* label,
                                const AmbientOcclusionFrameReadback& deferredFrame,
                                const AmbientOcclusionFrameReadback& forwardFrame,
                                rocks::Allocator& allocator, AmbientOcclusionCheck check) noexcept;

} // namespace sandbox
