#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// Asset Browser가 파일 열기 대화상자를 여는 까닭이다(Docs/Design/RocksStrata 23.5절 세부 3·4).
// Import: 대상 폴더로 여러 파일 임포트. ReimportWithFile: 대상 에셋을 고른 파일 하나로 다시 임포트.
enum class AssetBrowserFileDialogPurpose : uint8 {
    Import,
    ReimportWithFile
};

} // namespace rocks::editor
