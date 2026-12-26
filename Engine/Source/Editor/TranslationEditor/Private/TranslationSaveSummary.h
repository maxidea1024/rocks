#pragma once

#include <Core/Optional.h>
#include <LocalizationTools/TranslationWorkspace.h>

namespace rocks::editor {

// 초안을 한꺼번에 저장한 결과다.
struct TranslationSaveSummary {
    usize saved = 0;
    // 쓰지 못해 초안으로 남은 수다.
    usize left = 0;
    // 처음 쓰지 못한 초안의 까닭이다. left가 0이 아닌데 비어 있으면 파일을 읽거나 쓰지 못했다
    // (TranslationWorkspace::Problem).
    Optional<TranslationWriteResult> firstLeft{};
};

} // namespace rocks::editor
