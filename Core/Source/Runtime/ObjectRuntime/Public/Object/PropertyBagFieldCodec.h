#pragma once

#include <Object/InstancedStructFieldCodec.h>
#include <Object/PropertyBagField.h>
#include <Serialization/PropertyBagWire.h>

// 필드 codec 사슬의 다섯째 조각으로 PropertyBag 값 codec이다(리플렉션 B9n —
// Docs/Design/ReflectionExtensions.ko.md 28.2·28.3절). wire는 PropertyBag(19)이다: 필드 값은
// 형식 버전 + 서술 수 + 서술들 + (서술이 있으면) 배치 struct의 Record 하나이고, 원소·Map 값
// 자리는 u64 길이 + 같은 내용이다. 담긴 Record는 InstancedStruct 내용과 같은 규칙
// (EncodeStructRecord·DecodeStructValue·InstancedContentScope·깊이 합)으로 쓰고 읽는다.
// PropertyBag.h는 배치를 거쳐 이 사슬을 include하므로 여기서는 완전한 형식 없이 선언만 두고
// 구현은 Private/PropertyBagFieldCodec.cpp다. 배열·정적 배열·Map codec이 InstancedStruct와 함께
// 쓰는 원소 자리 도우미(InstancedContentField·InstancedContentWire·EncodeContentElement·
// DecodeContentElement)도 여기 있다. Object/GeneratedFieldCodec.h로 받는다.
namespace rocks::detail {

// 지금 위치(PropertyBag 필드·멤버)의 값 source를 out에 쓰고 wire PropertyBag을 돌려준다(호출자가
// MatchesSchema를 확인했다). 비어 있으면 버전 + 서술 수 0, 아니면 배치 서술과 Record다. 깊이 합
// (위치 깊이 + 묶음 struct 깊이 ≤ MaxStructDepth) 위반은 InvalidArgument다. 실패하면 out의 내용은
// 정해지지 않는다.
ROCKS_OBJECTRUNTIME_API Result<uint32> EncodePropertyBagField(const PropertyBag& source,
                                                              ArchiveWriter& out,
                                                              FieldEncodeContext& context) noexcept;

// 원소·Map 값 자리의 값 source를 u64 길이 + 같은 내용으로 쓴다(배열·정적 배열·Map codec이 원소
// 하나마다 ElementIndexScope 안에서 부른다).
ROCKS_OBJECTRUNTIME_API Result<void> EncodePropertyBagElement(const PropertyBag& source,
                                                              ArchiveWriter& out,
                                                              FieldEncodeContext& context) noexcept;

// PropertyBag 필드·멤버 하나(지금 위치 — 호출자가 MatchesSchema를 확인했다)를 해석한다. wire가
// PropertyBag이 아니면 TypeMismatch다. 방식은 InstancedStruct와 같다: 검증(target null — 1단계),
// 적용(construction·target 모두 있음 — 2단계). 관찰 자리(construction null·target 있음)는
// InvalidArgument다(관찰 struct는 PropertyBag을 담지 않는다).
//
// 1단계 순서: 2단계 몫 1 청구 → wire 형식(ReadPropertyBagField — 서술 수 상한
// MaxPropertyBagProperties) → 빈 묶음이면 끝 → 형식 버전이 PropertyBagFormatVersion이 아니면
// CorruptData → 서술을 PropertyBagPropertyDesc로 옮김(Scratch) → 서술에서 계산한 TypeId가 Record
// schema와 다르면 CorruptData → AcquirePropertyBagLayout(미등록 형식 NotFound는 decode 정책
// unknownStructType: Reject는 NotFound, ReportAndClear는 UnknownStructType 진단(valueType = 묶음
// TypeId) 뒤 빈 묶음으로 기록 — 진단 받을 곳이 없으면 InvalidArgument. 서술 규칙 위반
// InvalidArgument·AlreadyExists·TypeMismatch는 CorruptData. 그 밖 오류 그대로 — 서술 수 상한은 wire
// 단계가 먼저 CapacityExceeded로 막는다) → 깊이 합 → 판정
// 기록(CollectInstancedStruct) → 배치 struct로 Record 검증(DecodeStructValue).
//
// 2단계는 TakeInstancedStruct로 1단계 판정을 받아 빈 lease면 비우고, 아니면 자리가 같은 배치면 그
// 값 위에, 다르면 그 배치 기본 값(EmplaceLayout — 객체 allocator) 위에 Record를 적용한다. 2단계가
// 실패하는 것은 할당뿐이다.
ROCKS_OBJECTRUNTIME_API Result<void> DecodePropertyBagField(ConstructionContext* construction,
                                                            ObjectHandle owner, PropertyBag* target,
                                                            const FieldView& field,
                                                            FieldDecodeContext& context) noexcept;

// 원소·Map 값 자리의 PropertyBag 하나(u64 길이 + 내용)를 elements에서 읽어 해석한다
// (ReadPropertyBagElement — 내용 규칙은 DecodePropertyBagField와 같다).
ROCKS_OBJECTRUNTIME_API Result<void>
DecodePropertyBagElement(ConstructionContext* construction, ObjectHandle owner, PropertyBag* target,
                         ArchiveReader& elements, FieldDecodeContext& context) noexcept;

// 읽은 서술 stored(ReadPropertyBagField가 모은 것 — 이름은 읽은 byte를 가리킨다)를 scratch 소유
// 서술로 빈 descs에 옮기고, 그 서술 목록에서 계산한 배치 TypeId(PropertyBagLayouts::TypeIdOf)를
// 돌려준다. 저장된 Record schema를 믿지 않고 이 값과 비교하는 데 쓴다(decode 1단계, 참조 번호
// 다시 쓰기). 서술 규칙은 보지 않는다(배치 표 Acquire가 본다). 오류: descs가 비어 있지 않음
// InvalidArgument(손대지 않는다), 할당 실패 OutOfMemory(descs에는 옮긴 만큼 남는다).
ROCKS_OBJECTRUNTIME_API Result<TypeId>
CopyPropertyBagWireDescs(Allocator& scratch, Span<const PropertyBagWireDesc> stored,
                         Array<PropertyBagPropertyDesc>& descs) noexcept;

// 저장된 서술로 배치 표 Acquire가 낸 error가 서술 규칙 위반(InvalidArgument·AlreadyExists·
// TypeMismatch)인지다. 저장된 서술은 쓸 때 검사를 통과했으므로 위반은 손상(CorruptData)으로
// 다룬다 — decode 1단계와 참조 번호 다시 쓰기가 같은 판정을 쓴다. 서술 수 상한(CapacityExceeded)은
// wire 단계가 먼저 막으므로 여기 오지 않는다.
inline bool PropertyBagDescriptorViolation(ErrorCode error) noexcept {
    return error == ErrorCode::InvalidArgument || error == ErrorCode::AlreadyExists ||
           error == ErrorCode::TypeMismatch;
}

// 실행 중 정해지는 struct 내용을 담는 원소·Map 값 형식(InstancedStruct<Base>·PropertyBag)인지다.
// 배열·정적 배열·Map codec이 원소 자리 가지를 하나로 고른다.
template <class T>
struct InstancedContentField {
    static constexpr bool Supported =
        InstancedStructField<T>::Supported || PropertyBagField<T>::Supported;
};

// 그 원소 형식의 wire tag다(InstancedStruct 17·PropertyBag 19).
template <class T>
constexpr uint32 InstancedContentWire() noexcept {
    static_assert(InstancedContentField<T>::Supported);
    return PropertyBagField<T>::Supported ? static_cast<uint32>(WireType::PropertyBag)
                                          : static_cast<uint32>(WireType::InstancedStruct);
}

// 원소·Map 값 자리의 내용 하나를 쓴다(형식에 맞는 Encode*Element).
template <class T>
Result<void> EncodeContentElement(const T& source, ArchiveWriter& out,
                                  FieldEncodeContext& context) noexcept {
    if constexpr (PropertyBagField<T>::Supported) {
        return EncodePropertyBagElement(source, out, context);
    } else {
        return EncodeInstancedStructElement(source, out, context);
    }
}

// 원소·Map 값 자리의 내용 하나를 읽어 해석한다(형식에 맞는 Decode*Element).
template <class T>
Result<void> DecodeContentElement(ConstructionContext* construction, ObjectHandle owner, T* target,
                                  ArchiveReader& elements, FieldDecodeContext& context) noexcept {
    if constexpr (PropertyBagField<T>::Supported) {
        return DecodePropertyBagElement(construction, owner, target, elements, context);
    } else {
        return DecodeInstancedStructElement(construction, owner, target, elements, context);
    }
}

} // namespace rocks::detail
