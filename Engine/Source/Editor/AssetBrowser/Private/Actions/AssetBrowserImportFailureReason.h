#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 임포트·재임포트 실패 줄의 사유다(Docs/Design/RocksStrata 23장 STD56·23.4절 세부 1).
// NoImporter: 기본 임포터가 없다. InvalidName: 파일 이름으로 에셋 경로를 만들 수 없다.
// UnsavedEdits: 대상이 열려 있고 편집 버리기를 거절했다. Locked: 다른 프로세스가 프로젝트를 잠갔다.
// EditInProgress: 열린 에셋을 고쳐야 하는데 끌기나 다른 편집이 진행 중이다.
// Failed: 세션 연산 실패(error·diagnostic). LeftInTrash: Replace의 새 임포트가 실패했고 옛 에셋을
// 되살리지 못했다(detail = 휴지통 경로). MissingImporter: 다시 가져올 임포터가 이 실행에 없다
// (missingImporter에 까닭). SourceNotPickable: 임포터가 고른 파일 하나를 새 원본으로 받지 못한다
// (detail = 임포터 이름).
enum class AssetBrowserImportFailureReason : uint8 {
    NoImporter,
    InvalidName,
    UnsavedEdits,
    Locked,
    EditInProgress,
    Failed,
    LeftInTrash,
    MissingImporter,
    SourceNotPickable
};

} // namespace rocks::editor
