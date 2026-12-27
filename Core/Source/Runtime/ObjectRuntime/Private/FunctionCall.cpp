#include <Object/FunctionCall.h>

#include <Object/TypeRegistry.h>
#include <Platform/Fatal.h>

#include "TypeRegistryInternal.h"

// 리플렉션 함수 조회(TypeRegistry::FindFunction·FindFunctionByName)와 범용 호출(FunctionCall)이다
// (Docs/Design/FunctionReflection.ko.md FD8–FD10).
namespace rocks {

namespace {

// 호출 frame 할당 태그다('FCAL').
constexpr uint32 FrameTag = 0x4643414Cu;

Span<const char> EffectiveFunctionName(const FunctionSchema& function) noexcept {
    return function.toolName.Size() != 0 ? function.toolName : function.name;
}

bool IsStaticFunction(const FunctionSchema& function) noexcept {
    return (function.flags & static_cast<uint32>(FunctionFlags::Static)) != 0;
}

bool ReturnsResult(const FunctionSchema& function) noexcept {
    return (function.flags & static_cast<uint32>(FunctionFlags::ReturnsResult)) != 0;
}

} // namespace

bool detail::SlotDescriptionMatches(const ParameterSchema& parameter, const RuntimeValueOps* value,
                                    const FrameSlotLayout& expected) noexcept {
    constexpr uint32 FormFlags = static_cast<uint32>(ParameterFlags::ObjectHandle);
    auto same = [](const ValueType& first, const ValueType& second) noexcept {
        return first.kind == second.kind && first.type == second.type;
    };
    return value != nullptr && same(parameter.value, expected.value) &&
           same(parameter.element, expected.element) && same(parameter.key, expected.key) &&
           (parameter.flags & FormFlags) == (expected.flags & FormFlags) &&
           value->size == expected.size && value->alignment == expected.alignment;
}

template <class Match>
Result<FunctionHandle> TypeRegistry::FindFunctionLocked(TypeId type, Match match) noexcept {
    if (closed_) {
        return Result<FunctionHandle>::Failure(ErrorCode::ShuttingDown);
    }

    Record* record = FindVisibleLocked(type);
    if (record == nullptr) {
        return Result<FunctionHandle>::Failure(ErrorCode::NotFound);
    }

    if (record->kind != TypeKind::Class && record->kind != TypeKind::Interface) {
        return Result<FunctionHandle>::Failure(ErrorCode::TypeMismatch);
    }

    // 찾은 함수의 handle은 선언한 타입(클래스·interface)의 lease를 쥔다.
    const auto found = [&](Record* owner, usize index) noexcept -> Result<FunctionHandle> {
        auto lease = LeaseLocked(owner);
        if (!lease) {
            return Result<FunctionHandle>::Failure(lease.Error());
        }

        return Result<FunctionHandle>::Success(FunctionHandle(
            Move(lease.Value()), owner->schema.functions[index], owner->ops.functions[index]));
    };

    // 기반 사슬(클래스 함수 — 리플렉션 override가 interface 함수를 가린다, interface면 interface
    // 사슬)을 먼저 보고, 클래스는 그 뒤 구현 표 순서로 각 interface의 자기 함수를 본다(Docs/Design/
    // InterfaceReflection.ko.md IR-D7·IF1c — 펼친 표가 조상 interface 항목도 싣는다).
    for (Record* at = record; at; at = at->base) {
        for (usize index = 0; index < at->schema.functions.Size(); ++index) {
            if (match(at->schema.functions[index])) {
                return found(at, index);
            }
        }
    }

    for (usize entry = 0; record->interfaceTypes && entry < record->schema.interfaces.Size();
         ++entry) {
        Record* owner = record->interfaceTypes[entry];
        for (usize index = 0; index < owner->schema.functions.Size(); ++index) {
            if (match(owner->schema.functions[index])) {
                return found(owner, index);
            }
        }
    }

    return Result<FunctionHandle>::Failure(ErrorCode::NotFound);
}

Result<FunctionHandle> TypeRegistry::FindFunction(TypeId type, Guid functionId) noexcept {
    platform::LockGuard lock(gate_);
    return FindFunctionLocked(type, [functionId](const FunctionSchema& function) noexcept {
        return function.id == functionId;
    });
}

Result<FunctionHandle> TypeRegistry::FindFunctionByName(TypeId type, StringView text) noexcept {
    const Span<const char> name(text.Data(), text.ByteCount());
    platform::LockGuard lock(gate_);
    return FindFunctionLocked(type, [name](const FunctionSchema& function) noexcept {
        return EqualsIgnoringAsciiCase(EffectiveFunctionName(function), name);
    });
}

FunctionCall::~FunctionCall() noexcept {
    Release();
}

void FunctionCall::Release() noexcept {
    if (frame_ == nullptr) {
        return;
    }

    function_.Ops().destroy(frame_);
    static_cast<void>(allocator_->Deallocate(frame_));
    frame_ = nullptr;
}

Result<void> FunctionCall::Prepare() noexcept {
    if (frame_ != nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const FunctionSchema& schema = function_.Schema();
    auto memory = allocator_->Allocate(schema.frameSize, schema.frameAlignment, FrameTag);
    if (!memory) {
        return Result<void>::Failure(memory.Error());
    }

    if (!memory.Value()) {
        platform::Fatal("Allocator returned a null function call frame");
    }

    if (auto constructed = function_.Ops().construct(memory.Value(), *allocator_); !constructed) {
        static_cast<void>(allocator_->Deallocate(memory.Value()));
        return constructed;
    }

    frame_ = memory.Value();
    return Result<void>::Success();
}

Result<void> FunctionCall::SetArgument(ObjectRegistry& registry, const ObjectAccessContext& access,
                                       usize index, const FieldValue& value) noexcept {
    const FunctionSchema& schema = function_.Schema();
    if (frame_ == nullptr || index >= schema.parameters.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const RuntimeParameterOps& ops = function_.Ops().parameters[index];
    if (ops.write == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return ops.write(registry, access,
                     static_cast<uint8*>(frame_) + schema.parameters[index].offset, value,
                     *allocator_);
}

Result<void> FunctionCall::SetArgumentDescribed(usize index, const void* source,
                                                const FrameSlotLayout& expected) noexcept {
    const FunctionSchema& schema = function_.Schema();
    if (frame_ == nullptr || index >= schema.parameters.Size() || source == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const RuntimeValueOps* value = function_.Ops().parameters[index].value;
    if (!detail::SlotDescriptionMatches(schema.parameters[index], value, expected)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    if (value->copy == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return value->copy(static_cast<uint8*>(frame_) + schema.parameters[index].offset, source,
                       *allocator_);
}

void FunctionCall::ClearFunctionError() noexcept {
    // 지난 호출의 실패 코드가 남지 않게 지운다(thunk는 함수가 돌아왔을 때만 쓴다).
    if (ReturnsResult(function_.Schema())) {
        *reinterpret_cast<ErrorCode*>(static_cast<uint8*>(frame_) + function_.Ops().errorOffset) =
            ErrorCode::None;
    }
}

Result<void> FunctionCall::Invoke(ObjectRegistry& registry, const ObjectAccessContext& access,
                                  ObjectHandle self) noexcept {
    const FunctionSchema& schema = function_.Schema();
    if (frame_ == nullptr || IsStaticFunction(schema) != self.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ClearFunctionError();
    return function_.Ops().invoke(registry, access, self, frame_);
}

Result<bool> FunctionCall::Validate(ObjectRegistry& registry, const ObjectAccessContext& access,
                                    ObjectHandle self) const noexcept {
    if (frame_ == nullptr || self.IsNull()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    return function_.Ops().validate != nullptr
               ? function_.Ops().validate(registry, access, self, frame_)
               : Result<bool>::Success(true);
}

void* FunctionCall::ArgumentSlot(usize index) noexcept {
    const Span<const ParameterSchema> parameters = function_.Schema().parameters;
    return frame_ != nullptr && index < parameters.Size()
               ? static_cast<uint8*>(frame_) + parameters[index].offset
               : nullptr;
}

Result<void> FunctionCall::InvokeBase(ObjectRegistry& registry, const ObjectAccessContext& access,
                                      ObjectHandle self) noexcept {
    const FunctionSchema& schema = function_.Schema();
    if (frame_ == nullptr || IsStaticFunction(schema) || self.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 항목은 대상 타입 레코드에 있고 그 타입의 객체가 사는 동안 해제되지 않는다(TypeRegistry가
    // 객체가 남은 타입의 해제를 Busy로 거부한다) — 읽기 Borrow를 놓은 뒤에도 쓴다.
    const RuntimeScriptBaseCall* found = nullptr;
    {
        auto target = registry.Resolve<Object>(access, self);
        if (!target) {
            return Result<void>::Failure(target.Error());
        }

        auto object = target.Value().Get();
        if (!object) {
            return Result<void>::Failure(object.Error());
        }

        const TypeLease type = object.Value()->GetType();
        for (const RuntimeScriptBaseCall& call : type.Ops().scriptProxy.baseCalls) {
            if (call.functionId == schema.id) {
                found = &call;
            }
        }
    }

    if (found == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    ClearFunctionError();
    return found->invoke(registry, access, self, frame_);
}

Result<void> FunctionCall::InvokeUnpublished(Object& self, const TypeLease& type) noexcept {
    if (frame_ == nullptr || IsStaticFunction(function_.Schema())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!type.IsA(function_.Owner().Id())) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    if (function_.Ops().invokeUnpublished == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    ClearFunctionError();
    return function_.Ops().invokeUnpublished(self, frame_);
}

Result<void> FunctionCall::ReadResult(FieldValue& value) const noexcept {
    if (frame_ == nullptr || function_.Ops().result.read == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return function_.Ops().result.read(
        static_cast<const uint8*>(frame_) + function_.Schema().result.offset, value);
}

const void* FunctionCall::ResultDescribed(const FrameSlotLayout& expected) const noexcept {
    const RuntimeValueOps* value = function_.Ops().result.value;
    if (frame_ == nullptr || value == nullptr ||
        !detail::SlotDescriptionMatches(function_.Schema().result, value, expected)) {
        return nullptr;
    }

    return static_cast<const uint8*>(frame_) + function_.Schema().result.offset;
}

namespace {

// 칸(schema·값 ops)이 lease의 struct 하나인지다(Optional·배열 칸은 값 형식이 Struct가 아니다).
bool IsFunctionStructSlot(const ParameterSchema& slot, const RuntimeValueOps* value,
                          const TypeLease& lease) noexcept {
    return value != nullptr && slot.value.kind == ValueKind::Struct && lease.IsValid() &&
           slot.value.type == lease.Id() && value->nativeType == lease.Ops().nativeType;
}

} // namespace

void* FunctionCall::StructArgument(usize index, const TypeLease& lease) noexcept {
    const FunctionSchema& schema = function_.Schema();
    if (frame_ == nullptr || index >= schema.parameters.Size() ||
        !IsFunctionStructSlot(schema.parameters[index], function_.Ops().parameters[index].value,
                              lease)) {
        return nullptr;
    }

    return static_cast<uint8*>(frame_) + schema.parameters[index].offset;
}

const void* FunctionCall::StructResult(const TypeLease& lease) const noexcept {
    if (frame_ == nullptr ||
        !IsFunctionStructSlot(function_.Schema().result, function_.Ops().result.value, lease)) {
        return nullptr;
    }

    return static_cast<const uint8*>(frame_) + function_.Schema().result.offset;
}

bool FunctionCall::OptionalStructResult(const TypeLease& lease, const void*& value) const noexcept {
    value = nullptr;
    if (frame_ == nullptr || !lease.IsValid()) {
        return false;
    }

    const ParameterSchema& result = function_.Schema().result;
    const RuntimeValueOps* ops = function_.Ops().result.value;
    if (result.value.kind != ValueKind::Optional || result.element.kind != ValueKind::Struct ||
        result.element.type != lease.Id() || ops == nullptr || ops->optionalValue == nullptr ||
        ops->optionalElement == nullptr ||
        ops->optionalElement->nativeType != lease.Ops().nativeType) {
        return false;
    }

    value = ops->optionalValue(static_cast<const uint8*>(frame_) + result.offset);
    return true;
}

bool FunctionCall::ArrayResult(const RuntimeArrayView*& view, const void*& array) const noexcept {
    view = nullptr;
    array = nullptr;
    if (frame_ == nullptr || function_.Schema().result.value.kind != ValueKind::Array ||
        function_.Ops().result.array == nullptr) {
        return false;
    }

    view = function_.Ops().result.array;
    array = static_cast<const uint8*>(frame_) + function_.Schema().result.offset;
    return true;
}

bool FunctionCall::ArrayArgument(usize index, const RuntimeArrayView*& view,
                                 void*& array) noexcept {
    view = nullptr;
    array = nullptr;
    const FunctionSchema& schema = function_.Schema();
    if (frame_ == nullptr || index >= schema.parameters.Size() ||
        schema.parameters[index].value.kind != ValueKind::Array ||
        function_.Ops().parameters[index].array == nullptr) {
        return false;
    }

    view = function_.Ops().parameters[index].array;
    array = static_cast<uint8*>(frame_) + schema.parameters[index].offset;
    return true;
}

ErrorCode FunctionCall::FunctionError() const noexcept {
    if (frame_ == nullptr || !ReturnsResult(function_.Schema())) {
        return ErrorCode::None;
    }

    return *reinterpret_cast<const ErrorCode*>(static_cast<const uint8*>(frame_) +
                                               function_.Ops().errorOffset);
}

} // namespace rocks
