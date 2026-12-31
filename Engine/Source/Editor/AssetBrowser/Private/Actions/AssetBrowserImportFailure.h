#pragma once

#include "AssetBrowserImportFailureReason.h"

#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Error.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>

namespace rocks::editor {

// 임포트·재임포트 실패 줄 하나다(Docs/Design/RocksStrata 23장 STD56). source는 원본 OS 경로(임포트)
// 또는 대상 논리 경로(재임포트), detail은 덧붙일 경로(LeftInTrash의 휴지통 경로 — 비면 없음)다.
struct AssetBrowserImportFailure {
    explicit AssetBrowserImportFailure(Allocator& allocator) noexcept
        : source(allocator), detail(allocator), missingImporter(allocator) {
    }

    AssetBrowserImportFailure(AssetBrowserImportFailure&&) noexcept = default;
    AssetBrowserImportFailure& operator=(AssetBrowserImportFailure&&) noexcept = default;

    String source;
    AssetBrowserImportFailureReason reason = AssetBrowserImportFailureReason::Failed;
    ErrorCode error = ErrorCode::None;
    AssetDiagnosticCode diagnostic = AssetDiagnosticCode::None;
    String detail;
    // reason이 MissingImporter일 때의 까닭이다.
    MissingImporter missingImporter;
};

} // namespace rocks::editor
