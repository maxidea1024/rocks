#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 임포트 대상에 색인 에셋이 이미 있을 때의 답이다(Docs/Design/RocksStrata 23장 STD53).
// Overwrite는 새 원본으로 제자리 재임포트(id·참조 유지, 되돌릴 수 없음), Replace는 옛 에셋을
// 휴지통으로 보내고 새로 임포트(되돌리기 기록 하나), KeepBoth는 같은 폴더 고유 이름, Skip은 이
// 파일만 건너뜀, Cancel은 남은 파일 모두 건너뜀(이미 한 것은 남는다)이다.
enum class AssetBrowserImportChoice : uint8 {
    Overwrite,
    Replace,
    KeepBoth,
    Skip,
    Cancel
};

} // namespace rocks::editor
