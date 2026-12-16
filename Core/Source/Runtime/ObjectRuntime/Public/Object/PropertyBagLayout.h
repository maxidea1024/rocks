#pragma once

#include <Core/Containers/Array.h>
#include <Object/ExternalFieldOps.h>
#include <Object/PropertyBagTypes.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>

// 매개변수 묶음 배치 하나다(Docs/Design/StateTree/02-PropertyBag.ko.md 2.2·2.5절 — UE UPropertyBag
// 대응). 서술 목록, 그 목록으로 만든 런타임 struct 배치(XF10 ErasedStructLayout — 멤버 id는 서술
// id), 등록한 struct의 TypeId·token을 쥔다. 배치 표(PropertyBagLayouts)가 만들고 소유한다 — 묶음
// 값(PropertyBag)은 등록된 struct의 lease만 쥐고 배치는 PropertyBagLayoutOf(lease)로 읽는다.
// 등록된 동안 바뀌지 않으므로 lease를 쥔 어느 스레드에서나 읽을 수 있다.
namespace rocks {

class PropertyBagLayouts;

class ROCKS_OBJECTRUNTIME_API PropertyBagLayout {
public:
    // 서술 번호가 없다는 표지다(FindById·FindByName).
    static constexpr usize NoProperty = NumericLimits<usize>::Max();

    explicit PropertyBagLayout(Allocator& allocator) noexcept;
    ~PropertyBagLayout();
    PropertyBagLayout(const PropertyBagLayout&) = delete;
    PropertyBagLayout& operator=(const PropertyBagLayout&) = delete;

    // 등록한 묶음 struct의 ID(서술 해시 — PropertyBagLayouts::TypeIdOf)다.
    TypeId Type() const noexcept {
        return type_;
    }

    // 서술 목록이다(사용자 순서 — 멤버 순서와 같다).
    Span<const PropertyBagPropertyDesc> Descs() const noexcept {
        return descs_.View();
    }

    usize PropertyCount() const noexcept {
        return descs_.Size();
    }

    // id·이름(ASCII 대소문자 무시 — NameTextEquals)의 서술 번호다(없으면 NoProperty).
    usize FindById(Guid id) const noexcept;
    usize FindByName(StringView name) const noexcept;

    // index 멤버의 값 형식이다(enum·struct는 type이 그 ID, Object·SoftObject·Class는 대상 클래스).
    const ValueType& MemberType(usize index) const noexcept {
        return fields_[index].value;
    }

    // index 멤버가 상자 멤버(Name·Text — 칸 structure가 상자 값)인지다.
    bool IsBoxed(usize index) const noexcept {
        return members_[index].box != nullptr;
    }

    // index struct 멤버의 값 연산이다(struct가 아니면 nullptr).
    const RuntimeValueOps* MemberInner(usize index) const noexcept {
        return members_[index].inner;
    }

    // index 멤버 값 형식(enum·struct·Object·SoftObject 대상 클래스·interface, Class Base)의
    // lease다(그 밖은 빈 lease). 배치가 쥐므로 배치가 등록된 동안 그 형식의 Unregister는 Busy다
    // (2.5절).
    const TypeLease& MemberTypeLease(usize index) const noexcept {
        return typeLeases_[index];
    }

    // 배치를 만든 TypeRegistry다(Class 값 쓰기의 파생 판정 — 배치보다 오래 산다).
    TypeRegistry& Types() const noexcept {
        return *types_;
    }

    // 런타임 struct 배치다(값 칸 — detail::ErasedStructSlots — 의 순서가 서술 순서다).
    const detail::ErasedStructLayout& StructLayout() const noexcept {
        return layout_;
    }

private:
    friend class PropertyBagLayouts;

    Array<PropertyBagPropertyDesc> descs_;
    Array<FieldSchema> fields_;
    Array<detail::ErasedStructMember> members_;
    Array<RuntimeStructFieldOps> fieldOps_;
    // struct 멤버의 값 연산이다(값 연산이 typeLeases_ 레코드를 가리킨다).
    Array<RuntimeValueOps> inners_;
    // 멤버마다 값 형식 lease다(MemberTypeLease).
    Array<TypeLease> typeLeases_;
    // 상자 멤버(Name·Text)의 상자 함수표다(멤버가 가리킨다 — 배치보다 오래 산다).
    Array<RuntimeExternalFieldOps> boxes_;
    detail::ErasedStructLayout layout_;
    TypeRegistry* types_ = nullptr;
    TypeId type_{};
    TypeRegistrationToken token_{};
};

// lease(묶음 struct — PropertyBagLayouts가 등록한 것)의 배치다. 묶음 struct가 아니면(빈 lease 포함)
// nullptr이다. 반환 포인터는 lease가 있는 동안 유효하다.
ROCKS_OBJECTRUNTIME_API const PropertyBagLayout*
PropertyBagLayoutOf(const TypeLease& lease) noexcept;

} // namespace rocks
