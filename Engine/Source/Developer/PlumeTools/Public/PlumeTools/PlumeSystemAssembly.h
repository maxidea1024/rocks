#pragma once

#include <Core/Containers/Span.h>
#include <Core/Guid.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class NamePool;
struct ObjectAccessContext;
class ObjectRegistry;

// 시스템 슬롯 하나의 설명이다(PlumeEmitterSlot — 이름은 이름 pool로 바꾼다).
struct PlumeEmitterSlotSpec {
    Guid id;
    StringView name;
    ObjectHandle emitter;
    Guid emitterVersion;
};

// 시스템 안 이미터와 그 버전 객체다.
struct PlumeEmitterObjects {
    ObjectHandle emitter;
    ObjectHandle version;
};

// 시스템 에셋을 에디터 객체로 조립하는 함수들이다(Docs/Design/Plume/10-Renderers/
// 10.20-Pu6eSandboxScene.ko.md 10.20.3절 PUD452). 그래프는 PlumeGraphBuilder로 만들어 버전·시스템의
// graph 필드에 옮긴다. 다시 저장하는 도구(Sandbox `--save-level`)가 같은 패키지를 열어 덮어쓸 수
// 있게, 이름 있는 inner 객체는 이미 있으면 그 객체를 쓰고 없을 때만 만든다(UE
// NewObject(Outer, Name)가 같은 이름을 다시 쓰는 것과 같다). 참조 목록·슬롯은 통째로 바꾼다.
//
// 사용 예(시스템 패키지의 대표 에셋 system에 이미터 하나):
//   auto objects = EnsurePlumeInnerEmitter(registry, access, system, "Sprites", "V1", versionId);
//   auto sprite = EnsurePlumeRenderer(registry, access, objects.Value().version,
//                                     TypeIdOf<PlumeSpriteRendererProperties>(), "Sprite");
//   const ObjectHandle renderers[] = {sprite.Value()};
//   (void)AssignPlumeRenderers(registry, access, objects.Value().version, renderers);
//   const PlumeEmitterSlotSpec slots[] = {{slotId, "Sprites", objects.Value().emitter, versionId}};
//   (void)AssignPlumeEmitterSlots(registry, access, names, system, slots);
//
// 공통 오류: 객체를 찾거나 만들거나 읽지 못하면 Registry의 오류(이름 형식 InvalidArgument, 다른
// 타입의 같은 이름 객체 TypeMismatch, 할당 실패 OutOfMemory), 쓰기 Borrow를 얻지 못하면 그 오류다.
// 실패하면 앞에서 만든 객체는 outer 아래 남는다(다시 부르면 그것을 쓴다). 스레드: Registry 소유
// 스레드.

// system(PlumeSystem) 아래 inner 이미터 name과 그 아래 버전 객체 versionName을 두고, 이미터의
// versions를 그 버전 하나로, exposedVersion과 버전의 version.id를 versionId로 정한다. versionId가
// null이면 InvalidArgument다.
ROCKS_PLUMETOOLS_API Result<PlumeEmitterObjects>
EnsurePlumeInnerEmitter(ObjectRegistry& registry, const ObjectAccessContext& access,
                        ObjectHandle system, StringView name, StringView versionName,
                        Guid versionId) noexcept;

// version(PlumeEmitterVersion) 아래 렌더러 속성 객체 name(type — PlumeRendererProperties 파생)을
// 둔다. 목록에는 넣지 않는다(AssignPlumeRenderers). 새로 만든 객체는 타입 생성자의 기본값
// (기본 binding 포함)이다. type이 렌더러 속성 파생이 아니면 TypeMismatch다.
ROCKS_PLUMETOOLS_API Result<ObjectHandle> EnsurePlumeRenderer(ObjectRegistry& registry,
                                                              const ObjectAccessContext& access,
                                                              ObjectHandle version, TypeId type,
                                                              StringView name) noexcept;

// version의 renderers를 renderers 차례로 통째로 바꾼다(차례가 렌더러 순서 — sortOrderHint가 같을
// 때).
ROCKS_PLUMETOOLS_API Result<void> AssignPlumeRenderers(ObjectRegistry& registry,
                                                       const ObjectAccessContext& access,
                                                       ObjectHandle version,
                                                       Span<const ObjectHandle> renderers) noexcept;

// system의 emitters를 slots 차례로 통째로 바꾼다. 슬롯은 켜짐·Standard 모드다. 빈 이름·null id·
// 같은 id 둘은 InvalidArgument이고 그때 슬롯은 그대로다. 이름 pool 할당 실패는 OutOfMemory다.
ROCKS_PLUMETOOLS_API Result<void>
AssignPlumeEmitterSlots(ObjectRegistry& registry, const ObjectAccessContext& access,
                        NamePool& names, ObjectHandle system,
                        Span<const PlumeEmitterSlotSpec> slots) noexcept;

} // namespace rocks
