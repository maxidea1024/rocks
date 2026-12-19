#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>

namespace rocks::editor {

// 언어 후보 출처다(Docs/Design/Localization 8.4절 LZ5e2·LZ5e5a2 — PreviewCultureOptions와
// EditorCultureOptions가 같이 쓴다). list는 번역이 있는 언어 태그를 out에 채운다(out은 비어서 온다
// — 원문 언어는 넣지 않아도 된다). 실패하면 그 오류이고 출처가 Warning을 남긴다. state는 list에
// 그대로 넘긴다(출처를 건 쪽이 푼 뒤까지 살린다).
//
// 사용 예(셸 — 에디터 UI 번역 서비스를 출처로 건다):
//   auto set = EditorCultureOptions::SetSource({.list = &ListLocalizedCultures, .state = ui});
struct CultureOptionsSource {
    Result<void> (*list)(void* state, Array<String>& out) noexcept = nullptr;
    void* state = nullptr;
};

} // namespace rocks::editor
