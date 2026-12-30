#include <EditorBackend/Localization/PreviewCultureOptions.h>

#include "CultureOptionSlot.h"

namespace rocks::editor {

namespace {

// 건 후보 출처다(셸 스레드 전용 — SetSource·ClearSource·PreviewGameLanguages 모두 그 스레드).
CultureOptionsSource previewSource{};
// 할당 실패 로그의 목록 이름이다.
constexpr StringView PreviewListName = "preview game language";

} // namespace

Array<String> PreviewCultureOptions::PreviewGameLanguages() noexcept {
    return ListCultureOptions(previewSource, PreviewListName);
}

Result<void> PreviewCultureOptions::SetSource(const CultureOptionsSource& source) noexcept {
    return AttachCultureOptions(previewSource, source);
}

void PreviewCultureOptions::ClearSource() noexcept {
    previewSource = CultureOptionsSource{};
}

} // namespace rocks::editor
