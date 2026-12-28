// 고를 수 있는 클래스 모으기(Docs/Design/RocksStrata 56.3절).
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/ClassPicker/ClassChoices.h>
#include <EditorFramework/Style/ClassIcons.h>
#include <Meta/EditorMetadata.h>
#include <Object/EditorDisplayText.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>

namespace rocks::editor {

namespace {

bool IsPickableClass(const TypeSchema& schema) noexcept {
    return !HasFlag(schema.flags, TypeFlags::Abstract) &&
           !HasFlag(schema.flags, TypeFlags::Deprecated) &&
           (schema.editor == nullptr ||
            !HasFlag(schema.editor->flags, TypeEditFlags::HiddenInPicker));
}

bool IsClassChoiceBefore(const ClassChoice& left, const ClassChoice& right) noexcept {
    const int order =
        CompareIgnoringAsciiCase(left.name.SourcePattern(), right.name.SourcePattern());
    if (order != 0) {
        return order < 0;
    }

    return left.type.high != right.type.high ? left.type.high < right.type.high
                                             : left.type.low < right.type.low;
}

Result<ClassChoice> MakeClassChoice(TypeRegistry& types, const TypeLease& lease) noexcept {
    auto name = TypeDisplayName(lease.Schema());
    if (!name) {
        return Result<ClassChoice>::Failure(name.Error());
    }

    auto help = TypeHelp(lease.Schema());
    if (!help) {
        return Result<ClassChoice>::Failure(help.Error());
    }

    auto icon = ClassIcons::NameOf(types, lease.Id());
    if (!icon) {
        return Result<ClassChoice>::Failure(icon.Error());
    }

    ClassChoice choice;
    choice.type = lease.Id();
    choice.name = Move(name.Value());
    choice.help = Move(help.Value());
    choice.icon = ClassIcons::KeyOf(icon.Value());
    return Result<ClassChoice>::Success(Move(choice));
}

Result<void> AppendClassChoices(TypeRegistry& types, TypeId base, const ClassChoiceFilter& filter,
                                Array<ClassChoice>& out) noexcept {
    // 등록되지 않은 기반이면 후보가 없는 것이 아니라 오류다.
    if (auto known = types.Acquire(base); !known) {
        return Result<void>::Failure(known.Error());
    }

    Array<TypeVersionEntry> listed(out.GetAllocator());
    if (auto got = types.ListTypeVersions(listed); !got) {
        return got;
    }

    for (const TypeVersionEntry& entry : listed) {
        if (entry.kind != TypeKind::Class) {
            continue;
        }

        auto lease = types.Acquire(entry.type);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        const TypeLease& candidate = lease.Value();
        if (!candidate.IsA(base) || !IsPickableClass(candidate.Schema()) ||
            (filter.IsBound() && !filter.Execute(candidate))) {
            continue;
        }

        auto made = MakeClassChoice(types, candidate);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto pushed = out.TryPushBack(Move(made.Value())); !pushed) {
            return pushed;
        }
    }

    out.Sort(&IsClassChoiceBefore);
    return Result<void>::Success();
}

} // namespace

Result<void> CollectClassChoices(TypeRegistry& types, TypeId base, const ClassChoiceFilter& filter,
                                 Array<ClassChoice>& out) noexcept {
    out.Clear();
    auto collected = AppendClassChoices(types, base, filter, out);
    if (!collected) {
        out.Clear();
    }

    return collected;
}

} // namespace rocks::editor
