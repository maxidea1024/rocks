#pragma once

#include <Core/Text/Name.h>
#include <Localization/Text.h>
#include <Object/InstancedStruct.h>
#include <Object/PropertyBagArrayRef.h>
#include <Object/PropertyBagLayout.h>
#include <Object/PropertyBagMapRef.h>
#include <Object/PropertyBagSetRef.h>
#include <Object/PropertyBagTypes.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/ValueSame.h>

// 매개변수 묶음 값이다(Docs/Design/StateTree/02-PropertyBag.ko.md — UE FInstancedPropertyBag 대응).
// 서술 목록으로 실행 중 만든 struct(배치 표 PropertyBagLayouts가 등록한 숨김 struct) 값 하나를
// 담는다. 서술을 바꾸면 새 배치의 새 값을 만들고 같은 id의 값을 옮긴다(UE MigrateToNewBagStruct).
//
// 구성: 값(InstancedStruct — 그 lease가 묶음 struct 등록을 붙잡는다). 배치는 PropertyBagLayoutOf로
// 읽는다. 이동 전용이고 사본은 TryClone이다. 소유 스레드 전용(값 쓰기는 한 스레드)이다.
//
// 사용 예:
//   PropertyBag bag;
//   PropertyBagPropertyDesc speed(allocator);
//   speed.valueType = PropertyBagPropertyType::Float32;
//   if (auto named = speed.name.TryAssign("Speed"); !named) { return named; }
//   const Span<const PropertyBagPropertyDesc> descs(&speed, 1);
//   if (auto added = bag.AddProperties(types, allocator, descs); !added) { return added; }
//   if (auto set = bag.SetFloat64("Speed", 600.0); !set) { return set; }
//   auto speedValue = bag.GetFloat64("Speed");   // 600
namespace rocks {

class ROCKS_OBJECTRUNTIME_API PropertyBag {
public:
    PropertyBag() noexcept = default;
    PropertyBag(PropertyBag&&) noexcept = default;
    PropertyBag& operator=(PropertyBag&&) noexcept = default;
    PropertyBag(const PropertyBag&) = delete;
    PropertyBag& operator=(const PropertyBag&) = delete;

    // 비어 있는지다(서술 0개 — 값 없음).
    bool IsEmpty() const noexcept {
        return value_.IsEmpty();
    }

    // 배치다(비어 있으면 nullptr). 이 값이 바뀌거나 소멸할 때까지 유효하다.
    const PropertyBagLayout* Layout() const noexcept {
        return PropertyBagLayoutOf(value_.Type());
    }

    // 서술 목록이다(비어 있으면 빈 목록).
    Span<const PropertyBagPropertyDesc> Descs() const noexcept;

    // id·이름(ASCII 대소문자 무시)의 서술이다(없으면 nullptr).
    const PropertyBagPropertyDesc* FindDescById(Guid id) const noexcept;
    const PropertyBagPropertyDesc* FindDescByName(StringView name) const noexcept;

    // 담긴 묶음 struct의 lease·값 주소다(비어 있으면 빈 lease·nullptr — 경로·codec이 쓴다).
    const TypeLease& StructType() const noexcept {
        return value_.Type();
    }

    const void* Data() const noexcept {
        return value_.Data();
    }

    void* Data() noexcept {
        return value_.Data();
    }

    // 비운다(값을 소멸하고 lease를 놓는다 — 배치는 생성 스레드의 Collect가 거둔다).
    void Reset() noexcept {
        value_.Reset();
    }

    // 깊은 사본을 allocator로 만든다(같은 배치를 공유한다). 실패해도 이 값은 그대로다.
    Result<PropertyBag> TryClone(Allocator& allocator) const noexcept;

    // 배치 lease(PropertyBagLayouts::Acquire의 결과 — 묶음 struct)로 그 배치의 기본 값을 만들어 이
    // 값을 바꾼다(옛 값은 옮기지 않는다 — 값 복원 codec·경로가 쓴다). lease가 묶음 struct가 아니면
    // InvalidArgument, 할당 실패는 OutOfMemory다. 실패하면 이 값은 그대로다(lease는 소비한다).
    //
    // 사용 예:
    //   auto lease = types.PropertyBags().Acquire(descs);
    //   if (lease) { if (auto made = bag.EmplaceLayout(Move(lease.Value()), allocator); !made)
    //   {...} }
    Result<void> EmplaceLayout(TypeLease layout, Allocator& allocator) noexcept;

    // ---- 서술 변경(UE AddProperties·RemovePropertiesByName·RenameProperty·ReorderProperty·
    // DuplicateProperty·MigrateToNewBagStruct). 모두 새 서술 목록의 새 값(types의 배치 표·
    // allocator)을 만든 뒤 같은 id의 값을 옮기고 바꾼다 — 실패하면 이 값은 그대로다. 오류는
    // PropertyBagLayouts::Acquire와 같고 reason에 사유를 쓴다. 이름은 ASCII 대소문자 무시다. ----

    // 서술을 더한다. id가 0인 서술은 새 Guid를 받는다. 같은 이름이 있으면 overwrite가 참일 때
    // 그 서술을 바꾸고(같은 자리, 값은 옮기기 규칙), 거짓이면 AlreadyExists(DuplicateName)다.
    Result<void> AddProperties(TypeRegistry& types, Allocator& allocator,
                               Span<const PropertyBagPropertyDesc> descs, bool overwrite = true,
                               PropertyBagError* reason = nullptr) noexcept;

    // 이름들의 서술을 지운다(없는 이름은 NotFound — PropertyNotFound).
    Result<void> RemoveProperties(TypeRegistry& types, Allocator& allocator,
                                  Span<const StringView> names,
                                  PropertyBagError* reason = nullptr) noexcept;

    // from 서술의 이름을 to로 바꾼다(id·값 그대로). from이 없으면 NotFound, to가 다른 서술의
    // 이름이면 AlreadyExists, to가 쓸 수 없는 이름이면 InvalidArgument다.
    Result<void> RenameProperty(TypeRegistry& types, Allocator& allocator, StringView from,
                                StringView to, PropertyBagError* reason = nullptr) noexcept;

    // source 서술을 target 서술의 앞(insertBefore) 또는 뒤로 옮긴다(UE ReorderProperty). 둘 중
    // 하나가 없으면 NotFound다. 같은 서술이면 아무것도 하지 않는다.
    Result<void> ReorderProperty(TypeRegistry& types, Allocator& allocator, StringView source,
                                 StringView target, bool insertBefore = true,
                                 PropertyBagError* reason = nullptr) noexcept;

    // name 서술을 복제해 끝에 더한다(UE DuplicateProperty — 새 id, 값 복사). newName이 비어 있지
    // 않으면 그 이름을 쓰고, 아니면 UE 번호 규칙(Speed → Speed_2, Speed_2 → Speed_3 — 처음 빈
    // 이름)으로 정해 newName(있으면)에 쓴다.
    Result<void> DuplicateProperty(TypeRegistry& types, Allocator& allocator, StringView name,
                                   String* newName = nullptr,
                                   PropertyBagError* reason = nullptr) noexcept;

    // 서술 목록을 descs로 바꾸고 같은 id의 값을 옮긴다(UE MigrateToNewBagStruct). 맞지 않아 옮기지
    // 못한 서술 id를 skipped(있으면)에 더한다(SRD14). descs가 비면 비운다.
    Result<void> MigrateTo(TypeRegistry& types, Allocator& allocator,
                           Span<const PropertyBagPropertyDesc> descs,
                           Array<Guid>* skipped = nullptr,
                           PropertyBagError* reason = nullptr) noexcept;

    // source의 값을 이 묶음의 같은 id(ById)·같은 이름(ByName) 속성으로 옮긴다(2.1절 옮기기 규칙 —
    // 호환이면 복사(Object·SoftObject는 대상 클래스·interface를 만족, Class는 Base 파생), 수끼리는
    // 변환, 그 밖은 skipped). 할당 실패는 OutOfMemory다(그때 일부 값은 옮겨졌을 수 있다).
    Result<void> CopyMatchingValuesById(const PropertyBag& source,
                                        Array<Guid>* skipped = nullptr) noexcept;
    Result<void> CopyMatchingValuesByName(const PropertyBag& source,
                                          Array<Guid>* skipped = nullptr) noexcept;

    // ---- 값 읽기·쓰기(UE GetValue*·SetValue*). 이름이 없으면 NotFound, 종류가 맞지 않으면
    // TypeMismatch다. enum 값은 선언된 값(Flags는 선언 비트의 OR)이어야 하고(InvalidArgument),
    // Class 값은 Base의 파생이어야 한다(TypeMismatch — 미등록 NotFound, 0은 null). weak Object 값은
    // handle을 그대로 둔다 — 대상 확인은 ObjectRegistry를 쥔 쓰기 경로(경로 연산 — SR0b)가
    // 한다. ----

    // 그 멤버의 값을 out(그 종류 칸 — out의 allocator로 문자열 복사)에 담는다. struct 멤버는
    // Unsupported다(GetStruct를 쓴다).
    Result<void> GetValue(StringView name, FieldValue& out) const noexcept;

    // value(그 멤버의 종류 — 수는 같은 종류, enum은 같은 enum ID)를 쓴다. 좁은 수 종류의 범위 밖
    // 값은 Overflow다. struct 멤버는 Unsupported다(SetStruct를 쓴다).
    Result<void> SetValue(StringView name, const FieldValue& value) noexcept;

    // 수(Bool·정수·실수·enum)를 int64·uint64·double로 읽는다(UE GetPropertyAsInt64 등 — 실수는
    // 0 쪽으로 자른다). 수가 아닌 멤버는 TypeMismatch다.
    Result<bool> GetBool(StringView name) const noexcept;
    Result<int64> GetInt64(StringView name) const noexcept;
    Result<uint64> GetUInt64(StringView name) const noexcept;
    Result<double> GetFloat64(StringView name) const noexcept;

    // 수 멤버에 쓴다(멤버 종류로 변환 — 좁은 정수 종류의 범위 밖·음수의 부호 없는 종류·Float32
    // 범위 밖 유한 값·NaN의 Bool·정수 변환은 Overflow, UE는 자른다). enum 멤버는 SetEnum을
    // 쓴다(TypeMismatch).
    Result<void> SetBool(StringView name, bool value) noexcept;
    Result<void> SetInt64(StringView name, int64 value) noexcept;
    Result<void> SetUInt64(StringView name, uint64 value) noexcept;
    Result<void> SetFloat64(StringView name, double value) noexcept;

    // String·Name·Text 멤버다. GetString의 view는 다음 쓰기 전까지 유효하다.
    Result<StringView> GetString(StringView name) const noexcept;
    Result<void> SetString(StringView name, StringView value) noexcept;
    Result<Name> GetName(StringView name) const noexcept;
    Result<void> SetName(StringView name, Name value) noexcept;
    Result<Text> GetText(StringView name) const noexcept;
    Result<void> SetText(StringView name, const Text& value) noexcept;

    // enum 멤버다(enumType이 멤버의 enum ID가 아니면 TypeMismatch — UE SetValueEnum과 같다,
    // 선언되지 않은 값은 InvalidArgument).
    Result<int64> GetEnum(StringView name, TypeId enumType) const noexcept;
    Result<void> SetEnum(StringView name, TypeId enumType, int64 value) noexcept;

    // struct 멤버 값의 주소다(structType이 멤버의 struct ID가 아니면 TypeMismatch). 반환 주소는 이
    // 묶음이 바뀌거나 소멸할 때까지 유효하다. SetStruct는 value(그 struct 값)를 깊게 복사한다.
    Result<const void*> GetStruct(StringView name, TypeId structType) const noexcept;
    Result<void> SetStruct(StringView name, TypeId structType, const void* value) noexcept;

    // ---- 컨테이너 멤버(UE GetArrayRef·GetMutableArrayRef·GetSetRef·GetMapRef — 2.13절). View는
    // 읽기, Ref는 쓰기다. 이름이 없으면 NotFound, 그 컨테이너가 아니면 TypeMismatch다. 돌려준
    // View·Ref는 배치를 lease 없이 가리키므로 이 묶음의 서술 변경·대입·Reset·이동(원천 쪽)·소멸
    // 전까지만 유효하다. 단일 값 API(GetValue·SetValue·GetInt64 등)는 컨테이너 멤버에
    // TypeMismatch다. ----
    Result<PropertyBagArrayView> GetArray(StringView name) const noexcept;
    Result<PropertyBagArrayRef> GetMutableArray(StringView name) noexcept;
    Result<PropertyBagSetView> GetSet(StringView name) const noexcept;
    Result<PropertyBagSetRef> GetMutableSet(StringView name) noexcept;
    Result<PropertyBagMapView> GetMap(StringView name) const noexcept;
    Result<PropertyBagMapRef> GetMutableMap(StringView name) noexcept;

private:
    // 이름 멤버가 kind 컨테이너면 그 번호다(없으면 NotFound, 다른 종류면 TypeMismatch).
    Result<usize> ContainerIndex(StringView name, ValueKind kind) const noexcept;
    // 번호 멤버의 상자 값 주소다(칸 structure).
    void* MemberBox(usize index) const noexcept;

    // 서술 목록 descs로 새 값을 만들어 같은 id 값을 옮긴 뒤 바꾼다(변경 함수의 공통 끝).
    Result<void> Rebuild(TypeRegistry& types, Allocator& allocator,
                         Span<const PropertyBagPropertyDesc> descs, Array<Guid>* skipped,
                         PropertyBagError* reason) noexcept;
    // 이름 멤버의 번호와 값 칸이다(없으면 NotFound).
    Result<usize> MemberIndex(StringView name) const noexcept;

    InstancedStruct<> value_;
};

namespace detail {

// PropertyBag 값 복사(리플렉션 B9n — Detach·대입 묶음 상자)는 TryClone이다(같은 배치, 깊은 사본).
template <>
struct ValueCopy<PropertyBag> {
    static constexpr bool Supported = true;

    static Result<void> Copy(PropertyBag& destination, const PropertyBag& source,
                             Allocator& allocator) noexcept {
        auto cloned = source.TryClone(allocator);
        if (!cloned) {
            return Result<void>::Failure(cloned.Error());
        }

        destination = Move(cloned.Value());
        return Result<void>::Success();
    }
};

// PropertyBag 값 트리 검증(리플렉션 B9n — 상자 붙이기·setter 경유의 검증 hook,
// Docs/Design/CurveData/README.ko.md 9.1절)은 InstancedStruct와 같이 묶음 struct의 등록
// validateTree다(비어 있거나 트리에 hook이 없으면 통과 — 묶음 멤버 struct의 hook을 본다).
template <>
struct ValueValidate<PropertyBag> {
    static constexpr bool HasHook = true;

    static Result<void> Run(const PropertyBag& value) noexcept {
        if (value.IsEmpty()) {
            return Result<void>::Success();
        }

        const RuntimeStructOps& ops = value.StructType().StructOps();
        if (!ops.validateTree) {
            return Result<void>::Success();
        }

        return StructValidationResult(ops.validateTree(value.Data()));
    }
};

// PropertyBag은 setter 같음으로 비교하지 않는다(InstancedStruct와 같다 — 늘 다르다, CN-D15). 묶음
// 같음은 ObjectSerialization PropertyBagIdentical이다.
template <>
struct ValueSame<PropertyBag> {
    static constexpr bool Supported = false;

    static bool Same(const PropertyBag&, const PropertyBag&) noexcept {
        return false;
    }
};

} // namespace detail

} // namespace rocks
