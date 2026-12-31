#pragma once

#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>

// 에이전트가 말하는 경로를 다루는 함수다. 디스크를 보지 않는다.
namespace rocks::editor {

constexpr bool IsAgentPathSeparator(char character) noexcept {
    return character == '/' || character == '\\';
}

// 드라이브나 루트에서 시작하는 경로인지다. 네트워크 경로(\\server)는 아니다.
bool IsAgentPathAbsolute(StringView path) noexcept;
// path가 folder 안에 있는지다(folder 자신은 아니다). 대소문자와 구분자의 모양은 보지 않는다.
bool IsAgentPathInside(StringView path, StringView folder) noexcept;
// 마지막 구분자 뒤의 이름이다.
StringView AgentPathName(StringView path) noexcept;
// 마지막 구분자 앞의 폴더다. 구분자가 없으면 빈 글이다.
StringView AgentPathFolder(StringView path) noexcept;
// 화면에 보일 경로다. 구분자를 이 플랫폼의 것으로 맞춘다(Windows면 '\\').
void AppendAgentNativePath(StringBuilderBase& out, StringView path) noexcept;
// AppendAgentNativePath와 같되 구분자 뒤에서 줄이 바뀔 수 있다(폭 없는 공백 U+200B를 끼운다). 여러
// 줄로 보일 글에만 쓴다: 복사하거나 여는 경로에 쓰면 그 글자가 섞인다.
void AppendAgentWrappedPath(StringBuilderBase& out, StringView path) noexcept;

} // namespace rocks::editor
