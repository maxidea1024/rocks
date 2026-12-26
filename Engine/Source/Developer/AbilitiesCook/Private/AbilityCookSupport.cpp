#include "AbilityCookSupport.h"

#include <Abilities/AttributeKey.h>
#include <Abilities/AttributeSet.generated.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetNugget/NuggetKey.h>
#include <Core/Containers/Array.h>
#include <Object/TypeRegistry.h>

namespace rocks {

Result<void> AbilityCookFail(CookContext& context, AssetDiagnosticCode code,
                             ErrorCode error) noexcept {
    if (context.failure != nullptr) {
        *context.failure = AssetDiagnostic{};
        context.failure->code = code;
        context.failure->error = error;
        context.failure->asset = context.entry != nullptr ? context.entry->id : AssetId{};
    }

    return Result<void>::Failure(error);
}

StringView AbilityCookPath(const CookContext& context) noexcept {
    return context.entry != nullptr ? context.entry->path.View() : StringView("(unknown)");
}

Result<ContentHash> HashAbilityAttributeSets(Allocator& allocator, TypeRegistry& types) noexcept {
    using Out = Result<ContentHash>;
    Array<TypeVersionEntry> list(allocator);
    if (auto listed = types.ListTypeVersions(list); !listed) {
        return Out::Failure(listed.Error());
    }

    NuggetKeyWriter writer;
    for (const TypeVersionEntry& entry : list) {
        if (entry.kind != TypeKind::Class) {
            continue;
        }

        auto set = types.AcquireDerivedClass(entry.type, TypeIdOf<AttributeSet>());
        if (!set) {
            if (set.Error() == ErrorCode::InvalidArgument) {
                continue;
            }

            return Out::Failure(set.Error());
        }

        writer.WriteGuid(entry.type);
        writer.WriteBool(HasFlag(set.Value().Schema().flags, TypeFlags::Abstract));
        for (const FieldSchema& field : set.Value().Schema().fields) {
            if (const StringView name = AttributeKey::NameOf(field); !name.IsEmpty()) {
                writer.WriteString(name);
            }
        }
    }

    return writer.Finish();
}

} // namespace rocks
