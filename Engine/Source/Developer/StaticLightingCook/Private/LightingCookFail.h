#pragma once

#include <AssetCooker/CookProcessor.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks::static_lighting_cook {

// 실패 진단(asset = 쿠킹하는 에셋)을 context.failure에 두고 error로 실패한 결과를 돌려준다. 할당
// 실패는 진단 코드를 두지 않는다.
Result<void> LightingCookFail(CookContext& context, AssetDiagnosticCode code, ErrorCode error,
                              AssetId related = {}) noexcept;

} // namespace rocks::static_lighting_cook
