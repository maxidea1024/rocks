#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <ReflectionText/TextAssignments.h>

namespace rocks::editor {

// 임포트 창에서 고른 것이다(Docs/Design/RocksStrata 23.10절). 기본값이면 세션이 스스로 고른다.
//
// 사용 예(창에서 고른 뒤):
//   Array<reflection_text::TextAssignment> options(allocator);
//   (void)preview.Assignments(options);
//   session.Import(file, "/Game/Smoke", {importer->Info().name, options.View()}, report);
struct EditorImportChoice {
    // 가져올 임포터의 이름이다. 비면 번역기와 파일이 고른다.
    StringView importer{};
    // 임포트 옵션 대입이다. 가리키는 글은 부르는 동안 살아 있어야 한다.
    Span<const reflection_text::TextAssignment> options{};
    // 함께 만드는 독립 에셋(Docs/Design/Font 14.3절)이 피할 경로의 키(LogicalPath::Key)다. 이어서
    // 임포트할 다른 파일의 자리를 비워 둔다. 부르는 동안 살아 있어야 한다.
    Span<const StringView> reservedKeys{};
};

} // namespace rocks::editor
