#include <EditorBackend/Localization/EditorCultureOptions.h>

#include "CultureOptionSlot.h"

namespace rocks::editor {

namespace {

// 건 후보 출처다(셸 스레드 전용 — SetSource·ClearSource·EditorLanguages 모두 그 스레드).
CultureOptionsSource editorSource{};
// 할당 실패 로그의 목록 이름이다.
constexpr StringView EditorListName = "editor language";
constexpr StringView EditorFormatListName = "editor region format";

} // namespace

Array<String> EditorCultureOptions::EditorLanguages() noexcept {
    return ListCultureOptions(editorSource, EditorListName);
}

Array<String> EditorCultureOptions::EditorFormatCultures() noexcept {
    return ListFormatCultureOptions(EditorFormatListName);
}

Result<void> EditorCultureOptions::SetSource(const CultureOptionsSource& source) noexcept {
    return AttachCultureOptions(editorSource, source);
}

void EditorCultureOptions::ClearSource() noexcept {
    editorSource = CultureOptionsSource{};
}

} // namespace rocks::editor
