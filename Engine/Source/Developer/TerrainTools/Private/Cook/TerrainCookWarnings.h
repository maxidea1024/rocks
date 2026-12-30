#pragma once

#include <AssetCooker/CookProcessor.h>

namespace rocks::terrain_tools {

// 지형 쿠커의 경고를 쿠킹 진단에 남긴다. related는 원인 에셋이다. 받는 곳이 없으면 버린다. 오류:
// 할당 실패.
Result<void> PushCookWarning(CookContext& context, AssetDiagnosticCode code,
                             const AssetId& related) noexcept;

} // namespace rocks::terrain_tools
