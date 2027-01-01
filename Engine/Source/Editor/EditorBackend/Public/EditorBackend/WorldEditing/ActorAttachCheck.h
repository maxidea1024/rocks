#pragma once

#include <World/World.h>

// Actor 부모 바꾸기 판정이다(Docs/Design/RocksStrata/24-LevelOutliner.ko.md 24.5절 세부 4 —
// Outliner 끌어 놓기, UE FActorMode::OnDrop·GEditor->CanParentActors). Actor의 부모 Actor는 루트
// SceneComponent의 부착 부모를 가진 Actor다(UE AActor::GetAttachParentActor). 판정은 World를 바꾸지
// 않는 순수 조회다 — 실제 부착은 WorldCommands::Attach·Detach가 한다. 게임 스레드 전용이다.
//
// 사용 예(Outliner 놓기):
//   const ActorAttachCheck check = CheckAttachActor(world, dragged, target);
//   if (check != ActorAttachCheck::Allowed) { /* 금지 표시와 이유 글 */ }
namespace rocks::editor {

// 판정 결과다(Allowed가 아니면 거부 이유).
enum class ActorAttachCheck : uint8 {
    Allowed,
    // child나 parent가 이 World의 살아 있는(파괴 대기 아닌) Actor가 아니다.
    NotActor,
    // child와 parent가 같다("Cannot attach to itself").
    Self,
    // parent가 child의 자손이다("Cannot attach to a child").
    Descendant,
    // child나 parent에 루트 SceneComponent가 없다("The actor has no root component").
    NoRootComponent,
    // child가 이미 parent에 붙어 있다("Already attached").
    AlreadyAttached,
    // child 루트가 Static이고 parent 루트는 Static이 아니다(UE CanParentActors "Cannot attach
    // actor with Static mobility" — 런타임 SceneComponent::AttachTo도 거부한다).
    MobilityMismatch,
    // 떼기: child가 붙어 있지 않다.
    NotAttached,
    // child나 parent가 레벨에 놓은 prefab 인스턴스의 Actor다(IsPlacedPrefabObject).
    PlacedPrefab
};

// actor의 부모 Actor다(루트 SceneComponent 부착 부모의 소유 Actor — 없으면 null handle). actor가
// Actor가 아니거나 루트가 없으면 null이다.
ROCKS_EDITORBACKEND_API ObjectHandle AttachParentActor(World& world, ObjectHandle actor) noexcept;

// child의 루트를 parent의 루트에 붙여도 되는지다(규칙 순서: NotActor, Self, PlacedPrefab,
// NoRootComponent, Descendant, AlreadyAttached).
ROCKS_EDITORBACKEND_API ActorAttachCheck CheckAttachActor(World& world, ObjectHandle child,
                                                          ObjectHandle parent) noexcept;

// child를 부모에서 떼어도 되는지다(규칙 순서: NotActor, PlacedPrefab, NoRootComponent,
// NotAttached).
ROCKS_EDITORBACKEND_API ActorAttachCheck CheckDetachActor(World& world,
                                                          ObjectHandle child) noexcept;

} // namespace rocks::editor
