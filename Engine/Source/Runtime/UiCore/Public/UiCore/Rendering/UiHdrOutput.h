#pragma once

#include <Core/Result.h>

namespace rocks::ui {

// HDR 화면에 창을 낼 때의 스왑체인 부호화다(Docs/Design/Renderer 51.8.17절).
enum class UiHdrEncoding : uint8 {
    // PQ 곡선·Rec.2020 원색, 10 bit. 게임 창이 쓴다.
    Hdr10,
    // 선형 sRGB 원색, float(1 = 80 nit). 에디터 창이 쓴다.
    ScRgb,
    Count
};

// UI 색의 신호를 빛으로 바꾸는 곡선이다(UE r.HDR.UI.CompositeEOTF).
enum class UiHdrTransfer : uint8 {
    // 2.4제곱.
    Gamma24,
    // sRGB 곡선. SDR 창과 색이 같다.
    Srgb,
    Count
};

// 비치는 UI와 장면을 섞는 방법이다(UE r.HDR.UI.CompositeBlend).
enum class UiHdrBlend : uint8 {
    // 눈이 느끼는 밝기에 가까운 값(1 ÷ 2.4제곱)에서 섞는다.
    Perceptual,
    // 빛의 양에서 섞는다. UI 뒤의 장면은 UI보다 지나치게 밝지 않게 누른다.
    Linear,
    Count
};

// 창을 HDR 화면에 내는 설정이다. enabled여도 창이 놓인 화면의 HDR이 꺼져 있거나 창이 HDR 색 공간을
// 받지 않으면 그 창은 SDR로 나온다.
struct UiHdrOutputSettings {
    bool enabled = false;
    UiHdrEncoding encoding = UiHdrEncoding::Hdr10;
    // 장면 색 1.0의 휘도(nit)다.
    float paperWhiteNits = 203.0f;
    // UI 흰색의 휘도(nit)와 거기에 곱하는 배율이다.
    float uiNits = 203.0f;
    float uiLevel = 1.0f;
    UiHdrTransfer transfer = UiHdrTransfer::Gamma24;
    UiHdrBlend blend = UiHdrBlend::Perceptual;

    bool operator==(const UiHdrOutputSettings&) const noexcept = default;
};

// settings를 쓸 수 있는 값으로 고친다: 꺼져 있으면 나머지를 기본값으로 둔다(꺼진 동안 값이 바뀌어도
// 창을 다시 그리지 않는다). 실패: 모르는 값, 유한하지 않은 값, 0 이하의 휘도, 음수 배율은
// InvalidArgument다.
ROCKS_UICORE_API Result<UiHdrOutputSettings>
NormalizeUiHdrOutput(const UiHdrOutputSettings& settings) noexcept;

} // namespace rocks::ui
