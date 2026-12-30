#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>

namespace rocks::editor {

// text가 빈 이름(None)이 되는 글인지다: 빈 글, "None"(대소문자 무시), "_5"처럼 번호뿐인 글. 이름
// 칸의 검사가 쓴다.
bool IsNoneName(StringView text) noexcept;

// text를 이름으로 쓸 수 없다는 글이다.
Text NoneNameText(StringView text) noexcept;

// text를 Name 필드로 저장할 수 있는지다(NFC, 길이의 상한). 검사할 메모리가 없으면 거짓이다.
bool IsStorableName(Allocator& allocator, StringView text) noexcept;

// 저장할 수 없는 글이라 이름으로 쓸 수 없다는 글이다.
Text UnstorableNameText() noexcept;

} // namespace rocks::editor
