#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/ObjectFieldShape.h>
#include <Object/ObjectHandle.h>
#include <Object/PropertyBag.h>
#include <Object/ValueLocation.h>
#include <PropertyBinding/PropertyCopy.h>

namespace rocks {

struct ObjectAccessContext;
class ObjectRegistry;
class TypeLease;

// 매개변수 묶음의 멤버 하나와 객체의 같은 이름 필드 사이를 옮기는 길이다(Docs/Design/StateTree
// 13.4절). 스크립트 노드가 입력을 객체에 쓰고 출력을 읽어 온다. 한 번 풀어 두고 거듭 쓴다.
//
// 사용 예:
//   auto link = PropertyBagObjectLink::ToObject(registry, access, objectType, inputs, desc);
//   if (!link) { return link.Error(); }
//   auto written = link.Value().Write(registry, access, object, inputs);
//
// 수명: 만들 때의 objectType과 묶음 배치의 lease를 쥐는 동안만 쓴다. 스레드: registry를 가진 쪽
// 스레드 전용이다.
class ROCKS_PROPERTYBINDING_API PropertyBagObjectLink {
public:
    // bag의 멤버 desc를 objectType의 같은 이름 필드에 쓰는 길이다. 이름은 대소문자를 가린다. 값의
    // 종류와 형식이 같아야 하고 수를 바꾸지 않는다. 참조는 필드가 받는 클래스의 파생이면 된다.
    // 오류: 그 이름의 필드가 없으면 NotFound, 형식이 맞지 않으면 TypeMismatch, 값 자리를 주지 않는
    // 필드면 Unsupported.
    static Result<PropertyBagObjectLink> ToObject(ObjectRegistry& registry,
                                                  const ObjectAccessContext& access,
                                                  const TypeLease& objectType,
                                                  const PropertyBag& bag,
                                                  const PropertyBagPropertyDesc& desc) noexcept;

    // 필드를 읽어 bag의 멤버 desc에 쓰는 길이다. 규칙과 오류는 ToObject와 같다.
    static Result<PropertyBagObjectLink> FromObject(ObjectRegistry& registry,
                                                    const ObjectAccessContext& access,
                                                    const TypeLease& objectType,
                                                    const PropertyBag& bag,
                                                    const PropertyBagPropertyDesc& desc) noexcept;

    // 묶음 멤버의 서술 id다.
    const Guid& Property() const noexcept {
        return property_;
    }

    // bag의 값을 object의 필드에 쓴다(ToObject로 만든 길). 필드의 setter와 통지를 거친다. 오류:
    // bag의 배치가 만들 때와 다르거나 FromObject로 만든 길이면 InvalidArgument, 다시 등록된
    // 클래스에서 필드의 형식이 바뀌었으면 Unsupported, ObjectFieldEdit의 오류.
    Result<void> Write(ObjectRegistry& registry, const ObjectAccessContext& access,
                       ObjectHandle object, const PropertyBag& bag) const noexcept;

    // object의 필드를 읽어 bag에 쓴다(FromObject로 만든 길). allocator는 bag의 것이다. 실패하면
    // bag의 값은 그대로다. 오류는 Write와 같고 필드를 여는 오류는 ObjectFieldView의 것이다.
    Result<void> Read(ObjectRegistry& registry, const ObjectAccessContext& access,
                      ObjectHandle object, PropertyBag& bag, Allocator& allocator) const noexcept;

private:
    PropertyBagObjectLink() noexcept = default;

    static Result<PropertyBagObjectLink>
    Make(ObjectRegistry& registry, const ObjectAccessContext& access, const TypeLease& objectType,
         const PropertyBag& bag, const PropertyBagPropertyDesc& desc, bool toObject) noexcept;
    bool Accepts(const PropertyBag& bag, bool toObject) const noexcept;

    // copy.source가 묶음, copy.target이 객체 필드다. 단계 번호는 쓰지 않는다.
    PropertyCopy copy_;
    ValueLocationStep bagStep_;
    const PropertyBagLayout* layout_ = nullptr;
    Guid property_{};
    TypeId classType_{};
    Guid field_{};
    ObjectFieldShape shape_{};
    bool toObject_ = false;
};

} // namespace rocks
