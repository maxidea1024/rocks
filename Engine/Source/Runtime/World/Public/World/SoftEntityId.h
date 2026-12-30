#pragma once

#include <Base/Guid.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <World/EntityRef.h>

namespace rocks {

// 저장·쿠킹되는 World 객체 약한 참조다(Docs/Design/WorldEditing.ko.md 2.5절 — EIP 957행의 셀 사이
// 영속 관계, 레벨 스크립트·게임 데이터의 World 객체 참조). 값은 EntityRef와 같다: entity는 필드
// 주인이 속한 Level 기준으로 고른 값(같은 Level이면 대상의 원래 entityGuid, 다른 Level이면 대상의
// Entity ID — WE-D19)이고 subPath는 Actor 아래 객체 경로다. 풀기는 World::Resolve(값, 필드 주인의
// Level)이고 상주하지 않으면 null handle이다. 패키지 정보를 담지 않으므로 에셋 색인 참조·쿠킹
// 폐포를 만들지 않는다. Sparks는 Guid 값을 보이지 못하므로(RMC2601) 스크립트 노출은 Sparks 쪽
// 형식이 생길 때 정한다.
//
// 사용 예(ownerLevel의 Actor가 대상 target을 가리키게):
//   auto ref = world.MakeEntityRef(allocator, target, ownerLevel);
//   if (ref) { (void)field.Assign(ref.Value()); }
//   auto value = field.ToRef(allocator);
//   const ObjectHandle resolved = value ? world.Resolve(value.Value(), ownerLevel) :
//   ObjectHandle{};
ROCKS_STRUCT()
struct SoftEntityId {
    ROCKS_GENERATED_BODY()

    explicit SoftEntityId(Allocator& allocator) noexcept : subPath(allocator) {
    }

    // 비어 있으면(entity 0) 아무것도 가리키지 않는다.
    bool IsNull() const noexcept {
        return entity == Guid{};
    }

    // ref의 값을 담는다. 경로를 담지 못하면(할당 실패) OutOfMemory이고 값은 바뀌지 않는다.
    Result<void> Assign(const EntityRef& ref) noexcept {
        if (auto copied = subPath.TryAssign(ref.subPath.View()); !copied) {
            return copied;
        }

        entity = ref.entity;
        return Result<void>::Success();
    }

    // 같은 값의 EntityRef다(경로는 allocator로 복사한다). 할당 실패는 OutOfMemory다.
    Result<EntityRef> ToRef(Allocator& allocator) const noexcept {
        EntityRef ref(allocator);
        ref.entity = entity;
        if (auto copied = ref.subPath.TryAssign(subPath.View()); !copied) {
            return Result<EntityRef>::Failure(copied.Error());
        }

        return Result<EntityRef>::Success(Move(ref));
    }

    ROCKS_PROPERTY() Guid entity;
    ROCKS_PROPERTY() String subPath;
};

} // namespace rocks
