#include "ShellReferenceLocation.h"

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Localization/Loc.h>
#include <Object/EditorDisplayText.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>

// 끊긴 참조의 자리를 표시 이름으로 바꾼다(Docs/Design/RocksStrata 60.3절).
namespace rocks::editor {

namespace {

constexpr TextLiteral ReferenceMemberText =
    Loc("Shell.MissingReferences.Member", "{Path}.{Field}",
        {.note = "Path to a property. Path is the containing property, Field is its member."});
constexpr TextLiteral ReferenceElementText =
    Loc("Shell.MissingReferences.Element", "{Field}{Index}",
        {.note = "Element of a list property. Index already has its brackets, like [2]."});

Result<TypeLease> AcquireSchema(TypeRegistry& types, TypeId type, TypeKind kind) noexcept {
    return kind == TypeKind::Struct ? types.AcquireValueType(type, kind) : types.Acquire(type);
}

// 표시 이름의 번역 id는 필드를 선언한 타입에 달려 있다. 상속한 필드는 가장 먼 조상까지 올라간다.
Result<Text> FieldText(TypeRegistry& types, TypeId owner, TypeKind kind,
                       const FieldSchema& field) noexcept {
    auto declaring = AcquireSchema(types, owner, kind);
    if (!declaring) {
        return Result<Text>::Failure(declaring.Error());
    }

    while (declaring.Value().Schema().baseType != TypeId{}) {
        auto base = AcquireSchema(types, declaring.Value().Schema().baseType, kind);
        if (!base) {
            return Result<Text>::Failure(base.Error());
        }

        if (base.Value().FieldIndex(field.id) == TypeLease::NoField) {
            break;
        }

        declaring = Move(base);
    }

    return FieldDisplayName(declaring.Value().Schema(), field);
}

Result<Text> BuildLocation(Allocator& allocator, ObjectRegistry& registry,
                           const ObjectAccessContext& access, ObjectHandle object,
                           StringView location) noexcept {
    PropertyPathBuffer path;
    if (auto parsed = ParsePropertyPath(registry, access, object, location, path); !parsed) {
        return Result<Text>::Failure(parsed.Error());
    }

    PathFieldChain chain;
    const PropertyPath whole = path.View();
    if (auto resolved = ResolvePathFields(registry, access, object, whole, chain); !resolved) {
        return Result<Text>::Failure(resolved.Error());
    }

    Text shown;
    usize before = 0;
    for (usize index = 0; index < chain.count; ++index) {
        const FieldSchema& field = *chain.fields[index];
        // 여기까지의 글 길이를 재어, 필드 이름 뒤에 붙은 순번이나 키(`[2]`)를 원래 글에서 떼어
        // 온다.
        String prefix(allocator);
        const PropertyPath head{whole.steps.Slice(0, index + 1), whole.keys};
        if (auto formatted = FormatPropertyPath(registry, access, object, head, prefix);
            !formatted) {
            return Result<Text>::Failure(formatted.Error());
        }

        const usize name = before + (index != 0 ? 1 : 0) + EffectiveToolName(field).Size();
        const StringView text = prefix.View();
        auto part = FieldText(registry.Types(), chain.owners[index],
                              index == 0 ? chain.type.Kind() : TypeKind::Struct, field);
        if (!part) {
            return part;
        }

        Text named = Move(part.Value());
        if (text.ByteCount() > name) {
            named = Text::Format(
                ReferenceElementText,
                {{"Field", named},
                 {"Index", Text::FromValue(text.SliceBytes(name, text.ByteCount() - name))}});
        }

        shown = index == 0 ? Move(named)
                           : Text::Format(ReferenceMemberText, {{"Path", shown}, {"Field", named}});
        before = text.ByteCount();
    }

    return Result<Text>::Success(Move(shown));
}

} // namespace

Text ReferenceLocationText(Allocator& allocator, ObjectRegistry& registry,
                           const ObjectAccessContext& access, ObjectHandle object,
                           StringView location) noexcept {
    if (location.IsEmpty()) {
        return Text();
    }

    auto shown = BuildLocation(allocator, registry, access, object, location);
    return shown ? Move(shown.Value()) : Text::FromValue(location);
}

} // namespace rocks::editor
