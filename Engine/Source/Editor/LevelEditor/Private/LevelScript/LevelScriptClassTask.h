#pragma once

#include "LevelScriptWaitTask.h"

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks {

class TypeRegistry;

} // namespace rocks

namespace rocks::editor {

// 새 레벨 스크립트 클래스를 레벨에 지정하는 일이다(Docs/Design/LevelScript 11.10절 "열기 명령" 3).
// 레벨에 레벨 스크립트가 생기면 할 까닭이 없어진다. 실행 취소 하나이고 새 레벨 스크립트를 고른다.
//
// 사용 예:
//   auto task = UniquePtr<LevelScriptClassTask>::TryMake(allocator, allocator, *context.types);
//   if (task && task.Value()->Initialize("Levels.Stage01.Stage01")) {
//       auto started = wait_.Start(context, Move(task.Value()), file);
//   }
class LevelScriptClassTask final : public LevelScriptWaitTask {
public:
    // types는 이 객체보다 오래 산다.
    LevelScriptClassTask(Allocator& allocator, TypeRegistry& types) noexcept;

    // toolName은 클래스의 도구 이름이다. 오류: 할당 실패.
    Result<void> Initialize(StringView toolName) noexcept;

    Text WaitingText() const noexcept override;
    Text DoneText() const noexcept override;
    bool IsObsolete(EditorLevelSession& levels) const noexcept override;
    LevelScriptWaitResult Try(EditorLevelSession& levels, Text& problem) noexcept override;

private:
    TypeRegistry& types_;
    String toolName_;
};

} // namespace rocks::editor
