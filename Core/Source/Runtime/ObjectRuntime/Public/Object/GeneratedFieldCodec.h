#pragma once

#include <Base/TypeTraits.h>
#include <Object/ContainerValueOps.h>
#include <Object/StaticArrayFieldCodec.h>
#include <Object/ValueCopy.h>

// 필드 codec이다(Docs/Design/ReflectionFoundations.ko.md 4.6·5.6·6.4절). 생성 헤더와 직렬화기는
// 이 헤더 하나만 include한다. codec은 앞 조각을 include하는 사슬로 나뉜다: 단일 값 wire 쓰기
// (Object/FieldValueWire.h — WriteValueWire·EncodeFieldWire), 읽기·보고와 공용 판정
// (Object/FieldValueParse.h — ReadValueWire·ReportParsedValue·ParseFieldValue), struct 값
// (Object/StructFieldCodec.h — EncodeStructRecord·DecodeStructValue), 배열
// (Object/ArrayFieldCodec.h — EncodeArrayField·DecodeArrayField), Optional
// (Object/OptionalFieldCodec.h — EncodeOptionalField·DecodeOptionalField), Map·Set
// (Object/MapFieldCodec.h — EncodeMapField·DecodeMapField), 정적
// 배열(Object/StaticArrayFieldCodec.h — EncodeStaticArrayField·DecodeStaticArrayField). 이 헤더에는
// 멤버 값 codec(EncodeMemberValue·EncodeStructMember·DecodeStructMember), 생성
// thunk(EncodeGeneratedField· DecodeGeneratedField·StructFieldOps)와 수동 함수표용 범용
// codec(EncodeThroughFieldValue· DecodeThroughFieldValue)이 있다.
namespace rocks::detail {

// 지금 위치(context.Field())의 멤버 값 source를 out에 쓰고 wire tag를 돌려준다(클래스 필드·struct
// 멤버 공용 — 호출자가 MatchesSchema를 확인했다). 배열은 컨테이너를 제자리로(ValueArray·
// RecordList), Optional은 EncodeOptionalField, Map·Set은 EncodeMapField, struct는 등록 struct(지금
// 위치의 structure — MatchesStructView가 아니면 TypeMismatch)로 중첩 Record를, 단일 값은
// EncodeFieldWire로 쓴다. String·경로·배열 원소는 복사하지 않는다(ArchiveWriter가 성장 전에 크기
// 한도를 검사하고, owner 밖 버퍼는 encode 고정 또는 Required 검사 중 표시가 지킨다).
template <class Member>
Result<uint32> EncodeMemberValue(const Member& source, ArchiveWriter& out,
                                 FieldEncodeContext& context) noexcept {
    if constexpr (StaticArrayField<Member>::Supported) {
        return EncodeStaticArrayField(source, out, context);
    } else if constexpr (ArrayField<Member>::Supported) {
        return EncodeArrayField(source, out, context);
    } else if constexpr (OptionalField<Member>::Supported) {
        return EncodeOptionalField(source, out, context);
    } else if constexpr (MapField<Member>::Supported) {
        return EncodeMapField(source, out, context);
    } else if constexpr (InstancedStructField<Member>::Supported) {
        return EncodeInstancedStructField(source, out, context);
    } else if constexpr (PropertyBagField<Member>::Supported) {
        return EncodePropertyBagField(source, out, context);
    } else if constexpr (ReflectedStructField<Member>::Supported) {
        if (!MatchesStructView<Member>(context)) {
            return Result<uint32>::Failure(ErrorCode::TypeMismatch);
        }

        return EncodeStructRecord(context.Current()->structure, &source, out, context);
    } else if constexpr (IsSameV<Member, Text>) {
        // Text(리플렉션 B9l)는 노드를 복사하지 않고 영속 형태를 바로 쓴다.
        if (auto written = WriteTextValue(out, source, context); !written) {
            return Result<uint32>::Failure(written.Error());
        }

        return Result<uint32>::Success(static_cast<uint32>(WireType::Text));
    } else {
        FieldValue value(context.Scratch());
        StringView text;
        value.kind = FieldValueKind<Member>();
        if constexpr (IsSameV<Member, String>) {
            text = source.View();
        } else if constexpr (SoftReferenceField<Member>::Supported) {
            value.guid = source.asset.value;
            text = source.objectPath.View();
        } else {
            if (auto copied = CopyFieldValue(source, value); !copied) {
                return Result<uint32>::Failure(copied.Error());
            }
        }

        return EncodeFieldWire(out, context, value, text, StaticReferenceNative<Member>());
    }
}

// 생성(또는 수동) struct 멤버 encode thunk다. 멤버를 복사하지 않고 직접 쓴다. Owner는 함수표를
// 내는 struct(파생 — 리플렉션 B9k)이고 멤버 포인터는 선언 struct(base일 수 있다)의 것이다:
// structValue를 Owner로 캐스트한 뒤 멤버 포인터를 쓰므로 base 하위 객체의 offset이 0이 아니어도
// 바르다.
template <class Owner, auto MemberPointer>
Result<uint32> EncodeStructMember(const RuntimeStructFieldOps&, const void* structValue,
                                  ArchiveWriter& out, FieldEncodeContext& context) noexcept {
    using Traits = StructMemberPointer<decltype(MemberPointer)>;
    using S = Owner;
    static_assert(IsBaseOfV<typename Traits::Owner, Owner>);
    using Member = typename Traits::Member;
    static_assert(FieldValueKind<Member>() != ValueKind::Opaque);
    if (!MatchesSchema<Member>(context.Field())) {
        return Result<uint32>::Failure(ErrorCode::TypeMismatch);
    }

    return EncodeMemberValue(static_cast<const S*>(structValue)->*MemberPointer, out, context);
}

// 값 전체를 payload 하나로 읽는 컨테이너 형식인지다(정적 배열·배열·Map·Set·InstancedStruct·
// PropertyBag). Optional과 struct는 아니다.
template <class Member>
inline constexpr bool IsContainerValueV =
    StaticArrayField<Member>::Supported || ArrayField<Member>::Supported ||
    MapField<Member>::Supported || InstancedStructField<Member>::Supported ||
    PropertyBagField<Member>::Supported;

// 컨테이너 값 하나를 읽는다: target이 null이면 1단계(값 없이 검증), 아니면 target에 쓴다(배열·Map·
// Set은 비우고 채운다). struct 멤버, 객체 밖 필드의 상자, 분리된 값(DecodeDetached)이 함께 쓴다.
// 호출자가 MatchesSchema를 확인했다.
template <class Member>
Result<void> DecodeContainerValue(ConstructionContext* construction, ObjectHandle owner,
                                  Member* target, const FieldView& field,
                                  FieldDecodeContext& context) noexcept {
    static_assert(IsContainerValueV<Member>);
    if constexpr (StaticArrayField<Member>::Supported) {
        return DecodeStaticArrayField<Member>(construction, owner, target, field, context);
    } else if constexpr (ArrayField<Member>::Supported) {
        return DecodeArrayField(construction, owner, target, field, context);
    } else if constexpr (MapField<Member>::Supported) {
        PlainContainerOf<Member>* plain = target != nullptr ? &PlainContainer(*target) : nullptr;
        return DecodeMapField(construction, owner, plain, field, context);
    } else if constexpr (InstancedStructField<Member>::Supported) {
        return DecodeInstancedStructField(construction, owner, target, field, context);
    } else {
        return DecodePropertyBagField(construction, owner, target, field, context);
    }
}

// 생성(또는 수동) struct 멤버 decode thunk다. 검증 방식(structValue null)은 값에 손대지 않고, 관찰·
// 적용 방식은 struct 값에 직접 쓴다(참조 멤버의 적용은 SetStructMemberReference, 배열 멤버는
// DecodeArrayField, 정적 배열 멤버는 DecodeStaticArrayField).
template <class Owner, auto MemberPointer>
Result<void> DecodeStructMember(const RuntimeStructFieldOps&, ConstructionContext* construction,
                                ObjectHandle owner, void* structValue, const FieldView& field,
                                FieldDecodeContext& context) noexcept {
    using Traits = StructMemberPointer<decltype(MemberPointer)>;
    using S = Owner;
    static_assert(IsBaseOfV<typename Traits::Owner, Owner>);
    using Member = typename Traits::Member;
    static_assert(FieldValueKind<Member>() != ValueKind::Opaque);
    if (!MatchesSchema<Member>(context.Field())) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    S* target = static_cast<S*>(structValue);
    if constexpr (IsContainerValueV<Member>) {
        return DecodeContainerValue<Member>(
            construction, owner, target ? &(target->*MemberPointer) : nullptr, field, context);
    } else if constexpr (OptionalField<Member>::Supported) {
        return DecodeOptionalField(construction, owner,
                                   target ? &(target->*MemberPointer) : nullptr, field, context);
    } else if constexpr (ReflectedStructField<Member>::Supported) {
        if (!MatchesStructView<Member>(context)) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        return DecodeStructField(context.Current()->structure, construction, owner,
                                 target ? &(target->*MemberPointer) : nullptr, field, context);
    } else if constexpr (ObjectReferenceField<Member>::Supported) {
        // 관찰 대상 struct는 참조를 담지 않으므로 construction이 없으면 검증만 한다.
        if (!construction || !target) {
            return ParseFieldValue(field, context, StaticReferenceNative<Member>(), nullptr);
        }

        FieldValue value(context.Scratch());
        if (auto parsed = ParseFieldValue(field, context, StaticReferenceNative<Member>(), &value);
            !parsed) {
            return parsed;
        }

        return SetStructMemberReference(*construction, context, owner, target->*MemberPointer,
                                        value.reference);
    } else {
        // Name 멤버는 1단계에서 토큰이 없고 weak 멤버는 대상 handle이 없으므로 관찰할 수 없다(관찰
        // struct는 Name·weak 참조를 담지 않는다 — 직렬화기가 ObservedStructs에서 거부한다,
        // Docs/Design/ReflectionExtensions.ko.md 4.1·5.1절).
        if constexpr (IsSameV<Member, Name> || WeakReferenceField<Member>::Supported) {
            if (!construction && target) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        // 검증 방식은 값을 채우지 않는다(문자열을 scratch에 복사하지 않는다). enum은 정적 enum
        // 확인에 값이 필요하다. 관찰 방식(construction 없음·target 있음)의 문자열 사본은 1단계에만
        // 있는 일이라 ObservationScratch로 한 번만 청구한다(Scratch는 2단계 몫까지 두 번 센다).
        FieldValue value(!construction && target ? context.ObservationScratch()
                                                 : context.Scratch());
        FieldValue* apply = target || ReflectedEnumField<Member>::Supported ? &value : nullptr;
        if (auto parsed = ParseFieldValue(field, context, StaticReferenceNative<Member>(), apply);
            !parsed) {
            return parsed;
        }

        // 1단계는 등록 enum 스키마로 판정하므로 정적 enum(직접 쓰기의 기준)으로도 확인한다.
        if constexpr (ReflectedEnumField<Member>::Supported) {
            if (!GeneratedType<Member>::IsDeclared(value.signedInteger)) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }
        }

        if (!target) {
            return Result<void>::Success();
        }

        // Text(리플렉션 B9l)는 적용이면 트랜잭션 Registry의 객체 allocator, 관찰(1단계 임시 값)이면
        // 관찰 scratch로 새 노드를 만든다.
        Allocator& valueAllocator =
            construction ? construction->ObjectAllocator() : context.ObservationScratch();
        return WriteGeneratedValue<S>(
            MemberPointer, value, [target]() noexcept { return Result<S*>::Success(target); },
            nullptr, &valueAllocator);
    }
}

// struct 값 안 멤버의 주소다(RuntimeStructFieldOps::address — 값 자리 풀기, Docs/Design/StateTree/
// 07-PropertyBinding.ko.md 7.2절).
template <class Owner, auto MemberPointer>
void* StructMemberAddress(void* structValue) noexcept {
    return &(static_cast<Owner*>(structValue)->*MemberPointer);
}

// Array<E>·정적 배열 값의 index 원소 주소다(범위 밖은 nullptr — RuntimeStructFieldOps::element).
// NetArray·NetList는 codec처럼 기반 Array로 다룬다(원소 ID는 컨테이너가 다음에 고칠 때 맞춘다).
template <class Container>
void* ContainerElementAddress(void* arrayValue, usize index) noexcept {
    Container& container = *static_cast<Container*>(arrayValue);
    if constexpr (StaticArrayField<Container>::Supported) {
        return index < StaticArrayField<Container>::Count ? &container[index] : nullptr;
    } else {
        Array<typename ArrayField<Container>::Element>& elements = container;
        return index < elements.Size() ? &elements[index] : nullptr;
    }
}

// ObjectRefArray<T> 값의 index 원소 칸이다(ObjectRef<T>와 배치가 같다 — 범위 밖은 nullptr). 읽기
// 전용이다. 원소는 Registry API로만 바꾼다.
template <class Container>
void* ReferenceElementAddress(void* arrayValue, usize index) noexcept {
    const Span<const ObjectHandle> handles = static_cast<const Container*>(arrayValue)->View();
    return index < handles.Size() ? const_cast<ObjectHandle*>(&handles[index]) : nullptr;
}

// Array<E> 값의 원소 수를 바꾼다(RuntimeStructFieldOps::resize — 원소가 예외 없이 기본 생성되는
// 배열만 채운다).
template <class Container>
Result<void> ArrayResizeValue(void* arrayValue, usize count) noexcept {
    Array<typename ArrayField<Container>::Element>& elements = *static_cast<Container*>(arrayValue);
    return elements.TryResize(count);
}

// InstancedStruct 값의 담긴 struct 값 주소와 형식이다(비어 있으면 nullptr —
// RuntimeStructFieldOps::instancedContent).
template <class Instanced>
void* InstancedContentAddress(void* instancedValue, const TypeLease*& type) noexcept {
    Instanced& instanced = *static_cast<Instanced*>(instancedValue);
    type = &instanced.Type();
    return InstancedStructAccess::Value(instanced);
}

// 값 연산 표다 — 깊은 복사와 무할당 교환이 모두 되는 형식만(아니면 nullptr — 경로 Detach와 같은
// 조건, Object/GeneratedDetachedPathAccess.h).
template <class T>
const RuntimeValueOps* CopyableValueOps() noexcept {
    if constexpr (ValueCopy<T>::Supported && ValueSwap<T>::Supported) {
        return &ValueOpsOf<T>();
    } else {
        return nullptr;
    }
}

// 형식이 Member인 멤버의 값 자리 칸(value·element·elementValue·instancedContent·resize)과 native
// 키를 채운다. 멤버 주소와 codec은 부르는 쪽이 채운다.
template <class Member>
void FillMemberValueOps(RuntimeStructFieldOps& ops) noexcept {
    ops.value = CopyableValueOps<Member>();
    ops.container = ContainerOpsOf<Member>();
    ops.assignReference = ReferenceAssignOf<Member>();
    if constexpr (InstancedStructField<Member>::Supported) {
        ops.instancedContent = &InstancedContentAddress<Member>;
    }

    if constexpr (StaticArrayField<Member>::Supported) {
        using Element = typename StaticArrayField<Member>::Element;
        ops.element = &ContainerElementAddress<Member>;
        ops.elementValue = CopyableValueOps<Element>();
        if constexpr (InstancedStructField<Element>::Supported) {
            ops.instancedContent = &InstancedContentAddress<Element>;
        }

        if constexpr (ReflectedEnumField<Element>::Supported ||
                      ReflectedStructField<Element>::Supported) {
            ops.valueNativeType = NativeTypeKey<Element>();
        }
    } else if constexpr (ArrayField<Member>::Supported) {
        using Element = typename ArrayField<Member>::Element;
        // Registry 컨테이너는 참조 원소만 읽게 한다(StructRefArray는 원소 자리를 주지 않는다).
        if constexpr (ArrayField<Member>::Registry) {
            if constexpr (!ReflectedStructField<Element>::Supported) {
                ops.element = &ReferenceElementAddress<Member>;
            }
        } else {
            ops.element = &ContainerElementAddress<Member>;
            ops.elementValue = CopyableValueOps<Element>();
            if constexpr (IsNothrowConstructibleV<Element>) {
                ops.resize = &ArrayResizeValue<Member>;
            }

            if constexpr (InstancedStructField<Element>::Supported) {
                ops.instancedContent = &InstancedContentAddress<Element>;
            }
        }

        if constexpr (ReflectedEnumField<Element>::Supported ||
                      ReflectedStructField<Element>::Supported) {
            ops.valueNativeType = NativeTypeKey<Element>();
        }
    } else if constexpr (OptionalField<Member>::Supported) {
        using Inner = typename OptionalField<Member>::Inner;
        if constexpr (ReflectedEnumField<Inner>::Supported ||
                      ReflectedStructField<Inner>::Supported) {
            ops.valueNativeType = NativeTypeKey<Inner>();
        }
    } else if constexpr (MapField<Member>::Supported) {
        using Value = typename MapField<Member>::Value;
        using Key = typename MapField<Member>::Key;
        if constexpr (ReflectedEnumField<Value>::Supported ||
                      ReflectedStructField<Value>::Supported) {
            ops.valueNativeType = NativeTypeKey<Value>();
        }

        if constexpr (!MapField<Member>::IsSet && ReflectedEnumField<Key>::Supported) {
            ops.keyNativeType = NativeTypeKey<Key>();
        }
    } else if constexpr (ReflectedEnumField<Member>::Supported ||
                         ReflectedStructField<Member>::Supported) {
        ops.valueNativeType = NativeTypeKey<Member>();
    }
}

// 클래스 필드의 값 자리 표다. 형식마다 하나이고 정적 수명이다. address는 비어 있다(주소는 객체를
// 빌린 동안 PathCursor::SetMemberAddress가 준다).
template <class Member>
const RuntimeStructFieldOps& ClassMemberValueOps() noexcept {
    static const RuntimeStructFieldOps ops = []() noexcept {
        RuntimeStructFieldOps made;
        FillMemberValueOps<Member>(made);
        return made;
    }();
    return ops;
}

// struct 멤버 하나의 함수표다(생성 코드·수동 시험 공용). valueNativeType은 Enum·Struct 멤버와
// Enum·Struct 원소 배열 멤버의 원소(Optional 내부, Map 값·Set 원소) native 키이고, keyNativeType은
// 키가 Enum인 Map 멤버의 키 native 키다(리플렉션 B9f2). path는 경로 접근 thunk(B6 — 생성 코드는
// &detail::PathStructMember<S, &S::m, ValueKind::Target>, Object/GeneratedPathAccess.h)이며 주지
// 않으면 이 멤버로 들어가는 경로 연산은 Unsupported다. 값 자리 칸(address·value·element·
// elementValue·instancedContent — RuntimeStructFieldOps 주석)도 여기서 채운다.
//
// 사용 예:
//   const RuntimeStructFieldOps fields[] = {detail::StructFieldOps<BulkDataRef,
//   &BulkDataRef::bulkId>(
//       BulkId, &detail::PathStructMember<BulkDataRef, &BulkDataRef::bulkId, ValueKind::UInt32>)};
template <class Owner, auto MemberPointer>
RuntimeStructFieldOps StructFieldOps(Guid fieldId,
                                     StructFieldPathFunction path = nullptr) noexcept {
    using Member = typename StructMemberPointer<decltype(MemberPointer)>::Member;
    RuntimeStructFieldOps ops;
    ops.fieldId = fieldId;
    ops.encode = &EncodeStructMember<Owner, MemberPointer>;
    ops.decode = &DecodeStructMember<Owner, MemberPointer>;
    ops.path = path;
    ops.address = &StructMemberAddress<Owner, MemberPointer>;
    FillMemberValueOps<Member>(ops);
    return ops;
}

// 생성 encode thunk다. owner를 Borrow하고 멤버를 직접 읽어 쓴다(String·경로·배열 원소를 복사하지
// 않는다 — ArchiveWriter가 성장 전에 크기 한도를 검사하고, owner 밖 버퍼는 호출자가 쥔 encode
// 고정이 지킨다). 쓰기 뒤 owner의 논리 수명을 다시 확인한다. 문맥이 staged 객체를 읽는 Required
// 검사 모드면(FieldEncodeContext::StagedSource) Registry Resolve 대신 그 트랜잭션의
// ConstructionContext::Get으로 owner를 얻는다(Borrow·encode 고정 없음 — 검사 중 표시가 그
// 트랜잭션의 쓰기를 막고 Commit 전이라 회수되지 않는다).
template <class Owner, class MemberOwner, class Member>
Result<uint32> EncodeGeneratedField(ObjectRegistry* registry, const ObjectAccessContext& access,
                                    ObjectHandle handle, Member MemberOwner::* member,
                                    ArchiveWriter& out, FieldEncodeContext& context) noexcept {
    static_assert(IsBaseOfV<MemberOwner, Owner>);
    static_assert(FieldValueKind<Member>() != ValueKind::Opaque);
    if (!MatchesSchema<Member>(context.Field())) {
        return Result<uint32>::Failure(ErrorCode::TypeMismatch);
    }

    // 원본 모드(클래스 기본값 레코드 — Registry 밖 임시 인스턴스): 그 객체에서 바로 읽는다.
    if (const Object* raw = context.RawSource()) {
        const Owner& source = *static_cast<const Owner*>(raw);
        return EncodeMemberValue(source.*member, out, context);
    }

    if (ConstructionContext* staged = context.StagedSource()) {
        auto owner = staged->Get<Owner>(handle);
        if (!owner) {
            return Result<uint32>::Failure(owner.Error());
        }

        const Owner& source = *owner.Value();
        return EncodeMemberValue(source.*member, out, context);
    }

    if (registry == nullptr) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    auto borrowed = registry->Resolve<Owner>(access, handle);
    if (!borrowed) {
        return Result<uint32>::Failure(borrowed.Error());
    }

    auto target = borrowed.Value().Get();
    if (!target) {
        return Result<uint32>::Failure(target.Error());
    }

    auto wire = EncodeMemberValue(target.Value()->*member, out, context);
    if (!wire) {
        return wire;
    }

    auto stillValid = borrowed.Value().Get();
    if (!stillValid) {
        return Result<uint32>::Failure(stillValid.Error());
    }

    return wire;
}

// 생성 decode thunk다. 1단계(construction == nullptr)는 해석·검증만, 2단계는 같은 해석 뒤 staged
// 쓰기로 게시한다(검사는 1단계 검증의 부분집합이다).
template <class Owner, class MemberOwner, class Member>
Result<void> DecodeGeneratedField(ConstructionContext* construction, ObjectHandle handle,
                                  Member MemberOwner::* member, const FieldView& field,
                                  FieldDecodeContext& context) noexcept {
    static_assert(IsBaseOfV<MemberOwner, Owner>);
    if (!MatchesSchema<Member>(context.Field())) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    if constexpr (StaticArrayField<Member>::Supported) {
        // 정적 배열 필드(리플렉션 B9g): 1단계는 원소 없이 검증, 2단계는 새 객체 안의 원소 자리에
        // 쓴다(ObjectRef 원소는 SetReference — 소유 객체 저장소 안 주소).
        if (!construction) {
            return DecodeStaticArrayField<Member>(nullptr, handle, nullptr, field, context);
        }

        auto owner = construction->GetForWrite<Owner>(handle);
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        return DecodeStaticArrayField<Member>(construction, handle, &(owner.Value()->*member),
                                              field, context);
    } else if constexpr (ArrayField<Member>::Supported) {
        // 배열 필드: 1단계는 원소 없이 검증, 2단계는 새 객체 안의 컨테이너에 쓴다.
        if (!construction) {
            return DecodeArrayField<Member>(nullptr, handle, nullptr, field, context);
        }

        auto owner = construction->GetForWrite<Owner>(handle);
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        return DecodeArrayField(construction, handle, &(owner.Value()->*member), field, context);
    } else if constexpr (OptionalField<Member>::Supported) {
        // Optional 필드(리플렉션 B9e): 1단계는 값 없이 검증, 2단계는 새 객체 안의 Optional에 쓴다
        // (unset 자리의 새 값은 ConstructionContext::ObjectAllocator — 할당 말고는 실패하지
        // 않는다).
        if (!construction) {
            return DecodeOptionalField<typename OptionalField<Member>::Inner>(
                nullptr, handle, nullptr, field, context);
        }

        auto owner = construction->GetForWrite<Owner>(handle);
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        return DecodeOptionalField(construction, handle, &(owner.Value()->*member), field, context);
    } else if constexpr (MapField<Member>::Supported) {
        // Map·Set 필드(리플렉션 B9f2): 1단계는 항목 없이 검증(키 중복 판정 포함), 2단계는 새 객체
        // 안의 컨테이너를 비우고 파일 순서대로 채운다(할당 말고는 실패하지 않는다).
        if (!construction) {
            return DecodeMapField<PlainContainerOf<Member>>(nullptr, handle, nullptr, field,
                                                            context);
        }

        auto owner = construction->GetForWrite<Owner>(handle);
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        return DecodeMapField(construction, handle, &PlainContainer(owner.Value()->*member), field,
                              context);
    } else if constexpr (InstancedStructField<Member>::Supported) {
        // InstancedStruct 필드(리플렉션 B9j): 1단계는 값 없이 검증(담긴 struct 판정 기록), 2단계는
        // 새 객체 안의 자리를 1단계 판정대로 바꾸고 해석한다(할당 말고는 실패하지 않는다).
        if (!construction) {
            return DecodeInstancedStructField<typename InstancedStructField<Member>::BaseType>(
                nullptr, handle, nullptr, field, context);
        }

        auto owner = construction->GetForWrite<Owner>(handle);
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        return DecodeInstancedStructField(construction, handle, &(owner.Value()->*member), field,
                                          context);
    } else if constexpr (PropertyBagField<Member>::Supported) {
        // PropertyBag 필드(리플렉션 B9n): 1단계는 값 없이 검증(배치 판정 기록), 2단계는 새 객체
        // 안의 자리를 1단계 판정대로 바꾸고 해석한다(할당 말고는 실패하지 않는다).
        if (!construction) {
            return DecodePropertyBagField(nullptr, handle, nullptr, field, context);
        }

        auto owner = construction->GetForWrite<Owner>(handle);
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        return DecodePropertyBagField(construction, handle, &(owner.Value()->*member), field,
                                      context);
    } else if constexpr (ReflectedStructField<Member>::Supported) {
        // struct 필드: 1단계는 값 없이 검증(관찰은 scratch), 2단계는 새 객체 안의 멤버 주소에 쓴다.
        if (!MatchesStructView<Member>(context)) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        if (!construction) {
            return DecodeStructField(context.Current()->structure, nullptr, handle, nullptr, field,
                                     context);
        }

        auto owner = construction->GetForWrite<Owner>(handle);
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        return DecodeStructField(context.Current()->structure, construction, handle,
                                 &(owner.Value()->*member), field, context);
    } else if constexpr (ReflectedEnumField<Member>::Supported) {
        // 1단계는 등록된 enum 스키마로 판정하므로, 정적 enum(staged 쓰기의 기준)으로도 확인해
        // 2단계가 입력 때문에 실패하지 않게 한다(enum 값은 할당 없이 해석된다).
        FieldValue value(context.Scratch());
        auto parsed = ParseFieldValue(field, context, nullptr, &value);
        if (!parsed) {
            return parsed;
        }

        if (!GeneratedType<Member>::IsDeclared(value.signedInteger)) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        if (!construction) {
            return Result<void>::Success();
        }

        return WriteGeneratedStagedField<Owner>(*construction, handle, member, value);
    } else if constexpr (IsSameV<Member, Name>) {
        // 2단계 토큰은 2a가 이 Registry의 pool로 intern한 것이고 내용은 1단계가 검사했으므로 staged
        // 쓰기의 토큰 검사(pool·domain·내용)를 다시 하지 않는다 — 2단계는 입력 때문에 실패하지
        // 않는다.
        if (!construction) {
            return ParseFieldValue(field, context, nullptr, nullptr);
        }

        FieldValue value(context.Scratch());
        if (auto parsed = ParseFieldValue(field, context, nullptr, &value); !parsed) {
            return parsed;
        }

        return WriteGeneratedValue<Owner>(
            member, value, [&]() noexcept { return construction->GetForWrite<Owner>(handle); });
    } else if constexpr (ClassReferenceField<Member>::Supported) {
        // ClassRef 값은 1단계가 TypeRegistry 조회로 판정하고 기록했으므로(2단계는 그 기록을 쓴다)
        // staged 쓰기의 등록 검사(ObjectRegistry 조회)를 다시 하지 않는다 — 2단계는 입력 때문에
        // 실패하지 않는다.
        if (!construction) {
            return ParseFieldValue(field, context, StaticReferenceNative<Member>(), nullptr);
        }

        FieldValue value(context.Scratch());
        if (auto parsed = ParseFieldValue(field, context, StaticReferenceNative<Member>(), &value);
            !parsed) {
            return parsed;
        }

        return WriteGeneratedValue<Owner>(
            member, value, [&]() noexcept { return construction->GetForWrite<Owner>(handle); });
    } else if constexpr (WeakReferenceField<Member>::Supported) {
        // weak 대상은 1단계가 범위(같은 그래프 안 노드)·기대 형식을 검증한 노드 handle(2a가 이
        // 트랜잭션에 만든 객체)이므로 staged 쓰기의 대상 검사를 다시 하지 않는다 — 2단계는 입력
        // 때문에 실패하지 않는다. weak는 GC 간선이 아니므로 SetReference를 거치지 않고 대입한다.
        if (!construction) {
            return ParseFieldValue(field, context, StaticReferenceNative<Member>(), nullptr);
        }

        FieldValue value(context.Scratch());
        if (auto parsed = ParseFieldValue(field, context, StaticReferenceNative<Member>(), &value);
            !parsed) {
            return parsed;
        }

        return WriteGeneratedValue<Owner>(
            member, value, [&]() noexcept { return construction->GetForWrite<Owner>(handle); });
    } else {
        if (!construction) {
            return ParseFieldValue(field, context, StaticReferenceNative<Member>(), nullptr);
        }

        FieldValue value(context.Scratch());
        auto parsed = ParseFieldValue(field, context, StaticReferenceNative<Member>(), &value);
        if (!parsed) {
            return parsed;
        }

        return WriteGeneratedStagedField<Owner>(*construction, handle, member, value);
    }
}

// 수동 함수표·실행 중 정의되는 필드용 범용 encode다(같은 표의 read로 값을 얻는다 — staged 객체를
// 읽는 Required 검사 모드에서는 readStaged, 없으면 Unsupported). 강한 참조의 정적 대상 타입을
// 모르므로 스키마 기대 타입만 검사한다. 단일 값 필드만 지원한다(struct·배열은 Unsupported).
//
// 사용 예:
//   RuntimeFieldOps ops{id, read, write, writeStaged, &detail::EncodeThroughFieldValue,
//                       &detail::DecodeThroughFieldValue};
//   ops.readStaged = readStaged;   // Required 필드면(그래프 로드의 Required 실효 값 검사)
inline Result<uint32> EncodeThroughFieldValue(const RuntimeFieldOps& self, ObjectRegistry* registry,
                                              const ObjectAccessContext& access,
                                              ObjectHandle handle, ArchiveWriter& out,
                                              FieldEncodeContext& context) noexcept {
    // 원본 모드는 read 함수표로 읽을 수 없다(클래스 기본값 레코드는 생성 코덱 표지가 먼저 막고,
    // 런타임 참조 칸 필드는 자기 encode로 null을 쓴다).
    if (context.RawSource() != nullptr) {
        return Result<uint32>::Failure(ErrorCode::Unsupported);
    }

    FieldValue value(context.Scratch());
    if (ConstructionContext* staged = context.StagedSource()) {
        if (!self.readStaged) {
            return Result<uint32>::Failure(ErrorCode::Unsupported);
        }

        if (auto read = self.readStaged(self, *staged, handle, value); !read) {
            return Result<uint32>::Failure(read.Error());
        }
    } else {
        if (!self.read) {
            return Result<uint32>::Failure(ErrorCode::Unsupported);
        }

        if (registry == nullptr) {
            return Result<uint32>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto read = self.read(self, *registry, access, handle, value); !read) {
            return Result<uint32>::Failure(read.Error());
        }
    }

    return EncodeFieldWire(out, context, value, value.string.View(), nullptr);
}

// 수동 함수표·실행 중 정의되는 필드용 범용 decode다(2단계는 같은 표의 writeStaged로 게시한다). 정적
// 대상 타입을 모르므로, writeStaged의 검사가 스키마보다 엄격하면(예: 스키마 기대 타입 Object인데
// 멤버가 ObjectRef<Derived>) 2단계에서 실패할 수 있다 — 그런 함수표는 계약 위반이며 rollback된다.
inline Result<void> DecodeThroughFieldValue(const RuntimeFieldOps& self,
                                            ConstructionContext* construction, ObjectHandle handle,
                                            const FieldView& field,
                                            FieldDecodeContext& context) noexcept {
    if (!construction) {
        return ParseFieldValue(field, context, nullptr, nullptr);
    }

    if (!self.writeStaged) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    FieldValue value(context.Scratch());
    if (auto parsed = ParseFieldValue(field, context, nullptr, &value); !parsed) {
        return parsed;
    }

    return self.writeStaged(self, *construction, handle, value);
}

} // namespace rocks::detail
