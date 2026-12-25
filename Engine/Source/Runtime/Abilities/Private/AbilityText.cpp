#include "AbilityText.h"

#include "AbilityGrant.h"
#include "AttributeNode.h"
#include "AttributeSetRecord.h"

#include <Abilities/AbilityWorldSubsystem.h>
#include <AssetRuntime/AssetManager.h>
#include <Object/Object.h>
#include <World/World.h>

namespace rocks::detail {

StringView ShortTypeName(StringView name) noexcept {
    StringView space;
    StringView last;
    return name.Split("::", space, last, StringComparison::CaseSensitive,
                      StringSearchDirection::FromEnd)
               ? last
               : name;
}

void AppendObjectName(World& world, ObjectHandle object, StringBuilderBase& out) noexcept {
    if (object.IsNull()) {
        out.Append("none");
        return;
    }

    const auto named = world.With<Object>(object, [&](Object& value) noexcept {
        const TypeLease type = value.GetType();
        out.AppendFormat("{}#{}", ShortTypeName(type.Name()), object.slot);
    });
    if (!named) {
        out.AppendFormat("gone#{}", object.slot);
    }
}

void AppendTagNames(const tags::TagDictionary& dictionary, Span<const tags::TagId> tags,
                    StringBuilderBase& out) noexcept {
    StringView separator;
    for (const tags::TagId tag : tags) {
        out.Append(separator).Append(dictionary.Name(tag));
        separator = ", ";
    }
}

void AppendAttributeName(const AttributeNode& node, StringBuilderBase& out) noexcept {
    out.AppendFormat("{}.{}", ShortTypeName(node.set->type.Name()), node.name);
}

void AppendAssetPath(const World& world, AssetId asset, StringBuilderBase& out) noexcept {
    const auto* const subsystem = world.GetSubsystem<AbilityWorldSubsystem>();
    const AssetManager* const manager = subsystem != nullptr ? subsystem->Manager() : nullptr;
    const auto path = manager != nullptr ? manager->PathOf(asset)
                                         : Result<StringView>::Failure(ErrorCode::NotFound);
    if (path) {
        out.Append(path.Value());
    } else {
        out.AppendFormat("{}", asset);
    }
}

void AppendAbilityName(const World& world, const AbilityGrant& grant,
                       StringBuilderBase& out) noexcept {
    if (grant.templates) {
        out.Append(grant.Definition().name.View());
    } else {
        AppendAssetPath(world, grant.asset, out);
    }
}

} // namespace rocks::detail
