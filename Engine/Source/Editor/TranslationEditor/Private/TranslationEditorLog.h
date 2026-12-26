#pragma once

#include <Core/Diagnostics/LogCategory.h>

namespace rocks::editor {

// 번역 패널의 로그 카테고리다(Docs/Design/Localization 7.10절). 보일 자리를 잃은 초안, 쓰지 못한
// 번역 파일, 화면을 만들지 못한 까닭을 남긴다.
inline constexpr LogCategory LogTranslationEditor{"TranslationEditor"};

} // namespace rocks::editor
