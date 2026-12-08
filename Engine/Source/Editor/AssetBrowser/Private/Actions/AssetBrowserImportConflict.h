#pragma once

#include <Core/Text/String.h>

namespace rocks::editor {

// 임포트 충돌 물음 내용이다(Docs/Design/RocksStrata 23장 23.4절 세부 1·8). path는 대상 논리 경로,
// source는 새 파일 OS 경로다. overwrite가 참이면 첫 단추가 Overwrite(같은 임포터의 소유 기록 —
// 제자리 재임포트), 거짓이면 Replace다. more는 이 파일 뒤에 남은 파일이 있는지다("Apply to all
// remaining" 체크를 보인다). 값은 묻는 동안만 산다(대화상자는 글자를 복사한다).
struct AssetBrowserImportConflict {
    StringView path{};
    StringView source{};
    bool overwrite = false;
    bool more = false;
};

} // namespace rocks::editor
