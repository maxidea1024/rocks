#pragma once

#include "LevelScriptWaitTask.h"

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <World/EntityRef.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor {

// 새 참조 필드가 컴파일되면 고른 Actor를 지정하는 일이다(Docs/Design/LevelScript 11.10절 "참조와
// 이벤트 추가"). 실행 취소 하나다. 레벨 스크립트의 클래스가 바뀌었거나 필드에 이미 다른 값이 있으면
// 사용자가 고른 것이므로 두고 끝낸다. Actor를 EntityRef로 기억해 레벨을 다시 열어도 찾는다.
//
// 사용 예:
//   auto task = UniquePtr<LevelScriptFieldTask>::TryMake(allocator, allocator);
//   if (task && task.Value()->Initialize({.world = world, .level = level, .actor = gate,
//                                         .className = "Levels.Stage01.Stage01",
//                                         .field = "Gate", .actorName = "Gate"})) {
//       auto started = wait_.Start(context, Move(task.Value()), file);
//   }
class LevelScriptFieldTask final : public LevelScriptWaitTask {
public:
    struct Args {
        World& world;
        ObjectHandle level{};
        ObjectHandle actor{};
        // 레벨 스크립트의 클래스의 도구 이름이다.
        StringView className{};
        StringView field{};
        // 알림에 쓸 Actor의 이름이다.
        StringView actorName{};
    };

    explicit LevelScriptFieldTask(Allocator& allocator) noexcept;

    // 오류: actor가 world의 Actor가 아님(World::MakeEntityRef의 오류), 할당 실패.
    Result<void> Initialize(const Args& args) noexcept;

    // 기억한 Actor가 level의 actor인지다.
    bool IsFor(World& world, ObjectHandle level, ObjectHandle actor) const noexcept;

    StringView Field() const noexcept {
        return field_.View();
    }

    StringView ClassName() const noexcept {
        return className_.View();
    }

    Text WaitingText() const noexcept override;
    Text DoneText() const noexcept override;
    Text FailedText() const noexcept override;
    bool IsObsolete(EditorLevelSession& levels) const noexcept override;
    LevelScriptWaitResult Try(EditorLevelSession& levels, Text& problem) noexcept override;

private:
    Text Named(const TextLiteral& pattern) const noexcept;

    Allocator& allocator_;
    EntityRef actor_;
    String className_;
    String field_;
    String actorName_;
};

} // namespace rocks::editor
