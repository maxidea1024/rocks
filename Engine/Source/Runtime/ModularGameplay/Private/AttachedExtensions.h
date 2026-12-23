#pragma once

namespace rocks {

class ActorExtensionSubsystem;
class World;

namespace detail {

// world가 확장을 받는 게임 World면 그 관리자다. 아니면(편집·미리보기, GameInstance 없는 World)
// null이다.
ActorExtensionSubsystem* FindAttachedExtensions(World& world) noexcept;

} // namespace detail
} // namespace rocks
