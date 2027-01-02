#pragma once

#include <Core/Error.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <World/SoftEntityId.h>

namespace rocks {

// 식생이 놓인 바닥 하나다(Docs/Design/Foliage 8.4절 — UE FFoliageInstanceBaseInfo). 칸 컴포넌트가
// 표로 갖고 인스턴스는 번호로 가리킨다. 리플렉션 값이라 레벨을 복제하면 바닥도 사본의 것으로
// 바뀐다.
ROCKS_STRUCT()
struct ROCKS_FOLIAGE_API FoliageBaseRef {
    ROCKS_GENERATED_BODY()

    explicit FoliageBaseRef(Allocator& allocator) noexcept : component(allocator) {
    }

    // 값을 out에 복사한다. 오류: 할당 실패.
    Result<void> CopyTo(FoliageBaseRef& out) const noexcept {
        out.worldTransform = worldTransform;
        out.component.entity = component.entity;
        return out.component.subPath.TryAssign(component.subPath.View());
    }

    // 같은 바닥 컴포넌트를 가리키는지다(변환은 보지 않는다).
    bool IsSameComponent(const FoliageBaseRef& other) const noexcept {
        return component.entity == other.component.entity &&
               component.subPath.View() == other.component.subPath.View();
    }

    // 같은 바닥 컴포넌트이고 식생을 맞춘 때의 변환도 같은지다. 거짓이면 두 식생을 옮길 거리가
    // 다르므로 바닥 번호를 나눠 쓸 수 없다.
    bool IsSameBase(const FoliageBaseRef& other) const noexcept {
        return IsSameComponent(other) &&
               worldTransform.translation == other.worldTransform.translation &&
               worldTransform.rotation == other.worldTransform.rotation &&
               worldTransform.scale == other.worldTransform.scale;
    }

    // 바닥 컴포넌트다. 칸 액터의 Level을 기준으로 푼다(World::Resolve).
    ROCKS_PROPERTY() SoftEntityId component;

    // 식생을 마지막으로 맞춘 때의 월드 변환이다. 식생을 열지 않은 동안 바닥이 움직였으면 지금
    // 변환과 이것의 차이만큼 옮긴다.
    ROCKS_PROPERTY() Transform worldTransform;
};

} // namespace rocks
