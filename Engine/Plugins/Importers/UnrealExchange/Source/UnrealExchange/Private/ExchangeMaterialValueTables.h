#pragma once

#include <Core/Containers/Span.h>
#include <UnrealExchange/ExchangeSettings.h>

// 머티리얼 설정 번역의 UE enum 값 표다(Docs/Design/UnrealExchange 8.7절 7번 — EnumValue 멤버: UE 값
// 이름 → Rocks 열거자 이름, 빈 Rocks 이름은 Rocks에 없는 값). 머티리얼 인스턴스 trait override
// (UX4b2 4)가 같이 쓴다. UnrealExchange 모듈 안에서만 쓴다.
namespace rocks {

// UE EMaterialShadingModel → ShadingModelPreset.
Span<const ExchangeSettingRow> ExchangeShadingModelValues() noexcept;

// UE EBlendMode → BlendMode. BLEND_TranslucentColoredTransmittance는 Translucent로 옮기고,
// Substrate 프로젝트면 부르는 쪽이 ExchangeColoredTransmittanceMode로 바꾼다(8.8절 3번).
Span<const ExchangeSettingRow> ExchangeBlendModeValues() noexcept;

// Substrate 프로젝트에서만 뜻이 있는 UE 블렌드 모드와 그 Rocks 이름이다.
inline constexpr StringView ExchangeColoredTransmittanceBlend =
    "BLEND_TranslucentColoredTransmittance";
inline constexpr StringView ExchangeColoredTransmittanceMode = "TranslucentColoredTransmittance";

// UE EBlendableLocation → BlendableLocation.
Span<const ExchangeSettingRow> ExchangeBlendableLocationValues() noexcept;

} // namespace rocks
