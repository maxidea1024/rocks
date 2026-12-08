#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/String.h>

namespace rocks::editor {

// 삭제 확인 대화상자 내용이다(Docs/Design/RocksStrata 22.5절 ST8a5b 4). referencers는 고른 것
// 밖의 디스크 참조자 경로 앞쪽 AssetBrowserReferencerListLimit개이고 hiddenReferencers는 나머지
// 수다("외 N개"). 값은 묻는 동안만 산다(대화상자는 글자를 복사한다).
struct AssetBrowserDeletePrompt {
    usize count = 0;
    Span<const String> referencers{};
    usize hiddenReferencers = 0;

    // 참조자가 있으면 Force Delete만 고를 수 있다.
    bool IsReferenced() const noexcept {
        return !referencers.IsEmpty() || hiddenReferencers != 0;
    }
};

} // namespace rocks::editor
