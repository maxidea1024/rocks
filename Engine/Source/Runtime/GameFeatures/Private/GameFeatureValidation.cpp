#include <Core/Text/StringBuilder.h>
#include <GameFeatures/GameFeatureAction.generated.h>
#include <GameFeatures/GameFeatureData.generated.h>
#include <GameFeatures/GameFeatureData.h>
#include <GameFeatures/GameFeatureValidation.h>

namespace rocks {
namespace {

// action이 쓴 이유의 inline byte 수다(넘으면 allocator로 자란다).
constexpr usize ActionProblemBytes = 256;

// 쿠킹 패키지에서 빠지는 클래스 표지다.
constexpr uint32 NotCookedTypeFlags =
    UnsaveableTypeFlags | static_cast<uint32>(TypeFlags::EditorOnly);

StringView ActionTypeName(const TypeLease& type) noexcept {
    const TypeSchema& schema = type.Schema();
    const Span<const char> name = schema.toolName.Size() != 0 ? schema.toolName : schema.name;
    return StringView(name.Data(), name.Size());
}

// 이유를 problem에 붙이고 InvalidArgument로 실패한다(붙이지 못하면 그 오류).
template <typename... Args>
Result<void> Reject(StringBuilderBase& problem, StringView format, const Args&... args) noexcept {
    if (auto written = problem.TryAppendFormat(format, args...); !written) {
        return written;
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

// index번 action 하나를 본다.
Result<void> ValidateAction(ObjectRegistry& registry, const ObjectAccessContext& access,
                            ObjectHandle handle, usize index, Allocator& allocator,
                            StringBuilderBase& problem) noexcept {
    if (handle.IsNull()) {
        return Reject(problem,
                      "action {} is empty; its class may belong to a plugin that is not enabled",
                      index);
    }

    auto type = registry.AcquireType(access, handle);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    const StringView name = ActionTypeName(type.Value());
    if ((type.Value().Schema().flags & NotCookedTypeFlags) != 0) {
        return Reject(problem,
                      "action {} ({}) has an editor-only, transient or deprecated class, which "
                      "cooked data leaves out",
                      index, name);
    }

    auto borrowed = registry.Resolve<GameFeatureAction>(access, handle);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto action = borrowed.Value().Get();
    if (!action) {
        return Result<void>::Failure(action.Error());
    }

    StringBuilder<ActionProblemBytes> reason(allocator);
    auto valid = action.Value()->Validate(registry, reason);
    if (valid) {
        return valid;
    }

    if (valid.Error() != ErrorCode::InvalidArgument) {
        return valid;
    }

    return Reject(problem, "action {} ({}): {}", index, name,
                  reason.View().IsEmpty() ? StringView("its settings are not valid")
                                          : reason.View());
}

} // namespace

Result<void> ValidateGameFeatureData(ObjectRegistry& registry, const ObjectAccessContext& access,
                                     ObjectHandle data, Allocator& allocator,
                                     StringBuilderBase& problem) noexcept {
    auto borrowed = registry.Resolve<GameFeatureData>(access, data);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto pointer = borrowed.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    const ObjectRefArray<GameFeatureAction>& actions = pointer.Value()->actions;
    for (usize index = 0; index < actions.Size(); ++index) {
        if (auto valid =
                ValidateAction(registry, access, actions[index], index, allocator, problem);
            !valid) {
            return valid;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
