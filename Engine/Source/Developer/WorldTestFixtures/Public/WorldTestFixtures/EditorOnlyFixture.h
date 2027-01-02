#pragma once

#include <Base/Compiler.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Object/SoftObjectRef.h>
#include <World/Actor.h>
#include <World/ChildActorComponent.h>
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

// 편집 전용 ChildActorComponent fixture다. 쿠킹이 빼므로 만든 자식은 실행 중에 없다.
ROCKS_CLASS(EditorOnly)
class EditorMarkerChildActor final : public ChildActorComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit EditorMarkerChildActor(Allocator& allocator) noexcept
        : ChildActorComponent(allocator) {
    }
};

// 값·Soft 필드를 가진 편집 전용 SceneComponent fixture다(Docs/Design/Prefab/29-Pf8Cook.ko.md
// 16.37.5절 — 레벨 배치 쿠킹이 쿠킹 prefab에서 빠진 노드의 값 항목과 그 payload Soft 값을 빼는지
// 본다).
ROCKS_CLASS(EditorOnly)
class EditorValueScene final : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit EditorValueScene(Allocator& allocator) noexcept
        : SceneComponent(allocator), asset(allocator) {
    }

    ROCKS_PROPERTY() SoftObjectRef<> asset;
    ROCKS_PROPERTY() int32 value = 0;
};

// Soft 값을 가진 일반 SceneComponent fixture다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.5절 —
// 배치 추가 노드 payload의 Soft 값이 쿠킹 레벨 의존에 드는지 본다).
ROCKS_CLASS()
class AssetValueScene final : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit AssetValueScene(Allocator& allocator) noexcept
        : SceneComponent(allocator),
#if ROCKS_WITH_EDITOR_DATA
          editorAsset(allocator),
#endif
          asset(allocator) {
    }

#if ROCKS_WITH_EDITOR_DATA
    // 편집기 전용 Soft 값이다(쿠킹 레벨 의존이 아니다 — 배치 쿠킹이 그 항목·record 필드를 뺀다).
    ROCKS_PROPERTY(EditorOnly) SoftObjectRef<> editorAsset;
#endif
    ROCKS_PROPERTY() SoftObjectRef<> asset;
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
