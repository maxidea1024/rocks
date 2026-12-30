#include <Core/Diagnostics/Log.h>
#include <MaterialRuntime/MaterialFormatTier.h>

// 형식 → 머티리얼 능력 등급이다(Docs/Design/Renderer 21.4절).
namespace rocks::material {

namespace {

constexpr LogCategory LogMaterialFormatTier{"MaterialRuntime"};

} // namespace

MaterialCapabilityTier MaterialCapabilityTierOf(const shader::ShaderFormatFacts& format) noexcept {
    switch (format.capabilityTier) {
    case shader::ShaderCapabilityTier::Mobile:
        return MaterialCapabilityTier::Mobile;
    case shader::ShaderCapabilityTier::Sm5:
        return MaterialCapabilityTier::Sm5;
    case shader::ShaderCapabilityTier::Sm6:
        return MaterialCapabilityTier::Sm6;
    }

    // 형식 정의·라이브러리 읽기가 범위를 검사하므로 여기 오면 계약 위반이다.
    Log::Error(LogMaterialFormatTier,
               "Shader format {Format} has an unknown capability tier {Tier}", format.FormatId(),
               static_cast<uint32>(format.capabilityTier));
    return MaterialCapabilityTier::Mobile;
}

} // namespace rocks::material
