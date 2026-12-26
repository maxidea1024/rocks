#pragma once

#include "AbilityWaitBoard.h"

#include <Abilities/Script/AbilityWait.h>
#include <Abilities/Script/AbilityWaitResults.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <GameplayTasks/GameplayTask.h>
#include <Object/ObjectRefs.h>
#include <World/World.h>

namespace rocks::detail {

// 기다리기 하나다(Docs/Design/Abilities 9.5절). AbilityWait 객체를 붙잡고 task의 결과를 거기에
// 넣는다. 끝날 때까지는 능력의 이번 시작이, 끝난 뒤에는 알릴 때까지 AbilityWaitBoard가 쥔다.
struct AbilityWaitRecord : EnableSharedFromThis<AbilityWaitRecord> {
    // 만든 뒤에는 board의 자리 하나를 쓴다. 자리는 미리 잡아 둔다. function은 글자 상수다.
    AbilityWaitRecord(World& owner, const SharedPtr<AbilityWaitBoard>& sender,
                      RootRef<AbilityWait>&& made, StringView called, bool endsOnce) noexcept;
    ~AbilityWaitRecord();

    AbilityWaitRecord(const AbilityWaitRecord&) = delete;
    AbilityWaitRecord& operator=(const AbilityWaitRecord&) = delete;

    // task가 결과를 주었다. Wait는 객체의 클래스다. 메모리가 모자라면 결과를 버리고 Warning을
    // 남긴다. 이루어진 것은 그대로 알린다.
    template <class Wait, class Value>
    void Hear(Value&& value) noexcept {
        auto kept = world.With<Wait>(object.Handle(), [&](Wait& wait) noexcept {
            return AbilityWaitAccess::ResultsOf(wait).Add(Move(value));
        });
        Keep(kept);
    }

    // 결과가 없는 기다리기가 이루어졌다.
    void Hear() noexcept {
        Keep(Result<bool>::Success(false));
    }

    // 결과를 만들지 못했다. 이루어진 것은 알린다.
    void HearLost(ErrorCode error) noexcept {
        Keep(Result<bool>::Failure(error));
    }

    // 끝났다. 한 번 듣는 것이 듣지 못했으면 취소다.
    void Finish(bool cancelled) noexcept;

    // 스크립트가 그만두게 했다.
    void Cancel() noexcept;

    void Warn(ErrorCode error) const noexcept;

    // 스크립트에 보낸다. AbilityWaitBoard가 부른다.
    void Tell(bool isOver) noexcept;

    World& world;
    SharedPtr<AbilityWaitBoard> board;
    RootRef<AbilityWait> object;
    // 시작을 마치면 정해진다.
    WeakPtr<GameplayTask> task;
    StringView function;
    // 결과 하나로 끝난다.
    bool once;
    bool heard = false;
    bool cancelling = false;
    bool finished = false;
    // board에 올라가 있다.
    bool posted = false;
    // 결과를 버렸다고 이미 알렸다.
    bool reportedFull = false;

private:
    // kept는 오래된 결과를 버렸는지다.
    void Keep(const Result<bool>& kept) noexcept;
};

} // namespace rocks::detail
