#pragma once

#include <Base/Types.h>
#include <Core/Function.h>
#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>
#include <Tags/TagId.h>

namespace rocks {

class World;

// 컴포넌트 요청이 이미 있는 컴포넌트를 어떻게 보는지다(UE EGameFrameworkAddComponentFlags —
// Docs/Design/ModularGameplay 3.3.2절). 파괴 대기 컴포넌트는 없는 것으로 본다. 만들지 않은 Actor는
// 기억하지 않는다 — 먼저 있던 컴포넌트가 나중에 사라져도 다시 만들지 않는다.
ROCKS_ENUM(Flags)
enum class ComponentRequestFlags : uint8 {
    // 늘 만든다.
    None = 0,
    // 그 클래스나 파생 클래스의 컴포넌트가 있으면 만들지 않는다.
    AddUnique = 1u << 0,
    // 그 클래스 자신이나 부모 클래스의 컴포넌트가 있으면 만들지 않는다. SceneComponent처럼 직접
    // 놓을 수 있는 기반이 Actor에 있으면 그 파생은 모두 걸린다.
    AddIfNotChild = 1u << 1,
};

constexpr ComponentRequestFlags operator|(ComponentRequestFlags left,
                                          ComponentRequestFlags right) noexcept {
    return static_cast<ComponentRequestFlags>(static_cast<uint8>(left) | static_cast<uint8>(right));
}

constexpr bool HasFlag(ComponentRequestFlags flags, ComponentRequestFlags flag) noexcept {
    return (static_cast<uint8>(flags) & static_cast<uint8>(flag)) != 0;
}

// 확장 event를 받는 함수다(UE FExtensionHandlerDelegate). 함수 하나가 모든 event를 받고 태그로
// 가른다. World와 actor는 그 호출 동안 유효하다. 안에서 요청·처리기·수신 Actor를 바꿔도 된다.
// 스크립트 타입을 다시 읽으면(개발 중) Actor가 새 객체가 되고 event는 다시 오지 않는다. actor를
// 보관하는 처리기는 World::AddRegenerationHandleListener로 옮긴다. 새 객체를 만들지 못한 Actor의
// 수신 끝은 이미 사라진 handle로 온다.
using ExtensionHandler = Function<void(World& world, ObjectHandle actor, tags::TagId event)>;

// 처리기가 처리기를 부르는 깊이 상한이다. 넘으면 그 갈래의 event를 모두 멈춘다.
inline constexpr uint32 MaxExtensionEventDepth = 64;

} // namespace rocks
