#pragma once

#include <Core/Containers/SlotArray.h>

namespace rocks::ui {

// 렌더러가 발급하는 텍스처 id다(UE FSlateResourceHandle, Docs/Design/UiToolkit 18.3절). slot과
// 세대를 담은 불투명 값이고, 크기를 바꿔도 같은 id가 유지된다. 그리기 명령의 resource가 이것이다.
using UiTextureId = SlotHandle;

// 텍스처가 없다는 표지다.
inline constexpr UiTextureId NoUiTexture{};

// UI 텍스처의 픽셀 형식이다. 글리프 cache 세 형식(Alpha R8·Color BGRA8 sRGB·거리장 RGBA8)과
// 이미지(RGBA8 sRGB)·렌더 타깃(혼합 공간에 따라 RGBA8·RGBA8 sRGB — UiTargetBlendSpace)을 덮는다.
// R16Float는 유리 임의 모양의 부호 거리장 페이지다(half float 한 채널, Docs/Design/UiToolkit 43.8절
// 1 — 유리 셰이더만 읽고 sampling 뜻은 쓰지 않는다). External은 렌더러 밖 주인이 만든 텍스처를 이은
// 것이고 (쿠킹 텍스처 에셋 — 41.16절 5항) 형식· mip은 그 장치 텍스처가 정한다. CreateTexture는
// External을 받지 않는다.
enum class UiTextureFormat : uint8 {
    Rgba8Srgb,
    Bgra8Srgb,
    Rgba8,
    R8,
    R16Float,
    External
};

// 텍스처를 쓰는 방식이다. 렌더 타깃은 그리기 대상과 렌더 타깃 읽기(보관 표면·viewport·post
// buffer)에 쓰고, 갱신 텍스처는 UpdateTexture로 내용 전체를 바꾼다.
enum class UiTextureUsage : uint8 {
    Static,
    Dynamic,
    RenderTarget
};

// 렌더 타깃이 반투명 색을 섞는 공간이다(Docs/Design/UiToolkit 53.8절, UE Slate). 렌더 타깃 형식이
// 이 값을 정한다(UiRenderTargetFormat).
enum class UiTargetBlendSpace : uint8 {
    // sRGB로 부호화한 값끼리 섞는다(창·보관 표면·캡처 — UE 창과 SRetainerWidget). 타깃에는 부호화한
    // byte가 그대로 들어간다.
    Gamma,
    // 선형 값끼리 섞는다(월드 위젯·3D 장면 — UE UWidgetComponent 기본). 장치가 sRGB로 바꿔 담는다.
    Linear
};

// 셰이더가 텍스처를 읽는 방식이다. 둥근 상자가 아닌 명령의 셰이더는 이것으로 정해진다.
enum class UiTextureSampling : uint8 {
    // 직선 알파 색이다(이미지·컬러 글리프·장면).
    Image,
    // R을 덮임률로 읽어 정점 색 알파에 곱한다(회색조 글리프, 쿠킹한 Alpha·DistanceFieldFont
    // 텍스처).
    Mask,
    // 알파를 미리 곱한 색이다(투명 바탕에 그린 보관 표면).
    Premultiplied,
    // A만 덮임률로 읽어 정점 색 알파에 곱한다(정점 rgb 그대로 — 모양 그림자 마스크, Docs/Design/
    // UiToolkit 45.6절 6항).
    AlphaMask,
    // 한 채널 회색 그림이다. R을 rgb 셋에 쓰고 알파는 1이다(쿠킹한 Grayscale 텍스처).
    Grayscale
};

struct UiTextureDesc {
    uint32 width = 0;
    uint32 height = 0;
    UiTextureFormat format = UiTextureFormat::Rgba8Srgb;
    UiTextureUsage usage = UiTextureUsage::Static;
    UiTextureSampling sampling = UiTextureSampling::Image;
    // 초기 픽셀의 GPU 업로드 완료를 조회할 정적 텍스처에만 지정한다.
    bool trackInitialUpload = false;
};

// 텍스처 안의 사각형이다(texel, 왼쪽 위 원점 — UiRenderer::UpdateTextureRegion).
struct UiTextureRegion {
    uint32 x = 0;
    uint32 y = 0;
    uint32 width = 0;
    uint32 height = 0;

    bool operator==(const UiTextureRegion&) const noexcept = default;
};

// 그 혼합 공간의 렌더 타깃 형식이다.
inline constexpr UiTextureFormat UiRenderTargetFormat(UiTargetBlendSpace space) noexcept {
    return space == UiTargetBlendSpace::Gamma ? UiTextureFormat::Rgba8 : UiTextureFormat::Rgba8Srgb;
}

// 렌더 타깃이 가질 수 있는 형식인지다(두 혼합 공간의 형식뿐이다).
inline constexpr bool IsUiRenderTargetFormat(UiTextureFormat format) noexcept {
    return format == UiTextureFormat::Rgba8 || format == UiTextureFormat::Rgba8Srgb;
}

// 형식 한 픽셀의 byte 수다. External은 UI가 픽셀을 다루지 않으므로 0이다.
inline constexpr uint32 UiTextureBytesPerPixel(UiTextureFormat format) noexcept {
    switch (format) {
    case UiTextureFormat::R8:
        return 1u;
    case UiTextureFormat::R16Float:
        return 2u;
    case UiTextureFormat::External:
        return 0u;
    case UiTextureFormat::Rgba8Srgb:
    case UiTextureFormat::Bgra8Srgb:
    case UiTextureFormat::Rgba8:
        return 4u;
    }

    // 범위 밖 값은 형식이 아니다(byte 수 없음).
    return 0u;
}

} // namespace rocks::ui
