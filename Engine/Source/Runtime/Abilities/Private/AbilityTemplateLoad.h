#pragma once

#include <Abilities/AbilityTemplateLease.h>
#include <Abilities/AbilityTemplateSet.h>
#include <AssetRuntime/AssetManager.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>

namespace rocks::detail {

// lease 하나가 건 함수다. lease가 쥐고, 읽기는 약하게 가리킨다.
struct AbilityTemplateWaiter {
    AbilityTemplateLease::Finished function{};
};

// 에셋 하나를 읽는 일이다. 같은 에셋의 lease들이 함께 쥔다. AbilityTemplateStore가 채운다.
struct AbilityTemplateLoad {
    AbilityTemplateLoad(AssetId id, TypeId assetType, Allocator& allocator) noexcept
        : asset(id), type(assetType), waiters(allocator) {
    }

    bool IsReady() const noexcept {
        return static_cast<bool>(templates);
    }

    AssetId asset{};
    // 사본을 만드는 에셋의 타입이다(AbilityTemplateStore::Load).
    TypeId type{};
    bool finished = false;
    ErrorCode error = ErrorCode::None;
    SharedPtr<const AbilityTemplateSet> templates{};
    // 읽는 동안만 있다. 놓으면 읽기를 그만둔다.
    LoadTicket ticket{};
    Array<WeakPtr<AbilityTemplateWaiter>> waiters;
};

} // namespace rocks::detail
