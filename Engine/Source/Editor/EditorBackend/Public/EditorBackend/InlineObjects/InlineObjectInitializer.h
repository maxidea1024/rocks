#pragma once

#include <Core/Delegate.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

struct ObjectAccessContext;
class ObjectRegistry;

} // namespace rocks

namespace rocks::editor {

// 방금 만들었거나 복제한 안쪽 객체 하나다. 아직 어느 필드도 가리키지 않는다.
struct InlineObjectInitializerArgs {
    ObjectRegistry& registry;
    const ObjectAccessContext& access;
    ObjectHandle object{};
    // 참이면 다른 객체의 사본이라 값이 그대로 옮겨져 있다. 겹치면 안 되는 값을 새로 정한다.
    bool duplicated = false;
};

// 새 안쪽 객체의 값을 고치는 함수다. 실행 취소를 따로 기록하지 않아도 된다(만들기와 함께
// 되돌아간다). 실패하면 객체를 버리고 명령이 그 오류로 끝난다.
using InlineObjectInitializer = Delegate<Result<void>(const InlineObjectInitializerArgs&)>;

} // namespace rocks::editor
