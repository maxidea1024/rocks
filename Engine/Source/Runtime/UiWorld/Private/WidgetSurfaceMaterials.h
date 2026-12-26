#pragma once

#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <UiWorld/WidgetBlendMode.h>

namespace rocks::ui {

// 월드 위젯 면을 그리는 엔진 머티리얼의 고정 AssetId다(Docs/Design/UiToolkit 53.11.7절 UH6e3).
// 에셋은 `/Engine/Materials/Widgets`에 있고 원본과 임포트 명령은
// Engine/SourceArt/Materials/Widgets에 있다. `Engine/Config/EngineContent.json5`의 필수 항목이라
// 모든 쿠킹에 든다. 시험 UiWorld_WidgetSurfaceMaterialAssets가 이 상수와 그 표를 대조한다.
struct WidgetSurfaceMaterial {
    const char* path = nullptr;
    AssetId oneSided{};
    // 같은 머티리얼을 양면으로 그리는 인스턴스다.
    const char* twoSidedPath = nullptr;
    AssetId twoSided{};
};

// WidgetBlendMode 값 순서다.
inline constexpr WidgetSurfaceMaterial WidgetSurfaceMaterials[] = {
    {"/Engine/Materials/Widgets/M_WidgetOpaque",
     AssetId{Guid{0x37eeaf7a4f5a484dull, 0xa3c549a0a1d85f16ull}},
     "/Engine/Materials/Widgets/MI_WidgetOpaqueTwoSided",
     AssetId{Guid{0xc4f146b674884facull, 0xba7c6895357bcf84ull}}},
    {"/Engine/Materials/Widgets/M_WidgetMasked",
     AssetId{Guid{0x69c0cd348855452eull, 0x99ea46e18c499316ull}},
     "/Engine/Materials/Widgets/MI_WidgetMaskedTwoSided",
     AssetId{Guid{0x086360989b5b4f3cull, 0x8c64820adb0fbbceull}}},
    {"/Engine/Materials/Widgets/M_WidgetTranslucent",
     AssetId{Guid{0xb65158d25f9444c6ull, 0x9d670f92a4f3dc8bull}},
     "/Engine/Materials/Widgets/MI_WidgetTranslucentTwoSided",
     AssetId{Guid{0xc65fd368156e42f0ull, 0xab221b8d1e105ac6ull}}},
};

// 위 머티리얼이 읽는 파라미터 이름이다. 사용자가 건 머티리얼도 이 이름이면 같은 값을 받는다(UE는
// SlateUI·TintColorAndOpacity·OpacityFromTexture다). WidgetTexture는 색에 알파를 미리 곱한 값이다.
inline constexpr StringView WidgetTextureParameter = "WidgetTexture";
inline constexpr StringView WidgetTintParameter = "TintColorAndOpacity";
inline constexpr StringView WidgetOpacityParameter = "OpacityFromTexture";

constexpr AssetId WidgetSurfaceMaterialId(WidgetBlendMode mode, bool twoSided) noexcept {
    const WidgetSurfaceMaterial& material = WidgetSurfaceMaterials[static_cast<uint8>(mode)];
    return twoSided ? material.twoSided : material.oneSided;
}

} // namespace rocks::ui
