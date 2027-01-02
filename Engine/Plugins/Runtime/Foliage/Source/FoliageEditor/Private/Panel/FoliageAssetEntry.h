#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

namespace rocks {

struct AssetIndexEntry;

namespace editor {

class EditorAssetSession;

} // namespace editor

// 색인에 있는 asset의 항목이다. 없으면 null이다. 다음 색인 변경까지 유효하다.
const AssetIndexEntry* FindFoliageAsset(editor::EditorAssetSession* session,
                                        const AssetId& asset) noexcept;

// asset의 이름이다. 아직 저장하지 않은 것은 열린 패키지의 이름이다. 모르면 비었다. 다음 색인이나
// 패키지의 변경까지 유효하다.
StringView FindFoliageAssetName(editor::EditorAssetSession* session, const AssetId& asset) noexcept;

// 논리 경로의 마지막 이름과 그 앞의 폴더다("/Game/Trees/Oak" → "Oak", "/Game/Trees").
StringView FoliageAssetName(StringView path) noexcept;
StringView FoliageAssetFolder(StringView path) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
