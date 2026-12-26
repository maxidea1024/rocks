#pragma once

#include <Core/Optional.h>
#include <Localization/Text.h>
#include <LocalizationTools/TranslationWorkspace.h>

namespace rocks::editor {

// 초안을 한꺼번에 저장한 결과다.
struct TranslationSaveSummary {
    usize saved = 0;
    // 쓰지 못해 초안으로 남은 수다.
    usize left = 0;
    // left 가운데 원문 파일이나 원문 항목에 오류가 있어 저장할 행이 없는 수다.
    usize unreadable = 0;
    // 처음 쓰지 못한 행의 까닭이다. 비어 있으면 problem을 본다.
    Optional<TranslationWriteResult> firstLeft{};
    // 처음 쓰지 못한 행의 파일을 읽거나 쓰지 못한 까닭이다(영어 — TranslationWorkspace::Problem).
    Text problem{};
};

} // namespace rocks::editor
