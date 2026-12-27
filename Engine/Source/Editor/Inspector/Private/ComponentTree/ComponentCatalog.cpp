#include "ComponentCatalog.h"

#include "../InspectorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/Style/BasicShapes.h>
#include <EditorFramework/Style/ClassIcons.h>
#include <Localization/Loc.h>
#include <Localization/MetadataTextId.h>
#include <Localization/TextSort.h>
#include <Meta/EditorMetadata.h>
#include <Object/EditorDisplayText.h>
#include <Object/TypeRegistry.h>
#include <World/Component.generated.h>

namespace rocks::editor {

namespace {

// 묶음 제목이다(UE FComponentTypeRegistry — Common·Basic Shapes, 범주가 없으면 Custom).
constexpr TextLiteral ComponentCatalogCommon = Loc("Inspector.ComponentCatalog.Common", "Common");
constexpr TextLiteral ComponentCatalogShapes =
    Loc("Inspector.ComponentCatalog.BasicShapes", "Basic Shapes");
constexpr TextLiteral ComponentCatalogCustom = Loc("Inspector.ComponentCatalog.Custom", "Custom");

// Common 묶음의 타입 도구 이름과 순서다(UE BaseEditor.ini CommonComponents 가운데 있는 것).
constexpr StringView ComponentCatalogCommonTypes[] = {
    "StaticMeshComponent", "SkeletalMeshComponent", "PointLightComponent", "AudioComponent",
    "SceneComponent"};

// 기본 도형을 놓는 타입이다.
constexpr StringView ComponentCatalogShapeType = "StaticMeshComponent";

// name의 고를 수 있는 타입이다. 이 빌드에 없으면(모듈이 빠진 프로그램) 무효 lease로 성공이다.
Result<TypeLease> AcquireCatalogType(TypeRegistry& types, StringView name) noexcept {
    auto lease = types.AcquireByToolName(Span<const char>(name.Data(), name.ByteCount()));
    if (!lease && lease.Error() == ErrorCode::NotFound) {
        Log::Debug(LogInspector,
                   "The component '{Type}' is not registered; the Add list leaves it out", name);
        return Result<TypeLease>::Success(TypeLease{});
    }

    if (lease && !ComponentCatalog::IsAddable(lease.Value())) {
        return Result<TypeLease>::Success(TypeLease{});
    }

    return lease;
}

// 타입 항목의 이름·도움말·아이콘을 채운다(묶음은 부른 쪽이 정한다).
Result<void> DescribeCatalogType(TypeRegistry& types, const TypeSchema& schema,
                                 ComponentCatalogEntry& entry) noexcept {
    entry.type = schema.id;
    auto name = TypeDisplayName(schema);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    entry.name = Move(name.Value());
    auto help = TypeHelp(schema);
    if (!help) {
        return Result<void>::Failure(help.Error());
    }

    entry.help = Move(help.Value());
    auto icon = ClassIcons::NameOf(types, schema.id);
    if (!icon) {
        return Result<void>::Failure(icon.Error());
    }

    entry.icon = ClassIcons::KeyOf(icon.Value());
    return Result<void>::Success();
}

Result<void> AppendCatalogCommon(TypeRegistry& types, Array<ComponentCatalogEntry>& out) noexcept {
    for (const StringView name : ComponentCatalogCommonTypes) {
        auto lease = AcquireCatalogType(types, name);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        if (!lease.Value().IsValid()) {
            continue;
        }

        ComponentCatalogEntry entry{.rank = ComponentCatalogRank::Common,
                                    .group = Text(ComponentCatalogCommon)};
        if (auto described = DescribeCatalogType(types, lease.Value().Schema(), entry);
            !described) {
            return described;
        }

        if (auto pushed = out.TryPushBack(Move(entry)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> AppendCatalogShapes(TypeRegistry& types, Array<ComponentCatalogEntry>& out) noexcept {
    auto lease = AcquireCatalogType(types, ComponentCatalogShapeType);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    if (!lease.Value().IsValid()) {
        return Result<void>::Success();
    }

    for (const BasicShape& shape : BasicShapes::All()) {
        ComponentCatalogEntry entry{.rank = ComponentCatalogRank::BasicShapes,
                                    .group = Text(ComponentCatalogShapes),
                                    .name = Text(shape.label),
                                    .type = lease.Value().Schema().id,
                                    .icon = ClassIcons::KeyOf(shape.name),
                                    .shapePath = shape.path,
                                    .shapeName = shape.name};
        if (auto pushed = out.TryPushBack(Move(entry)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> AppendCatalogTypes(TypeRegistry& types, Array<ComponentCatalogEntry>& out) noexcept {
    Array<TypeVersionEntry> listed(out.GetAllocator());
    if (auto got = types.ListTypeVersions(listed); !got) {
        return got;
    }

    for (const TypeVersionEntry& version : listed) {
        if (version.kind != TypeKind::Class) {
            continue;
        }

        auto lease = types.Acquire(version.type);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        if (!ComponentCatalog::IsAddable(lease.Value())) {
            continue;
        }

        const TypeSchema& schema = lease.Value().Schema();
        ComponentCatalogEntry entry{.rank = ComponentCatalogRank::Category,
                                    .group = Text(ComponentCatalogCustom)};
        if (schema.editor != nullptr && !schema.editor->category.IsEmpty()) {
            const StringView path(schema.editor->category.Data(), schema.editor->category.Size());
            auto group = CategoryText(path);
            if (!group) {
                return Result<void>::Failure(group.Error());
            }

            entry.group = Move(group.Value());
            entry.groupId = CategoryTextId(path);
        }

        if (auto described = DescribeCatalogType(types, schema, entry); !described) {
            return described;
        }

        if (auto pushed = out.TryPushBack(Move(entry)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 범주 항목의 차례다: 보이는 묶음 이름 → 보이는 이름 → 타입 id. 글이 같고 문구가 다른 두 묶음
// ("A|Editor"·"B|Editor")이 섞이면 제목이 되풀이되므로 묶음 이름 뒤에 문구 id도 본다. Common·Basic
// Shapes는 넣은 순서를 지키므로 정렬하지 않는다(범주 구간만 정렬한다).
Result<void> AppendCatalogKey(const ComponentCatalogEntry& entry, ShownTextKey& key) noexcept {
    auto added = key.Append(entry.group);
    if (added) {
        added = key.AppendNumber(entry.groupId.high);
    }

    if (added) {
        added = key.AppendNumber(entry.groupId.low);
    }

    if (added) {
        added = key.Append(entry.name);
    }

    if (added) {
        added = key.AppendNumber(entry.type.high);
    }

    return added ? key.AppendNumber(entry.type.low) : Move(added);
}

bool IsCatalogSpace(char byte) noexcept {
    return byte == ' ' || byte == '\t';
}

// filter의 낱말마다 texts 가운데 하나에 들어 있는지다.
bool ContainsCatalogWords(StringView filter, Span<const StringView> texts) noexcept {
    usize at = 0;
    while (at < filter.ByteCount()) {
        if (IsCatalogSpace(filter.Data()[at])) {
            ++at;
            continue;
        }

        const usize start = at;
        while (at < filter.ByteCount() && !IsCatalogSpace(filter.Data()[at])) {
            ++at;
        }

        const StringView word(filter.Data() + start, at - start);
        bool found = false;
        for (const StringView text : texts) {
            found = found || text.Contains(word);
        }

        if (!found) {
            return false;
        }
    }

    return true;
}

} // namespace

bool ComponentCatalog::IsAddable(const TypeLease& lease) noexcept {
    if (lease.Kind() != TypeKind::Class || !lease.IsA(ObjectTypeIdOf<Component>())) {
        return false;
    }

    const TypeSchema& schema = lease.Schema();
    if (HasFlag(schema.flags, TypeFlags::Abstract) ||
        HasFlag(schema.flags, TypeFlags::Deprecated)) {
        return false;
    }

    return schema.editor == nullptr ||
           (!HasFlag(schema.editor->flags, TypeEditFlags::NotPlaceable) &&
            !HasFlag(schema.editor->flags, TypeEditFlags::HiddenInPicker));
}

Result<void> ComponentCatalog::Collect(TypeRegistry& types,
                                       Array<ComponentCatalogEntry>& out) noexcept {
    out.Clear();
    Array<ComponentCatalogEntry> categories(out.GetAllocator());
    auto collected = AppendCatalogCommon(types, out);
    if (collected) {
        collected = AppendCatalogShapes(types, out);
    }

    if (collected) {
        collected = AppendCatalogTypes(types, categories);
    }

    if (collected) {
        collected = SortByShownText(categories.View(), CurrentTextContext(), &AppendCatalogKey);
    }

    if (collected) {
        collected = out.TryReserve(out.Size() + categories.Size());
    }

    if (!collected) {
        out.Clear();
        return collected;
    }

    for (ComponentCatalogEntry& entry : categories) {
        // 자리를 미리 잡아 실패하지 않는다.
        (void)out.TryPushBack(Move(entry));
    }

    return Result<void>::Success();
}

Result<void> ComponentCatalog::Exclude(TypeRegistry& types, TypeId base,
                                       Array<ComponentCatalogEntry>& entries) noexcept {
    Array<ComponentCatalogEntry> kept(entries.GetAllocator());
    Result<void> filtered = kept.TryReserve(entries.Size());
    for (usize index = 0; filtered && index < entries.Size(); ++index) {
        const auto derived = types.IsA(entries[index].type, base);
        if (!derived) {
            filtered = Result<void>::Failure(derived.Error());
        } else if (!derived.Value()) {
            filtered = kept.TryPushBack(Move(entries[index]));
        }
    }

    entries.Clear();
    if (filtered) {
        entries = Move(kept);
    }

    return filtered;
}

Result<bool> ComponentCatalog::Matches(const ComponentCatalogEntry& entry, StringView filter,
                                       const TextContextSnapshot& context) noexcept {
    const StringView sources[] = {entry.name.SourcePattern(), entry.group.SourcePattern()};
    if (ContainsCatalogWords(filter, sources)) {
        return Result<bool>::Success(true);
    }

    auto name = ResolveText(entry.name, context);
    if (!name) {
        return Result<bool>::Failure(name.Error());
    }

    auto group = ResolveText(entry.group, context);
    if (!group) {
        return Result<bool>::Failure(group.Error());
    }

    // 한 낱말은 이름, 다른 낱말은 묶음에 있어도 된다("light spot").
    const StringView shown[] = {name.Value().value.View(), group.Value().value.View(), sources[0],
                                sources[1]};
    return Result<bool>::Success(ContainsCatalogWords(filter, shown));
}

} // namespace rocks::editor
