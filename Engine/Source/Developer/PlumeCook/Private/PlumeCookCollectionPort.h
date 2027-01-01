#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Object/ObjectHandle.h>

// 컬렉션의 객체·포트 타입 매개변수 하나의 실제 객체다(Docs/Design/Plume/12-GameplayIntegration/
// 12.11-Pu11a1CollectionCompile.ko.md 12.11.6절 — 기본 인스턴스 override가 앞선다). 객체가 비었으면
// null handle이다. handle은 열린 패키지가 닫힐 때까지(대상 쿠킹 끝) 유효하다.
namespace rocks {

struct PlumeCookCollectionPort {
    explicit PlumeCookCollectionPort(Allocator& allocator) noexcept : name(allocator) {
    }

    // 컬렉션 철자의 전체 이름(NPC.<namespace>.<이름>)이다.
    String name;
    ObjectHandle object;
};

} // namespace rocks
