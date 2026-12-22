#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/PropertyBagTypes.h>
#include <Object/TypeLease.h>

// 매개변수 묶음 배치 표다(Docs/Design/StateTree/02-PropertyBag.ko.md 2.5절 SRD13 — UE
// UPropertyBag::GetOrCreateFromDescs 대응). TypeRegistry마다 하나이고 TypeRegistry가
// 소유한다(TypeRegistry::PropertyBags). 같은 서술 목록이면 같은 배치(같은 묶음 struct)를 나눠 쓴다.
//
// 수명: 묶음 struct는 숨김 표지(TypeFlags::PropertyBag)로 등록한다 — 도구 이름 조회·InstancedStruct
// 형 바꾸기·AcquireValueType·ListTypeVersions가 보지 않는다. 묶음 값이 쥔 lease가 등록을 붙잡고,
// lease가 0인 배치는 생성 스레드의 Collect가 거둔다(Unregister 성공 뒤에만 배치를 해제한다).
//
// 스레드: 표는 TypeRegistry 생성 스레드 전용이다. 생성 스레드 밖의 Acquire는 표를 보지 않고
// TypeRegistry lease를 먼저 얻어 배치를 lease에서 읽는다(등록되지 않은 배치는 WrongThread).
namespace rocks {

class PropertyBagLayout;
class TypeRegistry;

// 배치 해시 입력의 도메인·버전 접두다(SRD12 — 서술 정규 byte열 앞에 붙는다).
inline constexpr char PropertyBagHashDomain[] = "rocks.propertybag.v1";

// 이름에서 만든 서술 id(PropertyBagLayouts::IdFromName)의 해시 도메인이다.
inline constexpr char PropertyBagIdDomain[] = "rocks.propertybag.id.v1";

class ROCKS_OBJECTRUNTIME_API PropertyBagLayouts {
public:
    PropertyBagLayouts(TypeRegistry& types, Allocator& allocator) noexcept;
    ~PropertyBagLayouts();
    PropertyBagLayouts(const PropertyBagLayouts&) = delete;
    PropertyBagLayouts& operator=(const PropertyBagLayouts&) = delete;

    // descs 서술 목록의 묶음 struct lease를 준다(PropertyBagLayoutOf로 배치를 읽는다). 생성
    // 스레드에서는 없으면 검사한 뒤 등록하고, 끝에 Collect를 부른다. 멤버 형식이 RegisterRevision된
    // 낡은 배치(HoldsRetiredType)는 다시 쓰지 않고 새 멤버 모양으로 묶음 struct의 새 revision을
    // 등록한다(리플렉션 B9n4c — 옛 묶음은 옛 배치를 계속 쓴다). 생성 스레드 밖에서는 이미 등록된
    // 낡지 않은 배치만 연다.
    //
    // 오류(reason에 사유):
    //   InvalidArgument — 이름(NameEmpty·NameInvalidCharacters), 종류 범위 밖(UnknownType), id 0
    //                     (TypeIdMissing — 서술 id가 아니라 type id면
    //                     TypeIdMissing·TypeIdUnexpected), 담을 수 없는
    //                     struct(StructNotContainable), 깊이(TooDeep)
    //   AlreadyExists   — 같은 이름(DuplicateName)·같은 id(DuplicateId)
    //   NotFound        — enum·struct·클래스 미등록(TypeNotFound)
    //   Unsupported     — 컨테이너(ContainerPending — SR0a2에서 연다)
    //   CapacityExceeded — 속성 수 상한(TooManyProperties)
    //   WrongThread     — 생성 스레드 밖에서 등록되지 않았거나 낡은 배치(LayoutNotRegistered)
    //   그 밖           — 등록·할당 오류
    //
    // 사용 예:
    //   auto lease = types.PropertyBags().Acquire(descs.View());
    //   if (lease) { const PropertyBagLayout* layout = PropertyBagLayoutOf(lease.Value()); }
    Result<TypeLease> Acquire(Span<const PropertyBagPropertyDesc> descs,
                              PropertyBagError* reason = nullptr) noexcept;

    // 이미 등록된 묶음 struct를 id로 연다(PropertyBag::StructType의 Id — 서술 목록을 모르는 쪽이
    // 쓴다). 어느 스레드에서나 부른다. 등록되지 않았거나 묶음 struct가 아니면 NotFound다. 지금
    // revision을 준다 — 멤버 형식이 바뀌기 전에 만든 묶음의 배치와 다를 수 있으므로, 값과 함께
    // 쓰려면 PropertyBagLayoutOf(lease)를 bag.Layout()과 견준다.
    //
    // 사용 예:
    //   auto lease = types.PropertyBags().AcquireById(bag.StructType().Id());
    Result<TypeLease> AcquireById(TypeId type) noexcept;

    // lease가 0인 배치를 거둔다(Unregister가 성공한 배치만 표에서 빼고 해제한다 — 그사이 lease가
    // 생겨 Busy면 건너뛴다). 새 revision으로 바뀐 옛 배치(B9n4c)는 CollectRetired가 그 레코드를
    // 회수한 뒤에 뺀다. 거둔 수를 돌려준다. 생성 스레드 전용(WrongThread)이다. 다시 들어오면 0이다
    // (Unregister 안에서 불러도 안전하다).
    Result<usize> Collect() noexcept;

    // 표의 배치 수다(생성 스레드 — 거두지 않은 lease 0 배치와 옛 묶음이 쥔 옛 revision 배치 포함).
    usize Count() const noexcept {
        return records_.Size();
    }

    // descs의 묶음 struct ID다(SRD12 — 도메인 접두 + 서술 정규 byte열의 BLAKE3 앞 128 bit). 검사는
    // 하지 않는다.
    static TypeId TypeIdOf(Span<const PropertyBagPropertyDesc> descs) noexcept;

    // 이름에서 결정적으로 만든 서술 id다(리플렉션 B9n3b — Docs/Design/ReflectionExtensions.ko.md
    // 28.5절): 도메인 PropertyBagIdDomain + ASCII 소문자로 바꾼 이름 byte의 BLAKE3 앞 128 bit다
    // (TypeId와 같은 little-endian 두 칸). 텍스트·JSON처럼 사람이 쓴 서술에 id가 없을 때 같은
    // 텍스트가 같은 byte가 되게 쓴다(UE는 NewGuid). 이름 검사는 하지 않는다.
    //
    // 사용 예:
    //   desc.id = PropertyBagLayouts::IdFromName("Speed"); // "speed"와 같은 id
    static Guid IdFromName(StringView name) noexcept;

private:
    // descs를 검사하고 배치를 만들어 등록한다(실패하면 아무것도 남기지 않는다). stale이 있으면 그
    // 기록의 새 revision으로 등록한다(B9n4c — 성공하면 stale은 retired가 된다).
    Result<UniquePtr<PropertyBagLayout>> Build(Span<const PropertyBagPropertyDesc> descs,
                                               TypeId type, PropertyBagLayout* stale,
                                               PropertyBagError& reason) noexcept;

    TypeRegistry& types_;
    Allocator& allocator_;
    Array<UniquePtr<PropertyBagLayout>> records_;
    // records_ 중 retired 기록 수다(0이면 Collect가 옛 revision 갈래를 돌지 않는다).
    usize retiredCount_ = 0;
    bool collecting_ = false;
};

} // namespace rocks
