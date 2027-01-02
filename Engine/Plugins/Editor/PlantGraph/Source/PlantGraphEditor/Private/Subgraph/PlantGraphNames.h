#pragma once

#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>

namespace rocks::editor {

class EditorAssetSession;

} // namespace rocks::editor

namespace rocks::plant {

// 에셋의 이름(경로의 끝)을 out에 적는다. 그런 에셋이 없으면 비운다. 오류: 할당 실패.
Result<void> ReadPlantAssetName(editor::EditorAssetSession& session, AssetId asset,
                                String& out) noexcept;

} // namespace rocks::plant
