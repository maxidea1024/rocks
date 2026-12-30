#include <Base/Compiler.h>
#include <Object/NativeClass.h>
#include <Object/TypeRegistry.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <World/WorldSettingsClassResolve.h>

namespace rocks {

Result<TypeId> ResolveWorldSettingsClass(TypeRegistry& types, StringView className,
                                         WorldSettingsClassFailure* failure) noexcept {
    WorldSettingsClassFailure why{};
    const TypeId fallback = ObjectTypeIdOf<WorldSettings>();
    const auto report = [&](ErrorCode error) noexcept {
        if (failure != nullptr) {
            *failure = why;
        }

        return Result<TypeId>::Failure(error);
    };

    if (className.IsEmpty()) {
        return Result<TypeId>::Success(fallback);
    }

    auto parsed = ParseClassReferenceText(types, className, fallback, &why.parse);
    if (!parsed) {
        return report(parsed.Error());
    }

    if (parsed.Value() == TypeId{}) {
        return Result<TypeId>::Success(fallback);
    }

    // 추상 클래스는 Level에 둘 수 없다(UE도 추상 WorldSettings 클래스로 spawn하지 못한다).
    auto lease = types.Acquire(parsed.Value());
    if (!lease) {
        why.uninspectable = true;
        return report(lease.Error());
    }

    if (HasFlag(lease.Value().Schema().flags, TypeFlags::Abstract)) {
        why.abstract = true;
        return report(ErrorCode::InvalidArgument);
    }

    return parsed;
}

const char* WorldSettingsClassFailureReason(const WorldSettingsClassFailure& failure) noexcept {
    if (failure.abstract) {
        return "the class is abstract; set a concrete class derived from WorldSettings";
    }

    if (failure.uninspectable) {
        return "the class could not be inspected";
    }

    return ClassReferenceTextFailureReason(failure.parse);
}

} // namespace rocks
