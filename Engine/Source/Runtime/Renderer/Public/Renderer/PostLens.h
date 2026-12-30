#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <RenderData/PostLensSettings.h>
#include <RenderData/ViewLensSettings.h>

// 렌즈·필름 효과의 설정 규칙과 내장 텍스처다(Docs/Design/Renderer 51.7절 PP4 — UE
// PostProcessTonemap.cpp·SceneView.cpp EndFinalPostprocessSettings). GPU pass는 PostLensGpu.h다.
namespace rocks::render {

struct PostSettings;
struct ViewDesc;

inline constexpr int32 MaxFringeQuality = 1;
inline constexpr int32 MaxLensFlareQuality = 3;
// 색수차 세기 상한 설정(%)의 최댓값이다.
inline constexpr float MaxFringePercent = 100.0f;
inline constexpr int32 MaxFilmGrainSequenceLength = 65536;
inline constexpr float MinDistortionLutPercentage = 0.25f;
inline constexpr float MaxDistortionLutPercentage = 100.0f;
inline constexpr float MaxPaniniDistance = 10.0f;
inline constexpr float MaxPaniniVerticalCompression = 10.0f;
// 이보다 작은 색수차 세기(%)는 끔이다(UE).
inline constexpr float MinFringeIntensity = 0.01f;

// 설정이 범위 안인지 본다. 범위 밖이면 이유(영어, 정적 문자열)를, 맞으면 null을 준다.
ROCKS_RENDERER_API const char* ValidateLensSettings(const ViewLensSettings& settings,
                                                    const PostLensSettings& lens) noexcept;

// view의 show flag와 품질 설정을 post.lens와 post.vignetteIntensity에 적용한다(UE
// FSceneView::EndFinalPostprocessSettings): 꺼진 효과의 세기가 0이 된다. postProcessing이 거짓이면
// 모두 끄고 tint는 1이다.
ROCKS_RENDERER_API void ResolveLensSettings(const ViewDesc& desc, bool postProcessing,
                                            PostSettings& post) noexcept;

// 장면 색 tint의 휘도다(자동 노출 전 배율이 곱한다 — UE FLinearColor::GetLuminance).
ROCKS_RENDERER_API float SceneColorTintLuminance(const PostLensSettings& lens) noexcept;

// 색수차가 빨강·초록 표본을 가운데 쪽으로 옮기는 배율이다. 꺼졌으면 둘 다 0이다.
struct FringeScales {
    float red = 0.0f;
    float green = 0.0f;
};

ROCKS_RENDERER_API FringeScales ComputeFringeScales(const PostLensSettings& lens) noexcept;

// 픽셀 하나가 덮는 밉 0 texel 수에 가장 가까운 밉이다(mips는 밉 수, 1 이상 — 하드웨어 밉 고르기와
// 같은 식이다).
ROCKS_RENDERER_API uint32 NearestMip(double texelsPerPixel, uint32 mips) noexcept;

// 화면 screen 픽셀에 펼친 texture 크기 텍스처에서 픽셀 하나에 가장 가까운 밉이다(mips는 밉 수, 1
// 이상).
ROCKS_RENDERER_API uint32 NearestScreenMip(IntVec2 texture, uint32 mips, IntVec2 screen) noexcept;

// 저작한 grain 텍스처가 없을 때 쓰는 내장 grain(이어 붙일 수 있는 RGBA8Unorm)이다.
inline constexpr int32 BuiltinFilmGrainSize = 128;
inline constexpr usize BuiltinFilmGrainBytes =
    static_cast<usize>(BuiltinFilmGrainSize) * static_cast<usize>(BuiltinFilmGrainSize) * 4;

// out(BuiltinFilmGrainBytes 이상)에 내장 grain을 쓴다. 늘 같은 무늬다. 작으면 거짓이다.
ROCKS_RENDERER_API bool MakeBuiltinFilmGrain(Span<uint8> out) noexcept;

// lens flare를 그리는가다(UE IsLensFlaresEnabled와 bloom 켬). post는 ResolveLensSettings를 거친
// 값이다.
ROCKS_RENDERER_API bool LensFlareEnabled(const PostSettings& post,
                                         const ViewLensSettings& settings) noexcept;

// lens flare가 읽는 축소 단(0 = 처리 해상도)이다. 품질이 높을수록 크다.
constexpr uint32 LensFlareSourceStage(int32 quality) noexcept {
    return static_cast<uint32>(MaxLensFlareQuality - (quality < 1 ? 1
                                                      : quality > MaxLensFlareQuality
                                                          ? MaxLensFlareQuality
                                                          : quality));
}

// 저작한 보케 텍스처가 없을 때 쓰는 내장 보케(가장자리가 부드럽고 테두리가 조금 밝은 원,
// RGBA8Unorm)다. 밉 0부터 1 × 1까지 이어서 쓴다.
inline constexpr int32 BuiltinBokehSize = 64;
inline constexpr uint32 BuiltinBokehMips = 7;
inline constexpr usize BuiltinBokehBytes =
    (64 * 64 + 32 * 32 + 16 * 16 + 8 * 8 + 4 * 4 + 2 * 2 + 1) * 4;

// out(BuiltinBokehBytes 이상)에 내장 보케의 밉 전체를 쓴다. 작으면 거짓이다.
ROCKS_RENDERER_API bool MakeBuiltinLensFlareBokeh(Span<uint8> out) noexcept;

} // namespace rocks::render
