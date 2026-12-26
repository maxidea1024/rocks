#pragma once

#include <Collision/CollisionTypes.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <SmartObjects/SmartObjectTraceKind.h>

namespace rocks {

// 바닥 trace와 겹침 확인의 값이다(UE FSmartObjectTraceParams — Docs/Design/SmartObject 5.2절).
ROCKS_STRUCT()
struct SmartObjectTraceParams {
    ROCKS_GENERATED_BODY()

    explicit SmartObjectTraceParams(Allocator& allocator) noexcept
        : objectTypes(allocator), profile(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Trace")
    SmartObjectTraceKind kind = SmartObjectTraceKind::Channel;
    ROCKS_PROPERTY(Edit, Category = "Trace", ShowIf = "kind == SmartObjectTraceKind::Channel")
    CollisionChannel traceChannel = CollisionChannel::Visibility;
    // 비면 WorldStatic 채널로 본다(QueryFilter::ByObjectTypes의 규칙).
    ROCKS_PROPERTY(Edit, Category = "Trace", ShowIf = "kind == SmartObjectTraceKind::ObjectTypes")
    Array<CollisionChannel> objectTypes;
    // 충돌 profile의 이름이다. filter 클래스의 생성자가 정할 수 있게 글자로 둔다. World의 profile
    // 테이블에 없으면 Error 뒤 막힌 것으로 본다.
    ROCKS_PROPERTY(Edit, Category = "Trace", ShowIf = "kind == SmartObjectTraceKind::Profile")
    String profile;
    // 단순한 충돌 형상 대신 삼각형으로 본다.
    ROCKS_PROPERTY(Edit, Category = "Trace") bool traceComplex = false;
};

} // namespace rocks
