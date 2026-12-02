#pragma once

#include <Object/ConstructionContext.h>
#include <Object/FunctionCall.h>
#include <Object/GeneratedFieldCodec.h>
#include <Object/GeneratedPathAccess.h>

// 객체 밖 필드(Docs/Design/ExternalFieldStorage.ko.md XF-D2)의 엔진 형식 상자 연산이다. host는 필드
// 형식 T마다 MakeExternalFieldOps<T, Target>()로 상자 형식 연산(slot)·상자 진입(enter)·값 codec
// (encodeValue·decodeValue)을 받고, 자기 저장소 연산(context·load·prepareStore·commitStore·
// discardStore)만 채운다. codec과 경로는 생성 코드와 같은 템플릿을 쓴다(wire가 객체 안 필드와
// 같다).
namespace rocks::detail {

// 상자 값(T)을 지금 위치의 필드 값으로 쓴다(생성 encode와 같은 wire).
template <class T>
Result<uint32> EncodeExternalValue(const RuntimeExternalFieldOps&, const void* box,
                                   ArchiveWriter& out, FieldEncodeContext& context) noexcept {
    if (!MatchesSchema<T>(context.Field())) {
        return Result<uint32>::Failure(ErrorCode::TypeMismatch);
    }

    return EncodeMemberValue(*static_cast<const T*>(box), out, context);
}

// 필드 값을 해석한다: construction·box가 null이면 1단계(값 없이 검증), 아니면 2단계(그 트랜잭션의
// owner 객체용 값을 box에 만든다 — 단일 값은 slot 변환이 트랜잭션 기준으로 검사한다).
template <class T>
Result<void> DecodeExternalValue(const RuntimeExternalFieldOps& self,
                                 ConstructionContext* construction, ObjectHandle owner, void* box,
                                 const FieldView& field, FieldDecodeContext& context) noexcept {
    if (!MatchesSchema<T>(context.Field())) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    T* target = static_cast<T*>(box);
    if constexpr (StaticArrayField<T>::Supported) {
        return DecodeStaticArrayField<T>(construction, owner, target, field, context);
    } else if constexpr (ArrayField<T>::Supported) {
        return DecodeArrayField(construction, owner, target, field, context);
    } else if constexpr (OptionalField<T>::Supported) {
        return DecodeOptionalField(construction, owner, target, field, context);
    } else if constexpr (MapField<T>::Supported) {
        return DecodeMapField(construction, owner, target, field, context);
    } else if constexpr (InstancedStructField<T>::Supported) {
        return DecodeInstancedStructField(construction, owner, target, field, context);
    } else if constexpr (ReflectedStructField<T>::Supported) {
        if (!MatchesStructView<T>(context)) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        return DecodeStructField(context.Current()->structure, construction, owner, target, field,
                                 context);
    } else {
        FieldValue value(context.Scratch());
        FieldValue* apply =
            target != nullptr || ReflectedEnumField<T>::Supported ? &value : nullptr;
        if (auto parsed = ParseFieldValue(field, context, StaticReferenceNative<T>(), apply);
            !parsed) {
            return parsed;
        }

        // 1단계는 등록 enum 스키마로 판정하므로 정적 enum으로도 확인한다(생성 decode와 같다).
        if constexpr (ReflectedEnumField<T>::Supported) {
            if (!GeneratedType<T>::IsDeclared(value.signedInteger)) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }
        }

        if (target == nullptr) {
            return Result<void>::Success();
        }

        const RuntimeParameterOps& slot = *self.slot;
        if (slot.writeStaged != nullptr) {
            return slot.writeStaged(*construction, target, value, construction->ObjectAllocator());
        }

        return slot.write(construction->Registry(), construction->Access(), target, value,
                          construction->ObjectAllocator());
    }
}

// 엔진 형식 T(Target은 필드의 대상 종류 — 배열이면 원소, struct·enum이면 그 종류, 단일 값이면 값
// 종류)의 상자 연산이다. 저장소 연산(context·load·prepareStore·commitStore·discardStore)은
// 호출자가 채운다. slot은 T마다 정적 표다(수명 — 프로그램 끝까지).
//
// 사용 예(host가 Vector3 필드를 낸다):
//   RuntimeExternalFieldOps ops = detail::MakeExternalFieldOps<Vector3, ValueKind::Struct>();
//   ops.context = &fieldDescriptor;
//   ops.load = &LoadVector3;
//   ops.prepareStore = &PrepareVector3;
//   ops.commitStore = &CommitVector3;
//   ops.discardStore = &DiscardVector3;
template <class T, ValueKind Target>
RuntimeExternalFieldOps MakeExternalFieldOps() noexcept {
    static const RuntimeParameterOps slot = ParameterOpsOf<T>();
    RuntimeExternalFieldOps ops;
    ops.slot = &slot;
    ops.enter = &PathEnterDetached<Target, T>;
    ops.encodeValue = &EncodeExternalValue<T>;
    ops.decodeValue = &DecodeExternalValue<T>;
    return ops;
}

} // namespace rocks::detail
