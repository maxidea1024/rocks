#include "TypeRegistryFunctions.h"
#include "TypeRegistryInternal.h"
#include "TypeRegistryRegisterInternal.h"

#include <Base/PlacementNew.h>
#include <Object/TypeRegistry.h>
#include <Platform/Clock.h>
#include <Platform/Fatal.h>

// TypeRegistry interface 등록(RegisterInterface)이다(Docs/Design/InterfaceReflection.ko.md IR-D3 —
// IF1a·IF1c). interface는 객체를 만들지 않는 타입이라 struct·enum과 같이 종류별로 등록하고,
// 레코드는 이름·도구 이름·base interface·flag·native 키와 자기 리플렉션 함수(서술·연산 — 클래스
// 함수와 같은 블록 배치)를 갖는다.
namespace rocks {

namespace {

using detail::AddBytes;
using detail::CopyBytes;
using detail::RecordTag;

// interface가 받는 TypeFlags 비트다(IR-D2·IR-D3).
constexpr uint32 KnownInterfaceFlags =
    static_cast<uint32>(TypeFlags::EditorOnly) | static_cast<uint32>(TypeFlags::NativeOnly);

// interface 함수가 쓸 수 없는 FunctionFlags다(IF1c — Static은 가상이 아니고, Notify의 통지 번호는
// 클래스마다다. 스크립트 구현은 IF3 slot 표가 맡으므로 ScriptOverridable·ScriptAbstract도 아니다 —
// Docs/Design/ScriptRuntime/40-EI10-Plan.ko.md e10-D1 RMC2714).
constexpr uint32 ForbiddenInterfaceFunctionFlags =
    static_cast<uint32>(FunctionFlags::Static) | static_cast<uint32>(FunctionFlags::Notify) |
    static_cast<uint32>(FunctionFlags::ScriptOverridable) |
    static_cast<uint32>(FunctionFlags::ScriptAbstract);

// interface 함수 서술의 interface 전용 규칙이다: 금지 flag 없음, EditorOnly가 아닌 interface의
// EditorOnly 함수 없음(게임·에디터 빌드의 slot 번호가 달라진다), RPC 없음(RPC 번호는 클래스마다다).
bool ValidInterfaceFunctions(const TypeSchema& schema) noexcept {
    const bool editorOnlyInterface = HasFlag(schema.flags, TypeFlags::EditorOnly);
    for (usize index = 0; index < schema.functions.Size(); ++index) {
        const uint32 flags = schema.functions[index].flags;
        const bool editorOnly = (flags & static_cast<uint32>(FunctionFlags::EditorOnly)) != 0;
        if ((flags & ForbiddenInterfaceFunctionFlags) != 0 ||
            schema.functions[index].net != nullptr || (editorOnly && !editorOnlyInterface)) {
            return false;
        }
    }

    return true;
}

} // namespace

Result<TypeRegistrationToken> TypeRegistry::RegisterInterface(const TypeSchema& schema,
                                                              RuntimeInterfaceOps ops) noexcept {
    if (platform::CurrentThreadId() != ownerThread_) {
        return Result<TypeRegistrationToken>::Failure(ErrorCode::WrongThread);
    }

    const bool hasBase = schema.baseType != TypeId{};
    if (schema.id == Guid{} || schema.version == 0 || schema.name.Size() == 0 ||
        !StringView(schema.name.Data(), schema.name.Size()).ValidateUtf8() ||
        (schema.toolName.Size() != 0 && !IsTypeToolName(schema.toolName)) ||
        schema.baseType == schema.id || (schema.flags & ~KnownInterfaceFlags) != 0 ||
        schema.fields.Size() != 0 || schema.subobjects.Size() != 0 ||
        schema.interfaces.Size() != 0 || schema.editorOnlyFieldIds.Size() != 0 ||
        schema.withinType != TypeId{} || schema.editor != nullptr || ops.nativeType == nullptr ||
        hasBase != (ops.nativeBaseType != nullptr)) {
        return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
    }

    // 리플렉션 함수(IF1c)는 클래스 함수와 같은 서술 검사를 거친다.
    auto functionsChecked = detail::ValidateFunctionList(schema.functions, ops.functions);
    if (!functionsChecked) {
        return Result<TypeRegistrationToken>::Failure(functionsChecked.Error());
    }

    if (!ValidInterfaceFunctions(schema)) {
        return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
    }

    detail::FunctionBlockLayout functionBlock = functionsChecked.Value();
    usize bytes = functionBlock.Place(sizeof(Record));
    if (!AddBytes(bytes, schema.name.Size()) || !AddBytes(bytes, schema.toolName.Size()) ||
        !AddBytes(bytes, functionBlock.textBytes)) {
        return Result<TypeRegistrationToken>::Failure(ErrorCode::Overflow);
    }

    Record* base = nullptr;
    {
        platform::LockGuard lock(gate_);
        if (closed_ || mutating_ || nextGeneration_ == 0) {
            return Result<TypeRegistrationToken>::Failure(closed_     ? ErrorCode::ShuttingDown
                                                          : mutating_ ? ErrorCode::Busy
                                                                      : ErrorCode::Overflow);
        }

        // 같은 C++ interface를 다른 ID로 다시 등록하지 않는다(InterfaceCast는 native 키로
        // 대조한다).
        if (FindLocked(schema.id) != nullptr ||
            FindNativeLocked(ops.nativeType, TypeKind::Interface) != nullptr ||
            FindToolNameLocked(schema.toolName) != nullptr) {
            return Result<TypeRegistrationToken>::Failure(ErrorCode::AlreadyExists);
        }

        if (hasBase) {
            base = FindVisibleLocked(schema.baseType);
            if (base == nullptr) {
                return Result<TypeRegistrationToken>::Failure(ErrorCode::NotFound);
            }

            if (base->kind != TypeKind::Interface || base->ops.nativeType != ops.nativeBaseType ||
                base->dependents == NumericLimits<uint32>::Max()) {
                return Result<TypeRegistrationToken>::Failure(
                    base->dependents == NumericLimits<uint32>::Max() ? ErrorCode::Overflow
                                                                     : ErrorCode::TypeMismatch);
            }

            // EditorOnly·NativeOnly는 상속된다(클래스·struct와 같다 — 수동 등록이 빠뜨려도 받지
            // 않는다).
            if ((HasFlag(base->schema.flags, TypeFlags::EditorOnly) &&
                 !HasFlag(schema.flags, TypeFlags::EditorOnly)) ||
                (HasFlag(base->schema.flags, TypeFlags::NativeOnly) &&
                 !HasFlag(schema.flags, TypeFlags::NativeOnly))) {
                return Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
            }

            // 함수 ID·실효 이름은 interface 사슬 안에서 유일하다(클래스 기반 사슬 규칙과 같다 —
            // base interface의 함수를 다시 리플렉션할 수 없다).
            for (const Record* inherited = base; inherited; inherited = inherited->base) {
                if (detail::FunctionsConflictWithBase(schema.functions,
                                                      inherited->schema.functions)) {
                    return Result<TypeRegistrationToken>::Failure(ErrorCode::AlreadyExists);
                }
            }
        }

        mutating_ = true;
    }

    // 색인 공간은 레코드보다 먼저 준비한다(실패하면 아무것도 바꾸지 않는다).
    IndexGrowth growth(allocator_);
    if (auto prepared = PrepareIndexes(growth, true, schema.toolName.Size() != 0); !prepared) {
        platform::LockGuard lock(gate_);
        mutating_ = false;
        return Result<TypeRegistrationToken>::Failure(prepared.Error());
    }

    auto memory = allocator_.Allocate(bytes, alignof(Record), RecordTag);
    if (!memory) {
        platform::LockGuard lock(gate_);
        mutating_ = false;
        return Result<TypeRegistrationToken>::Failure(memory.Error());
    }

    if (!memory.Value()) {
        platform::Fatal("Allocator returned null TypeRegistry record");
    }

    Record* record = ::new (memory.Value()) Record();
    uint8* cursor = static_cast<uint8*>(memory.Value()) + functionBlock.Place(sizeof(Record));
    record->kind = TypeKind::Interface;
    record->schema.id = schema.id;
    record->schema.version = schema.version;
    record->schema.name = CopyBytes(schema.name, cursor);
    record->schema.toolName = CopyBytes(schema.toolName, cursor);
    record->schema.baseType = schema.baseType;
    record->schema.flags = schema.flags;
    record->ops.nativeType = ops.nativeType;
    record->ops.nativeBaseType = ops.nativeBaseType;
    record->ops.module = Move(ops.module);
    Span<const RuntimeFunctionOps> functionOps;
    detail::CopyFunctions(functionBlock, static_cast<uint8*>(memory.Value()), schema.functions,
                          ops.functions, cursor, record->schema.functions, functionOps);
    record->ops.functions = functionOps;
    // mutating_이 등록·해제를 막으므로 위에서 찾은 base 레코드가 그대로 있다.
    record->base = base;

    platform::LockGuard lock(gate_);
    PublishLocked(record, growth);
    if (base) {
        ++base->dependents;
    }

    mutating_ = false;
    return Result<TypeRegistrationToken>::Success({domain_, record->generation, schema.id});
}

} // namespace rocks
