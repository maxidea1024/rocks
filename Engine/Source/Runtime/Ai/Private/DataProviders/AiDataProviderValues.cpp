#include <Ai/DataProviders/AiDataProviderBinding.h>
#include <Ai/DataProviders/AiDataProviderBoolValue.h>
#include <Ai/DataProviders/AiDataProviderFloatValue.h>
#include <Ai/DataProviders/AiDataProviderIntValue.h>
#include <Core/Move.h>

// data provider 값 struct 셋의 읽기·복사다(Docs/Design/AiRuntime 11.3절).
namespace rocks {

namespace {

// binding을 깊이 복사해 target에 둔다. 실패하면 target은 그대로다.
Result<void> CopyProviderBinding(const InstancedStruct<AiDataProvider>& source,
                                 InstancedStruct<AiDataProvider>& target,
                                 Allocator& allocator) noexcept {
    auto clone = source.TryClone(allocator);
    if (!clone) {
        return Result<void>::Failure(clone.Error());
    }

    target = Move(clone.Value());
    return Result<void>::Success();
}

} // namespace

float AiDataProviderFloatValue::Value(const AiDataProviderBindContext& context) const noexcept {
    const Optional<AiDataProviderValues> bound = BindAiDataProvider(context, binding);
    return bound.HasValue() ? bound.Value().floatValue : defaultValue;
}

Result<void> AiDataProviderFloatValue::TryCopyFrom(const AiDataProviderFloatValue& other,
                                                   Allocator& allocator) noexcept {
    if (auto copied = CopyProviderBinding(other.binding, binding, allocator); !copied) {
        return copied;
    }

    defaultValue = other.defaultValue;
    return Result<void>::Success();
}

int32 AiDataProviderIntValue::Value(const AiDataProviderBindContext& context) const noexcept {
    const Optional<AiDataProviderValues> bound = BindAiDataProvider(context, binding);
    return bound.HasValue() ? bound.Value().intValue : defaultValue;
}

Result<void> AiDataProviderIntValue::TryCopyFrom(const AiDataProviderIntValue& other,
                                                 Allocator& allocator) noexcept {
    if (auto copied = CopyProviderBinding(other.binding, binding, allocator); !copied) {
        return copied;
    }

    defaultValue = other.defaultValue;
    return Result<void>::Success();
}

bool AiDataProviderBoolValue::Value(const AiDataProviderBindContext& context) const noexcept {
    const Optional<AiDataProviderValues> bound = BindAiDataProvider(context, binding);
    return bound.HasValue() ? bound.Value().boolValue : defaultValue;
}

Result<void> AiDataProviderBoolValue::TryCopyFrom(const AiDataProviderBoolValue& other,
                                                  Allocator& allocator) noexcept {
    if (auto copied = CopyProviderBinding(other.binding, binding, allocator); !copied) {
        return copied;
    }

    defaultValue = other.defaultValue;
    return Result<void>::Success();
}

} // namespace rocks
