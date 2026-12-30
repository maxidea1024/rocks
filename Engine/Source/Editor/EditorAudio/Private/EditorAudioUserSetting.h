#pragma once

#include <Core/Text/StringView.h>

namespace rocks::editor {

class ShellExtensions;

// 이 모듈의 사용자 설정 하나를 바꾸고 사용자 파일에 저장한다. target은 `Editor.<절>.<필드>`,
// value는 JSON 값의 글자다. 받지 못했으면 앞 값 그대로고 거짓이다. 저장만 못 했으면 이번 실행 동안
// 남는다. 실패는 로그로 남긴다. extensions에 설정 문맥이 있어야 한다. UI 스레드 전용이다.
//
// 사용 예:
//   (void)SaveEditorAudioSetting(extensions, "Editor.AudioInspector.showDecibels", "true");
bool SaveEditorAudioSetting(const ShellExtensions& extensions, StringView target,
                            StringView value) noexcept;

} // namespace rocks::editor
