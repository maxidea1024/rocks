#pragma once

#include "AssetBrowserActionKind.h"
#include "AssetBrowserImportFailure.h"

#include <Core/Containers/Span.h>

namespace rocks::editor {

// 임포트·재임포트 실패 알림 내용이다(Docs/Design/RocksStrata 23장 STD56). failures는 앞
// AssetBrowserReferencerListLimit개, hidden은 나머지 수("외 N개")다. action은 Import·Reimport다.
// 값은 알리는 동안만 산다(대화상자는 글자를 복사한다).
struct AssetBrowserImportFailureList {
    AssetBrowserActionKind action = AssetBrowserActionKind::Import;
    Span<const AssetBrowserImportFailure> failures{};
    usize hidden = 0;
};

} // namespace rocks::editor
