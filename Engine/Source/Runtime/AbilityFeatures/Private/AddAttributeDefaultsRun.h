#pragma once

#include <Abilities/AttributeDefaultsHandle.h>
#include <Abilities/AttributeSetEntry.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <GameFeatures/GameFeatureActionRun.h>

namespace rocks::detail {

// GameFeatureActionAddAttributeDefaults의 실행 객체다(Docs/Design/Abilities 11.2.2절). World마다
// 등록을 하나 쥔다.
class AddAttributeDefaultsRun final : public GameFeatureActionRun {
public:
    explicit AddAttributeDefaultsRun(Allocator& allocator) noexcept
        : allocator_(allocator), feature_(allocator), entries_(allocator), added_(allocator) {
    }

    Result<void> Prepare(StringView feature, Span<const AttributeSetEntry> entries) noexcept;

    Result<void> OnWorldAdded(GameFeatureInstance& instance, World& world) noexcept override;
    void OnWorldRemoved(GameFeatureInstance& instance, World& world) noexcept override;

private:
    struct Added {
        World* world = nullptr;
        AttributeDefaultsHandle handle;
    };

    Allocator& allocator_;
    String feature_;
    Array<AttributeSetEntry> entries_;
    Array<Added> added_;
};

} // namespace rocks::detail
