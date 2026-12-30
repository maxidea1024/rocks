#pragma once

#include <Meta/TypeSchema.h>

namespace rocks {

class TypeLease;
struct RuntimeStructFieldOps;

// 클래스 필드 하나의 값 형식이다(Docs/Design/StateTree 13.2절). 경로를 미리 풀어 두고 나중에 같은
// 필드를 읽는 쪽이 쥔다. 스크립트 클래스는 실행 중에 다시 등록될 수 있고, 그때 같은 id 필드의
// 형식이 바뀌었으면 풀어 둔 값 자리로 읽을 수 없다. C++ 클래스의 필드는 늘 그대로다.
//
// 사용 예:
//   const ObjectFieldShape shape = ObjectFieldShape::Of(type, type.FieldIndex(field));
//   ...
//   auto opened = view.Open(registry, access, object, classType, field, &shape);
//
// 수명: 포인터는 비교에만 쓴다. 값을 만든 type의 lease를 쥐는 동안만 뜻이 있다(그래야 새 등록이
// 같은 주소를 다시 쓰지 않는다).
struct ROCKS_OBJECTRUNTIME_API ObjectFieldShape {
    ValueType value{};
    ValueType element{};
    ValueType key{};
    // 정적 배열의 원소 수(배열이면 상한)다.
    uint32 maxElements = 0;
    // 대상 enum의 underlying이다(그 밖은 Opaque).
    ValueKind underlying = ValueKind::Opaque;
    // 대상 struct·enum과 Map 키 enum의 native 키다. 런타임 struct는 배치의 주소다.
    const void* valueNativeType = nullptr;
    const void* keyNativeType = nullptr;
    // 객체 밖 필드가 C++ 형식 상자면 그 값 자리 표다.
    const RuntimeStructFieldOps* box = nullptr;

    // type의 field번째 필드의 것이다(범위 밖은 Fatal).
    static ObjectFieldShape Of(const TypeLease& type, usize field) noexcept;

    bool Matches(const ObjectFieldShape& other) const noexcept;
};

} // namespace rocks
