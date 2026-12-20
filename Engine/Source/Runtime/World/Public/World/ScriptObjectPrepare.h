#pragma once

#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 스크립트 객체 만들기의 준비 단계다(Docs/Design/ScriptRuntime/46-ScriptObjects.ko.md 33.12절
// so-D2·so-D4). `$init` 뒤·Awake 전에 한 번 불린다 — 노드별 값처럼 스크립트 hook이 처음부터 봐야
// 하는 필드를 여기서 쓴다. run이 null이면 할 일이 없다. 실패하면 만들기가 되돌려지고 그 오류가
// 만들기의 결과다.
//
// 사용 예:
//   ScriptObjectPrepare prepare;
//   prepare.run = [](void* context, World& world, ObjectHandle object) noexcept {
//       return static_cast<NodeValues*>(context)->WriteTo(world, object);
//   };
//   prepare.context = &values;
struct ScriptObjectPrepare {
    Result<void> (*run)(void* context, World& world, ObjectHandle object) noexcept = nullptr;
    void* context = nullptr;
};

} // namespace rocks
