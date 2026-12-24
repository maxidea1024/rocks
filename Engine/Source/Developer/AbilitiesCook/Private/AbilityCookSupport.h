#pragma once

#include <AssetCooker/CookProcessor.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

// 이 모듈의 쿠킹 처리기들이 함께 쓰는 것이다.
namespace rocks {

inline constexpr LogCategory LogAbilitiesCook{"Abilities.Cook"};

// 진단을 적고 error로 실패한다.
Result<void> AbilityCookFail(CookContext& context, AssetDiagnosticCode code,
                             ErrorCode error) noexcept;

// 로그에 적을 에셋의 경로다.
StringView AbilityCookPath(const CookContext& context) noexcept;

} // namespace rocks
