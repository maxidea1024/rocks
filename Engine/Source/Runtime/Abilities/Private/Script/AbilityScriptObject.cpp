#include "AbilityObjectRecord.h"
#include "AbilityScriptLog.h"
#include "AbilityScriptValues.h"

#include <Abilities/Script/AbilityScriptObject.generated.h>
#include <Abilities/Script/AbilityScriptObject.h>
#include <Object/ObjectRegistry.h>
#include <World/World.h>

namespace rocks {

detail::AbilityObjectRecord::~AbilityObjectRecord() {
    (void)world.With<AbilityScriptObject>(
        object.Handle(), [](AbilityScriptObject& value) noexcept { value.DropValue(); });
}

AbilityScriptObject::AbilityScriptObject(Allocator&) noexcept {
}

AbilityScriptObject::~AbilityScriptObject() noexcept = default;

void AbilityScriptObject::KeepWith(WeakObjectRef<Object> owner) const noexcept {
    constexpr StringView Function("KeepWith");
    if (!CheckValue(Function)) {
        return;
    }

    if (IsBorrowed()) {
        Warn(Function, ErrorCode::Unsupported);
        return;
    }

    (void)Check(Function, owner.Handle().IsNull()
                              ? Result<void>::Failure(ErrorCode::InvalidArgument)
                              : detail::AbilityScriptValues::Keep(Hold(), owner.Handle()));
}

bool AbilityScriptObject::CheckValue(StringView function) const noexcept {
    if (HasValue()) {
        return true;
    }

    // 끝난 능력이나 지난 프레임이 만든 것이다.
    Warn(function, ErrorCode::Destroyed);
    return false;
}

bool AbilityScriptObject::Check(StringView function, const Result<void>& result) const noexcept {
    if (!result) {
        Warn(function, result.Error());
    }

    return result.IsOk();
}

void AbilityScriptObject::Warn(StringView function, ErrorCode error) const noexcept {
    detail::WarnAbilityScript("AbilityScriptObject", function, error);
}

} // namespace rocks
