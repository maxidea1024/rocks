#include <Plume/PlumeParameterBindings.h>

#include <Core/Containers/Span.h>
#include <Core/Move.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <Plume/PlumeBindingNames.h>
#include <Plume/PlumeTypeId.h>
#include <Plume/PlumeTypeRegistry.h>

namespace rocks {

namespace {

constexpr StringView ParameterBindingParticlesNamespace = "Particles";
constexpr StringView ParameterBindingSeparator = ".";
constexpr StringView ParameterBindingIntType = "int";

// name의 첫 마디가 space인가("space."로 시작, 대소문자 무시 — UE IsInNameSpace).
bool ParameterBindingInNamespace(StringView name, StringView space) noexcept {
    if (name.ByteCount() <= space.ByteCount()) {
        return false;
    }

    return name.StartsWith(space) &&
           name.SliceBytes(space.ByteCount(), ParameterBindingSeparator.ByteCount()) ==
               ParameterBindingSeparator;
}

} // namespace

PlumeParameterBinding::PlumeParameterBinding(Allocator& allocator, StringView nameValue,
                                             StringView typeName) noexcept
    : name(allocator), type(allocator) {
    if (!name.TryAssign(nameValue) || !type.TryAssign(typeName)) {
        platform::Fatal("PlumeParameterBinding default name could not be allocated");
    }
}

PlumeParameterBindingWithValue::PlumeParameterBindingWithValue(Allocator& allocator,
                                                               StringView typeName) noexcept
    : binding(allocator, StringView(), typeName), value(allocator) {
    // 기본 타입은 쓰는 자리가 정한 고정 이름이다. 등록표에 없거나 값 자리를 잡지 못하면 코드
    // 결함이다.
    auto type = PlumeTypeRegistry::Find(typeName);
    const PlumeTypeLayout* layout = type ? PlumeTypeRegistry::Layout(type.Value()) : nullptr;
    if (layout == nullptr) {
        platform::Fatal("PlumeParameterBindingWithValue default type is not a Plume type");
    }

    if (!value.TryResize(layout->valueBytes)) {
        platform::Fatal("PlumeParameterBindingWithValue default value could not be allocated");
    }
}

Result<void> PlumeResolveParameterBinding(const PlumeParameterBinding& binding,
                                          StringView emitterName,
                                          PlumeResolvedParameterBinding& out) noexcept {
    out.name.Clear();
    out.bound = false;
    const StringView name = binding.name.View();
    if (name.IsEmpty()) {
        return Result<void>::Success();
    }

    if (ParameterBindingInNamespace(name, ParameterBindingParticlesNamespace)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto resolved = PlumeResolveEmitterAlias(name, emitterName, out.name); !resolved) {
        out.name.Clear();
        return resolved;
    }

    out.bound = true;
    return Result<void>::Success();
}

Result<Span<const uint8>> PlumeBindingValueBytes(const PlumeParameterBindingWithValue& binding,
                                                 StringView expectedType) noexcept {
    auto expected = PlumeTypeRegistry::Find(expectedType);
    if (!expected) {
        return Result<Span<const uint8>>::Failure(expected.Error());
    }

    auto stored = PlumeTypeRegistry::Find(binding.binding.type.View());
    if (!stored) {
        return Result<Span<const uint8>>::Failure(stored.Error());
    }

    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(expected.Value());
    if (stored.Value() != expected.Value() || layout == nullptr ||
        binding.value.Size() != layout->valueBytes) {
        return Result<Span<const uint8>>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<Span<const uint8>>::Success(binding.value.View());
}

Result<int32> PlumeReadBindingInt(const PlumeParameterBindingWithValue& binding) noexcept {
    auto bytes = PlumeBindingValueBytes(binding, ParameterBindingIntType);
    if (!bytes) {
        return Result<int32>::Failure(bytes.Error());
    }

    int32 value = 0;
    platform::MemoryCopy(&value, bytes.Value().Data(), sizeof(value));
    return Result<int32>::Success(value);
}

Result<void> PlumeSetBindingInt(PlumeParameterBindingWithValue& binding, int32 value) noexcept {
    Array<uint8> bytes(binding.value.GetAllocator());
    if (auto resized = bytes.TryResize(sizeof(value)); !resized) {
        return resized;
    }

    String type(binding.binding.type.GetAllocator());
    if (auto assigned = type.TryAssign(ParameterBindingIntType); !assigned) {
        return assigned;
    }

    platform::MemoryCopy(bytes.Data(), &value, sizeof(value));
    binding.value = Move(bytes);
    binding.binding.type = Move(type);
    return Result<void>::Success();
}

} // namespace rocks
