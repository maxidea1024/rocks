#pragma once

#include <Base/Types.h>
#include <Core/Function.h>
#include <Core/Text/Name.h>
#include <Object/ObjectHandle.h>
#include <Tags/TagId.h>

namespace rocks {

class World;

// RegisterInitState가 새 상태를 순서의 어디에 넣는지다(Docs/Design/ModularGameplay 4.2절).
enum class InitStatePlacement : uint8 {
    // 맨 앞이다. 기준 상태를 비운다.
    First,
    // 맨 뒤다. 기준 상태를 비운다.
    Last,
    // 기준 상태 바로 앞이다.
    Before,
    // 기준 상태 바로 뒤다.
    After,
};

// Actor 기능 하나의 상태가 바뀌었다(UE FActorInitStateChangedParams). 처리기를 부르는 동안만
// 유효하다. 알림은 순서대로 오므로 그 사이 기능이 더 나아갔을 수 있다 — state는 이 변화의 값이고
// 지금 값은 ActorExtensionSubsystem::InitStateOf로 묻는다.
struct InitStateChange {
    World& world;
    ObjectHandle actor;
    Name feature;
    // 기능을 구현한 Actor나 Component다. 이미 사라졌거나 정하지 않았으면 null이다.
    ObjectHandle implementer;
    // 등록만 한 기능을 callIfReached로 들을 때는 비어 있다.
    tags::TagId state;
};

// 상태 변화를 받는 함수다. 안에서 상태를 또 바꾸면 그 알림은 지금 알림이 모두 끝난 뒤에 온다.
using InitStateHandler = Function<void(const InitStateChange& change)>;

// 한 번 알리기 시작해 이어서 처리하는 변화의 상한이다. 넘으면 남은 알림을 버리고 Error 로그를
// 남긴다(상태는 이미 바뀌어 있다).
inline constexpr uint32 MaxInitStateChangesPerRun = 65536;

} // namespace rocks
