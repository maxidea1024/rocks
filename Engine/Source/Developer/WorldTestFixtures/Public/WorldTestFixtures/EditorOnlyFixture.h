#pragma once

#include <Meta/Annotations.h>
#include <World/Actor.h>
#include <World/Component.h>
#include <World/SceneComponent.h>

namespace rocks::world_fixture {

// 편집 전용 Component fixture다(Docs/Design/LevelPackage/06-World.ko.md 6.2절 LP-W5 — EditorOnly는
// 클래스 플래그 하나로 정한다. UE bIsEditorOnly·UObject::IsEditorOnly 대응). 게임·Tryout World는 이
// 타입을 붙이지 않고, 쿠킹 Strip은 이 타입 객체를 레벨에서 뺀다.
ROCKS_CLASS(EditorOnly)
class EditorMarkerComponent final : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit EditorMarkerComponent(Allocator& allocator) noexcept : Component(allocator) {
    }
};

// 편집 전용 SceneComponent fixture다(root가 EditorOnly면 쿠킹 Strip이 거부한다 — EditorOnlyRoot).
ROCKS_CLASS(EditorOnly)
class EditorMarkerScene final : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit EditorMarkerScene(Allocator& allocator) noexcept : SceneComponent(allocator) {
    }
};

// 편집 전용 Actor fixture다(UE AActor::IsEditorOnly 대응 — 쿠킹 Strip이 레벨에서 뺀다).
ROCKS_CLASS(EditorOnly)
class EditorMarkerActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit EditorMarkerActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

} // namespace rocks::world_fixture
