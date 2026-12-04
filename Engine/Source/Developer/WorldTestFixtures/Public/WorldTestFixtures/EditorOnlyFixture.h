#pragma once

#include <Base/Compiler.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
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

// 저장 검증 참조 fixture다(Docs/Design/LevelPackage/06-World.ko.md 6.4절 LP3w — 강한·weak·
// EditorOnly 필드 참조가 소속 밖·EditorOnly 객체를 가리키는 경우를 만든다).
ROCKS_CLASS()
class ReferenceProbeComponent final : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit ReferenceProbeComponent(Allocator& allocator) noexcept
        : Component(allocator), mapped(allocator) {
    }

    ROCKS_PROPERTY() ObjectRef<Object> strong;
    ROCKS_PROPERTY() WeakObjectRef<Object> weak;
    // 인코더가 항목을 Index 단계로 적는 Map이다(진단 경로는 맨 위 필드 + "[...]").
    ROCKS_PROPERTY() ObjectRefMap<int32, Object> mapped;
#if ROCKS_WITH_EDITOR_DATA
    // 쿠킹에 쓰이지 않으므로 EditorOnly 객체를 가리켜도 EditorOnly 규칙 위반이 아니다.
    ROCKS_PROPERTY(EditorOnly) ObjectRef<Object> editorStrong;
#endif
};

} // namespace rocks::world_fixture
