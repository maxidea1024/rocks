#include "AgentFieldNames.h"

#include "AgentTypes.h"

#include <Meta/EditorMetadata.h>
#include <Meta/TypeSchema.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>

namespace rocks::editor {

namespace {

// 이보다 짧은 필드 이름은 물은 글에 들어 있어도 비슷하다고 보지 않는다(`x`는 어디에나 있다).
constexpr usize MinContainedName = 4;

StringView NameOf(const FieldSchema& field) noexcept {
    const Span<const char> name = EffectiveToolName(field);
    return StringView(name.Data(), name.Size());
}

usize FindField(const TypeSchema& schema, StringView name) noexcept {
    for (usize index = 0; index < schema.fields.Size(); ++index) {
        if (EqualsIgnoringAsciiCase(EffectiveToolName(schema.fields[index]),
                                    Span<const char>(name.Data(), name.ByteCount()))) {
            return index;
        }
    }

    return IndexNone;
}

// 인스펙터에서 고칠 수 있는 필드인지다.
bool IsEditable(const FieldSchema& field) noexcept {
    return field.editor != nullptr && field.editor->exposure == EditExposure::Edit;
}

// path의 첫 단계가 끝나는 자리다. key 안의 점(`byName["a.b"]`)은 단계를 나누지 않는다.
usize StepEnd(StringView path) noexcept {
    bool inKey = false;
    for (usize index = 0; index < path.ByteCount(); ++index) {
        const char at = path.Data()[index];
        if (at == '[' || at == ']') {
            inKey = at == '[';
        } else if (at == '.' && !inKey) {
            return index;
        }
    }

    return path.ByteCount();
}

bool IsSimilar(StringView name, StringView asked) noexcept {
    return !asked.IsEmpty() &&
           (name.Contains(asked) || (name.ByteCount() >= MinContainedName && asked.Contains(name)));
}

// schema가 선언한 필드의 이름을 names에 잇는다. find는 필드 ID로 fields의 번호를 찾는다.
template <class Find>
void AppendDeclared(const TypeSchema& schema, Span<const FieldSchema> fields, const Find& find,
                    Array<StringView>& names) noexcept {
    if (schema.editor == nullptr) {
        return;
    }

    for (const Guid id : schema.editor->fieldOrder) {
        const usize index = find(id);
        if (index < fields.Size() && IsEditable(fields[index])) {
            static_cast<void>(names.TryPushBack(NameOf(fields[index])));
        }
    }
}

} // namespace

AgentFieldNames::Missing AgentFieldNames::FindMissing(const TypeLease& type,
                                                      StringView path) noexcept {
    Missing missing;
    bool inStruct = false;
    while (!path.IsEmpty()) {
        const usize end = StepEnd(path);
        const StringView step = path.SliceBytes(0, end);
        // 원소 단계(`points[0]`)는 필드의 이름만 본다.
        const usize bracket = step.Find("[");
        const StringView name =
            bracket == StringView::NotFound ? step : step.SliceBytes(0, bracket);
        const usize index = FindField(inStruct ? missing.inside.Schema() : type.Schema(), name);
        if (index == IndexNone) {
            missing.name = name;
            missing.found = true;
            return missing;
        }

        missing.inside = inStruct ? missing.inside.FieldStruct(index) : type.FieldStruct(index);
        // 멤버가 없는 값 뒤의 이름이다. 있는 이름을 댈 수 없다.
        if (missing.inside.IsEmpty() || end == path.ByteCount()) {
            return missing;
        }

        inStruct = true;
        path = path.SliceBytes(end + 1, path.ByteCount() - end - 1);
    }

    return missing;
}

void AgentFieldNames::CollectOwners(ObjectHandle object, Array<ObjectHandle>& owners) noexcept {
    static_cast<void>(owners.TryPushBack(object));
    static_cast<void>(world_.With<Actor>(object, [&](Actor& actor) noexcept {
        static_cast<void>(owners.TryAppend(actor.Components()));
    }));
}

void AgentFieldNames::CollectNames(const TypeLease& type, StructView inside,
                                   Array<StringView>& names) noexcept {
    names.Clear();
    if (!inside.IsEmpty()) {
        AppendDeclared(
            inside.Schema(), inside.Schema().fields,
            [&](Guid id) noexcept { return inside.FieldIndex(id); }, names);
        return;
    }

    // 이름은 type의 스키마를 가리키므로 기반의 lease를 놓아도 산다.
    const TypeSchema& schema = type.Schema();
    const auto find = [&](Guid id) noexcept { return type.FieldIndex(id); };
    AppendDeclared(schema, schema.fields, find, names);
    TypeId base = schema.baseType;
    while (base != TypeId{}) {
        const auto parent = world_.Objects().Types().Acquire(base);
        if (!parent) {
            return;
        }

        AppendDeclared(parent.Value().Schema(), schema.fields, find, names);
        base = parent.Value().Schema().baseType;
    }
}

void AgentFieldNames::Explain(ObjectHandle object, StringView path,
                              StringBuilderBase& out) noexcept {
    Array<ObjectHandle> owners(allocator_);
    CollectOwners(object, owners);
    Array<StringView> names(allocator_);
    StringBuilder<512> similar(allocator_);
    StringBuilder<1024> listed(allocator_);
    usize similarCount = 0;
    for (const ObjectHandle owner : owners) {
        const auto type = world_.Objects().AcquireType(world_.Access(), owner);
        if (!type) {
            continue;
        }

        const Missing missing = FindMissing(type.Value(), path);
        if (!missing.found) {
            continue;
        }

        CollectNames(type.Value(), missing.inside, names);
        const Span<const char> inside =
            missing.inside.IsEmpty() ? Span<const char>() : missing.inside.Schema().name;
        const StringView holder = missing.inside.IsEmpty()
                                      ? AgentTypeName(type.Value())
                                      : StringView(inside.Data(), inside.Size());
        for (const StringView name : names) {
            if (similarCount < MaxSimilar && IsSimilar(name, missing.name)) {
                static_cast<void>(similar.TryAppendFormat(
                    "{}{} ({})", similarCount == 0 ? "" : ", ", name, holder));
                ++similarCount;
            }
        }

        if (names.IsEmpty()) {
            continue;
        }

        static_cast<void>(
            listed.TryAppendFormat("{}{} has ", listed.IsEmpty() ? "" : ". ", holder));
        const usize count = names.Size() < MaxListed ? names.Size() : MaxListed;
        for (usize index = 0; index < count; ++index) {
            static_cast<void>(listed.TryAppendFormat("{}{}", index == 0 ? "" : ", ", names[index]));
        }

        if (names.Size() > count) {
            static_cast<void>(listed.TryAppendFormat(" +{} more", names.Size() - count));
        }
    }

    if (similarCount != 0) {
        static_cast<void>(out.TryAppendFormat("Similar: {}", similar.View()));
    } else {
        static_cast<void>(out.TryAppend(listed.View()));
    }
}

} // namespace rocks::editor
