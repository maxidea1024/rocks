#include "WidgetAnimationEventFunctions.h"

#include <Core/Diagnostics/Log.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogWidgetAnimationEventFunctions{"UiWidget.Animation"};

} // namespace

Result<void> ValidateWidgetAnimationEventKeys(Span<const WidgetAnimationEventKey> keys,
                                              float duration) noexcept {
    float previous = 0;
    for (const auto& key : keys) {
        if (!math::IsFinite(key.time) || key.time < previous || key.time > duration ||
            key.function == Guid{}) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        previous = key.time;
    }

    return Result<void>::Success();
}

Result<FunctionHandle> FindWidgetAnimationEventFunction(TypeRegistry& types, TypeId owner,
                                                        Guid function) noexcept {
    if (function == Guid{} || owner == TypeId{}) {
        return Result<FunctionHandle>::Failure(ErrorCode::NotFound);
    }

    auto found = types.FindFunction(owner, function);
    if (!found) {
        return found;
    }

    const FunctionSchema& schema = found.Value().Schema();
    const auto has = [&schema](FunctionFlags flag) noexcept {
        return (schema.flags & static_cast<uint32>(flag)) != 0;
    };

    // 반환 값이 없다는 것은 결과 칸이 없다는 뜻이다(Result<void>는 결과 칸 없이 오류 코드만 있다).
    if (has(FunctionFlags::Static) || has(FunctionFlags::EditorOnly) ||
        !schema.parameters.IsEmpty() || schema.result.value.kind != ValueKind::Opaque) {
        return Result<FunctionHandle>::Failure(ErrorCode::InvalidArgument);
    }

    return found;
}

Result<void> CallWidgetAnimationEventFunction(ObjectRegistry& objects, ObjectHandle widget,
                                              Guid function) noexcept {
    const auto access = objects.OwnerAccess();
    auto type = objects.AcquireType(access, widget);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    auto found =
        FindWidgetAnimationEventFunction(objects.Types(), type.Value().Schema().id, function);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    FunctionCall call(objects.ObjectAllocator(), Move(found.Value()));
    if (auto prepared = call.Prepare(); !prepared) {
        return prepared;
    }

    if (auto called = call.Invoke(objects, access, widget); !called) {
        return called;
    }

    if (call.FunctionError() != ErrorCode::None) {
        return Result<void>::Failure(call.FunctionError());
    }

    return Result<void>::Success();
}

Delegate<void()> MakeWidgetAnimationEventCallback(ObjectRegistry& objects, ObjectHandle widget,
                                                  Guid function) noexcept {
    ObjectRegistry* registry = &objects;
    return Delegate<void()>::CreateLambda([registry, widget, function]() noexcept {
        if (auto called = CallWidgetAnimationEventFunction(*registry, widget, function); !called) {
            Log::Warning(LogWidgetAnimationEventFunctions,
                         "A widget animation event binding failed ({Error})",
                         ErrorCodeName(called.Error()));
        }
    });
}

} // namespace rocks::ui
