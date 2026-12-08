#pragma once

#include "AssetBrowserActionKind.h"
#include "AssetBrowserFailureKind.h"

#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Error.h>
#include <Core/Text/String.h>

namespace rocks::editor {

// 오류 대화상자에 알릴 실패 하나다(Docs/Design/RocksStrata 22.5절 ST8a5b 6). path는 실패한
// 항목의 논리 경로다(알릴 동안만 산다).
struct AssetBrowserFailure {
    AssetBrowserActionKind action = AssetBrowserActionKind::Rename;
    AssetBrowserFailureKind kind = AssetBrowserFailureKind::General;
    StringView path{};
    ErrorCode error = ErrorCode::None;
    AssetDiagnosticCode diagnostic = AssetDiagnosticCode::None;
};

} // namespace rocks::editor
