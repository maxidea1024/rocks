#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks::material {
struct SubsurfaceProfileSettings;
} // namespace rocks::material

// subsurface profile atlas 행 계산이다(Docs/Design/Renderer 32.6.1·32.6.5절 RS9b1b2, UE
// FSubsurfaceProfileTexture::CreateTexture — SubsurfaceProfile.cpp:482–660, 커널·투과 profile —
// BurleyNormalizedSSS.cpp:57–218). atlas는 행마다 profile 하나(행 0 기본 사람 피부)이고 열 배치는
// Engine/Shaders/Shared/SubsurfaceProfileLayout.h다. CPU가 만들고(UE와 같다) 시험 기준도 이 값이다.
//
// 계산 순서와 정밀도는 UE와 같다: float 식은 float, FVector(double)를 거치는 곳(커널 가중의 곱,
// 커널 합·정규화, 투과 단위 역수)은 double이다. 양자화는 UE처럼 (uint16)(값 × 65535.996)
// 잘라내기다. UE와 다른 점: 양자화 전에 값을 [0, 1]로 자른다(UE는 범위 밖 값의 float→uint16 변환이
// 정의되지 않는다 — 정상 범위 profile에서는 같은 값).
//
// 사용 예:
//   uint16 row[SubsurfaceAtlasRowValues];
//   REQUIRE(BuildSubsurfaceProfileRow(settings, SubsurfaceSamplingChannel::MaxMeanFreePath,
//                                     SubsurfaceAtlasEncoding::Unorm16, row));
namespace rocks::render {

// 행 하나의 uint16 값 수다(texel 66개 × RGBA — Shared 배치의 SubsurfaceAtlasWidth × 4).
inline constexpr usize SubsurfaceAtlasRowValues = 66 * 4;

// 표면 albedo·DMFP 열의 a 채널에 넣을 채널을 고르는 기준이다(UE
// r.SSProfilesSamplingChannelSelection — 설정 render.subsurface.profile.sampling_channel).
enum class SubsurfaceSamplingChannel : uint8 {
    // DMFP가 가장 큰 채널(UE 0).
    MaxDiffuseMeanFreePath = 0,
    // MFP가 가장 큰 채널(UE 1 — 기본).
    MaxMeanFreePath = 1,
};

// atlas 텍스처 형식에 맞춘 값 인코딩이다.
enum class SubsurfaceAtlasEncoding : uint8 {
    // RGBA16Unorm: 양자화한 uint16 그대로.
    Unorm16 = 0,
    // RGBA16Float(Unorm을 표본·선형 필터할 수 없는 장치): 같은 uint16 × 1/65535를 half(RTNE)로(UE
    // SubsurfaceProfile.cpp:633–643).
    Float16 = 1,
};

// settings(업그레이드 뒤 값)의 atlas 행 하나를 out에 쓴다(texel 순 RGBA). out 크기가
// SubsurfaceAtlasRowValues가 아니면 InvalidArgument이고 out을 바꾸지 않는다.
ROCKS_RENDERER_API Result<void>
BuildSubsurfaceProfileRow(const material::SubsurfaceProfileSettings& settings,
                          SubsurfaceSamplingChannel channel, SubsurfaceAtlasEncoding encoding,
                          Span<uint16> out) noexcept;

} // namespace rocks::render
