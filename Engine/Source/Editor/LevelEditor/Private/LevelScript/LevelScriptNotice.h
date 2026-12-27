#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Localization/Text.h>

namespace rocks::editor {

class EditorNotifications;

// 하지 못한 까닭을 보이는 시간(초)이다. 읽을 시간이 필요해 기본 알림보다 길다.
inline constexpr float LevelScriptProblemSeconds = 8.0f;

// 레벨 스크립트 명령이 하지 못한 일을 알림으로 보인다. title이 첫 줄이고, 둘째 줄은 result가
// false면 problem, 오류면 그 이름이다. 할 일을 했으면(true) 아무것도 하지 않는다. 띄우지 못하면 그
// 글이 로그에 남는다.
//
// 사용 예:
//   Text problem;
//   ShowLevelScriptProblem(allocator, notifications, Text(CannotOpenText),
//                          Create(context, problem), problem);
void ShowLevelScriptProblem(Allocator& allocator, EditorNotifications& notifications, Text title,
                            const Result<bool>& result, const Text& problem) noexcept;

} // namespace rocks::editor
