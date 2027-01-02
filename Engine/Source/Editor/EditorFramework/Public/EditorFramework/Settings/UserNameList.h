#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>

// 사용자 설정에 두는 이름 목록이다(즐겨 찾는 노드 종류와 폴더, 켜고 끈 셰이더 형식). 이름은 더한
// 차례이고 겹치지 않는다. 쉼표가 없는 이름만 쓴다(설정 값 글의 구분자다).
//
// 사용 예:
//   Array<String> next(allocator);
//   StringBuilder<> text(allocator);
//   if (auto made = ToggleUserName(settings.nodes.View(), "Material.Add", true, next, text);
//       made) { (void)writer.Write("Editor.MaterialFavorites.nodes", text.View()); }
namespace rocks::editor {

ROCKS_EDITORFRAMEWORK_API bool ContainsUserName(Span<const String> names, StringView name) noexcept;

// names를 out에 복사한다(out은 먼저 비운다). 오류: 할당 실패(out은 비었다).
ROCKS_EDITORFRAMEWORK_API Result<void> CopyUserNames(Span<const String> names,
                                                     Array<String>& out) noexcept;

// names의 설정 값 글을 빈 text에 쓴다. 오류: 할당 실패.
ROCKS_EDITORFRAMEWORK_API Result<void> JoinUserNames(Span<const String> names,
                                                     StringBuilderBase& text) noexcept;

// names에서 name을 넣거나 뺀 목록을 빈 next에 만들고, 그 설정 값 글을 빈 text에 쓴다. 넣은 이름은
// 끝에 선다. 오류: 할당 실패.
ROCKS_EDITORFRAMEWORK_API Result<void> ToggleUserName(Span<const String> names, StringView name,
                                                      bool isListed, Array<String>& next,
                                                      StringBuilderBase& text) noexcept;

} // namespace rocks::editor
