#pragma once

#include <AssetRuntime/Package.h>
#include <Base/Guid.h>
#include <Core/Diagnostics/Log.h>
#include <InputActions/InputActionsLog.h>

namespace rocks::input {

// 대표 에셋(asset이 null이 아닌 객체)에 id가 적혀 있으면 Warning을 낸다. 실효 id는 AssetId이므로 그
// 값은 쓰이지 않는다(Docs/Design/InputActions 2.8절). kind는 영어 이름이다(예: "action").
inline void WarnIgnoredAssetId(const char* kind, const AssetId& asset, const Guid& id) noexcept {
    if (asset.IsNull() || id == Guid{}) {
        return;
    }

    Log::Warning(LogInputActions,
                 "Input {Kind} asset {Asset} has the id {Id}, which is not used; assets are "
                 "identified by their asset id, set the id to zero ({Code})",
                 kind, asset, id, DiagInputAssetIdIgnored);
}

} // namespace rocks::input
