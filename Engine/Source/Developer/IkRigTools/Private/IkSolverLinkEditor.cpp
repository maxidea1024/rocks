#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <IkRig/IkHierarchy.h>
#include <IkRig/IkRigGoal.h>
#include <IkRig/IkSolverDefinition.generated.h>
#include <IkRig/IkSolverDefinition.h>
#include <IkRigTools/IkSolverLinkEditor.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>

// 솔버가 알린 칸으로 목표와 본을 고치는 일이다(Docs/Design/IkRig 6.4절).

namespace rocks {
namespace {

// `settings.goals[12].goal`이 넉넉히 들어가는 크기다.
constexpr usize LinkPathBytes = 96;

bool IsList(IkSolverLinkKind kind) noexcept {
    return kind == IkSolverLinkKind::Goals || kind == IkSolverLinkKind::Bones;
}

// 목록의 줄에서 이름을 적는 칸이다.
StringView ItemField(IkSolverLinkKind kind) noexcept {
    return kind == IkSolverLinkKind::Goals ? "goal" : "bone";
}

// 솔버 객체의 이름 칸과 목록을 경로로 읽고 쓴다.
class SolverFields {
public:
    SolverFields(ObjectRegistry& registry, const ObjectAccessContext& access,
                 ObjectHandle solver) noexcept
        : registry_(registry), access_(access), solver_(solver) {
    }

    Result<Name> Read(StringView path) noexcept {
        PropertyPathBuffer parsed;
        if (auto found = Parse(path, parsed); !found) {
            return Result<Name>::Failure(found.Error());
        }

        FieldValue value(registry_.ObjectAllocator());
        if (auto read = PathRead(registry_, access_, solver_, parsed.View(), value); !read) {
            return Result<Name>::Failure(read.Error());
        }

        return value.kind == ValueKind::Name ? Result<Name>::Success(value.name)
                                             : Result<Name>::Failure(ErrorCode::TypeMismatch);
    }

    Result<void> Write(StringView path, Name name) noexcept {
        PropertyPathBuffer parsed;
        if (auto found = Parse(path, parsed); !found) {
            return found;
        }

        FieldValue value(registry_.ObjectAllocator());
        value.kind = ValueKind::Name;
        value.name = name;
        return PathWrite(registry_, access_, solver_, parsed.View(), value);
    }

    Result<usize> Count(StringView list) noexcept {
        PropertyPathBuffer parsed;
        if (auto found = Parse(list, parsed); !found) {
            return Result<usize>::Failure(found.Error());
        }

        return PathCount(registry_, access_, solver_, parsed.View());
    }

    Result<Name> ReadItem(const IkSolverLink& list, usize index) noexcept {
        StringBuilder<LinkPathBytes> path(registry_.ObjectAllocator());
        if (auto written = AppendItem(list, index, path); !written) {
            return Result<Name>::Failure(written.Error());
        }

        return Read(path.View());
    }

    Result<void> WriteItem(const IkSolverLink& list, usize index, Name name) noexcept {
        StringBuilder<LinkPathBytes> path(registry_.ObjectAllocator());
        if (auto written = AppendItem(list, index, path); !written) {
            return written;
        }

        return Write(path.View(), name);
    }

    // 기본값인 줄을 끝에 더하고 이름을 적는다.
    Result<void> AddItem(const IkSolverLink& list, Name name) noexcept {
        auto count = Count(list.path);
        if (!count) {
            return Result<void>::Failure(count.Error());
        }

        PropertyPathBuffer parsed;
        if (auto found = ParseElement(list, count.Value(), parsed); !found) {
            return found;
        }

        auto added = PathInsertElement(registry_, access_, solver_, parsed.View(), nullptr);
        return added ? WriteItem(list, count.Value(), name) : Move(added);
    }

    Result<void> RemoveItem(const IkSolverLink& list, usize index) noexcept {
        PropertyPathBuffer parsed;
        if (auto found = ParseElement(list, index, parsed); !found) {
            return found;
        }

        return PathRemoveElement(registry_, access_, solver_, parsed.View());
    }

private:
    Result<void> Parse(StringView path, PropertyPathBuffer& out) noexcept {
        return ParsePropertyPath(registry_, access_, solver_, path, out);
    }

    Result<void> ParseElement(const IkSolverLink& list, usize index,
                              PropertyPathBuffer& out) noexcept {
        StringBuilder<LinkPathBytes> path(registry_.ObjectAllocator());
        if (auto written = path.TryAppendFormat("{}[{}]", list.path, index); !written) {
            return written;
        }

        return Parse(path.View(), out);
    }

    static Result<void> AppendItem(const IkSolverLink& list, usize index,
                                   StringBuilderBase& out) noexcept {
        return out.TryAppendFormat("{}[{}].{}", list.path, index, ItemField(list.kind));
    }

    ObjectRegistry& registry_;
    const ObjectAccessContext& access_;
    ObjectHandle solver_;
};

Result<IkSolverLinks> ReadLinks(ObjectRegistry& registry, const ObjectAccessContext& access,
                                ObjectHandle solver) noexcept {
    auto borrowed = registry.Resolve<IkSolverDefinition>(access, solver);
    if (!borrowed) {
        return Result<IkSolverLinks>::Failure(borrowed.Error());
    }

    auto definition = borrowed.Value().Get();
    return definition ? Result<IkSolverLinks>::Success(definition.Value()->Links())
                      : Result<IkSolverLinks>::Failure(definition.Error());
}

Result<bool> Done(const Result<void>& written) noexcept {
    return written ? Result<bool>::Success(true) : Result<bool>::Failure(written.Error());
}

// 고친 칸이 하나라도 있는지를 모은다.
Result<bool> Combine(bool isChanged, Result<bool> next) noexcept {
    return next ? Result<bool>::Success(isChanged || next.Value()) : Move(next);
}

} // namespace

IkSolverLinkEditor::IkSolverLinkEditor(ObjectRegistry& registry, const ObjectAccessContext& access,
                                       ObjectHandle solver) noexcept
    : registry_(registry), access_(access), solver_(solver) {
}

Result<void> IkSolverLinkEditor::Open() noexcept {
    auto read = ReadLinks(registry_, access_, solver_);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    links_ = read.Value();
    return Result<void>::Success();
}

bool IkSolverLinkEditor::Has(IkSolverLinkKind kind) const noexcept {
    return Find(kind) != nullptr;
}

const IkSolverLink* IkSolverLinkEditor::Find(IkSolverLinkKind kind) const noexcept {
    for (const IkSolverLink& link : links_.fields) {
        if (link.kind == kind) {
            return &link;
        }
    }

    return nullptr;
}

Result<bool> IkSolverLinkEditor::UsesGoal(Name goal) const noexcept {
    SolverFields fields(registry_, access_, solver_);
    for (const IkSolverLink& link : links_.fields) {
        if (link.kind != IkSolverLinkKind::Goal) {
            continue;
        }

        auto used = fields.Read(link.path);
        if (!used) {
            return Result<bool>::Failure(used.Error());
        }

        if (!goal.IsNone() && used.Value() == goal) {
            return Result<bool>::Success(true);
        }
    }

    auto item = FindItem(IkSolverLinkKind::Goals, goal);
    return item ? Result<bool>::Success(item.Value() >= 0) : Result<bool>::Failure(item.Error());
}

Result<bool> IkSolverLinkEditor::HasBone(Name bone) const noexcept {
    auto item = FindItem(IkSolverLinkKind::Bones, bone);
    return item ? Result<bool>::Success(item.Value() >= 0) : Result<bool>::Failure(item.Error());
}

Result<Name> IkSolverLinkEditor::StartBone() const noexcept {
    const IkSolverLink* const link = Find(IkSolverLinkKind::StartBone);
    return link == nullptr ? Result<Name>::Success(Name{})
                           : SolverFields(registry_, access_, solver_).Read(link->path);
}

Result<int32> IkSolverLinkEditor::FindItem(IkSolverLinkKind kind, Name name) const noexcept {
    const IkSolverLink* const list = IsList(kind) ? Find(kind) : nullptr;
    if (list == nullptr || name.IsNone()) {
        return Result<int32>::Success(-1);
    }

    SolverFields fields(registry_, access_, solver_);
    auto count = fields.Count(list->path);
    if (!count) {
        return Result<int32>::Failure(count.Error());
    }

    for (usize index = 0; index < count.Value(); ++index) {
        auto item = fields.ReadItem(*list, index);
        if (!item) {
            return Result<int32>::Failure(item.Error());
        }

        if (item.Value() == name) {
            return Result<int32>::Success(static_cast<int32>(index));
        }
    }

    return Result<int32>::Success(-1);
}

Result<void> IkSolverLinkEditor::ReadItems(IkSolverLinkKind kind, Array<Name>& out) const noexcept {
    const IkSolverLink* const list = IsList(kind) ? Find(kind) : nullptr;
    if (list == nullptr) {
        return Result<void>::Success();
    }

    SolverFields fields(registry_, access_, solver_);
    auto count = fields.Count(list->path);
    if (!count) {
        return Result<void>::Failure(count.Error());
    }

    for (usize index = 0; index < count.Value(); ++index) {
        auto item = fields.ReadItem(*list, index);
        if (!item) {
            return Result<void>::Failure(item.Error());
        }

        if (auto added = out.TryPushBack(item.Value()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<bool> IkSolverLinkEditor::WriteName(StringView path, Name value) noexcept {
    SolverFields fields(registry_, access_, solver_);
    auto current = fields.Read(path);
    if (!current) {
        return Result<bool>::Failure(current.Error());
    }

    // 대소문자만 바꾼 이름도 적는다.
    if (current.Value() == value && current.Value().displayId == value.displayId) {
        return Result<bool>::Success(false);
    }

    return Done(fields.Write(path, value));
}

Result<bool> IkSolverLinkEditor::AddItem(IkSolverLinkKind kind, Name name) noexcept {
    const IkSolverLink* const list = Find(kind);
    if (list == nullptr || name.IsNone()) {
        return Result<bool>::Success(false);
    }

    auto found = FindItem(kind, name);
    if (!found || found.Value() >= 0) {
        return found ? Result<bool>::Success(false) : Result<bool>::Failure(found.Error());
    }

    return Done(SolverFields(registry_, access_, solver_).AddItem(*list, name));
}

Result<bool> IkSolverLinkEditor::RemoveItem(IkSolverLinkKind kind, Name name) noexcept {
    const IkSolverLink* const list = Find(kind);
    bool isChanged = false;
    for (;;) {
        // 같은 이름의 줄이 여럿이면 모두 지운다.
        auto found = FindItem(kind, name);
        if (!found) {
            return Result<bool>::Failure(found.Error());
        }

        if (list == nullptr || found.Value() < 0) {
            return Result<bool>::Success(isChanged);
        }

        auto removed = SolverFields(registry_, access_, solver_)
                           .RemoveItem(*list, static_cast<usize>(found.Value()));
        if (!removed) {
            return Result<bool>::Failure(removed.Error());
        }

        isChanged = true;
    }
}

Result<bool> IkSolverLinkEditor::ConnectGoal(Name goal, Name goalBone) noexcept {
    if (goal.IsNone()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    auto isUsed = UsesGoal(goal);
    if (!isUsed || isUsed.Value()) {
        return isUsed ? Result<bool>::Success(false) : Move(isUsed);
    }

    if (Has(IkSolverLinkKind::Goals)) {
        return AddItem(IkSolverLinkKind::Goals, goal);
    }

    SolverFields fields(registry_, access_, solver_);
    const IkSolverLink* target = Find(IkSolverLinkKind::Goal);
    for (const IkSolverLink& link : links_.fields) {
        if (link.kind != IkSolverLinkKind::Goal) {
            continue;
        }

        auto current = fields.Read(link.path);
        if (!current) {
            return Result<bool>::Failure(current.Error());
        }

        if (current.Value().IsNone()) {
            target = &link;
            break;
        }
    }

    if (target == nullptr) {
        return Result<bool>::Success(false);
    }

    auto connected = WriteName(target->path, goal);
    return connected && !target->followingBonePath.IsEmpty()
               ? Combine(connected.Value(), WriteName(target->followingBonePath, goalBone))
               : Move(connected);
}

Result<bool> IkSolverLinkEditor::DisconnectGoal(Name goal, Name goalBone) noexcept {
    auto changed = RemoveItem(IkSolverLinkKind::Goals, goal);
    SolverFields fields(registry_, access_, solver_);
    for (const IkSolverLink& link : links_.fields) {
        if (!changed) {
            return changed;
        }

        if (link.kind != IkSolverLinkKind::Goal || goal.IsNone()) {
            continue;
        }

        auto current = fields.Read(link.path);
        if (!current) {
            return Result<bool>::Failure(current.Error());
        }

        if (current.Value() != goal) {
            continue;
        }

        changed = Combine(changed.Value(), WriteName(link.path, Name{}));
        if (changed && !link.followingBonePath.IsEmpty()) {
            changed =
                Combine(changed.Value(), ReplaceName(link.followingBonePath, goalBone, Name{}));
        }
    }

    return changed;
}

Result<bool> IkSolverLinkEditor::RenameGoal(Name from, Name to) noexcept {
    if (from.IsNone()) {
        return Result<bool>::Success(false);
    }

    SolverFields fields(registry_, access_, solver_);
    auto changed = Result<bool>::Success(false);
    for (const IkSolverLink& link : links_.fields) {
        if (link.kind == IkSolverLinkKind::Goal) {
            changed = Combine(changed.Value(), ReplaceName(link.path, from, to));
        } else if (link.kind == IkSolverLinkKind::Goals) {
            auto item = FindItem(link.kind, from);
            if (!item) {
                return Result<bool>::Failure(item.Error());
            }

            if (item.Value() >= 0) {
                changed = Done(fields.WriteItem(link, static_cast<usize>(item.Value()), to));
            }
        }

        if (!changed) {
            return changed;
        }
    }

    return changed;
}

Result<bool> IkSolverLinkEditor::MoveGoal(Name goal, Name from, Name to) noexcept {
    SolverFields fields(registry_, access_, solver_);
    auto changed = Result<bool>::Success(false);
    for (const IkSolverLink& link : links_.fields) {
        if (link.kind != IkSolverLinkKind::Goal || goal.IsNone()) {
            continue;
        }

        auto current = fields.Read(link.path);
        if (!current) {
            return Result<bool>::Failure(current.Error());
        }

        if (current.Value() != goal) {
            continue;
        }

        const IkSolverLink* const end = Find(IkSolverLinkKind::EndBone);
        const StringView bonePath = !link.followingBonePath.IsEmpty() ? link.followingBonePath
                                    : end != nullptr                  ? end->path
                                                                      : StringView{};
        if (!bonePath.IsEmpty()) {
            changed = Combine(changed.Value(), ReplaceName(bonePath, from, to));
        }

        if (!changed) {
            return changed;
        }
    }

    return changed;
}

// path의 이름이 from일 때만 to로 바꾼다.
Result<bool> IkSolverLinkEditor::ReplaceName(StringView path, Name from, Name to) noexcept {
    auto current = SolverFields(registry_, access_, solver_).Read(path);
    if (!current) {
        return Result<bool>::Failure(current.Error());
    }

    return from.IsNone() || current.Value() != from ? Result<bool>::Success(false)
                                                    : WriteName(path, to);
}

Result<bool> IkSolverLinkEditor::SetBone(IkSolverLinkKind kind, Name bone) noexcept {
    const IkSolverLink* const link = Find(kind);
    return link == nullptr ? Result<bool>::Success(false) : WriteName(link->path, bone);
}

Result<bool> IkSolverLinkEditor::SetStartBone(Name bone) noexcept {
    return SetBone(IkSolverLinkKind::StartBone, bone);
}

Result<bool> IkSolverLinkEditor::SetEndBone(Name bone) noexcept {
    return SetBone(IkSolverLinkKind::EndBone, bone);
}

Result<bool> IkSolverLinkEditor::AddBone(Name bone) noexcept {
    return AddItem(IkSolverLinkKind::Bones, bone);
}

Result<bool> IkSolverLinkEditor::RemoveBone(Name bone) noexcept {
    return RemoveItem(IkSolverLinkKind::Bones, bone);
}

Result<void> IkSolverLinkEditor::MarkAffectedBones(const IkHierarchy& hierarchy,
                                                   Span<const IkRigGoal> goals,
                                                   Array<bool>& out) const noexcept {
    out.Clear();
    if (auto sized = out.TryResize(hierarchy.BoneCount()); !sized) {
        return sized;
    }

    auto startBone = StartBone();
    if (!startBone) {
        return Result<void>::Failure(startBone.Error());
    }

    const bool hasStart = Has(IkSolverLinkKind::StartBone);
    const int32 start = hierarchy.FindBone(startBone.Value());
    if (hasStart && start < 0) {
        return Result<void>::Success();
    }

    if (hasStart && links_.reach == IkSolverReach::BelowStart) {
        MarkBelow(hierarchy, static_cast<uint32>(start), out);
        return Result<void>::Success();
    }

    for (const IkRigGoal& goal : goals) {
        auto isUsed = UsesGoal(goal.name);
        if (!isUsed) {
            return Result<void>::Failure(isUsed.Error());
        }

        const int32 bone = hierarchy.FindBone(goal.bone);
        if (!isUsed.Value() || bone < 0) {
            continue;
        }

        if (!hasStart) {
            MarkBelow(hierarchy, static_cast<uint32>(bone), out);
        } else if (hierarchy.IsAncestorOrSelf(static_cast<uint32>(start),
                                              static_cast<uint32>(bone))) {
            for (int32 walk = bone; walk >= start;
                 walk = hierarchy.ParentIndex(static_cast<uint32>(walk))) {
                out[static_cast<usize>(walk)] = true;
            }
        }
    }

    return Result<void>::Success();
}

void IkSolverLinkEditor::MarkBelow(const IkHierarchy& hierarchy, uint32 bone,
                                   Array<bool>& out) noexcept {
    out[bone] = true;
    for (const uint32 below : hierarchy.Descendants(bone)) {
        out[below] = true;
    }
}

Result<void> CheckIkSolverLinks(ObjectRegistry& registry, const ObjectAccessContext& access,
                                ObjectHandle solver, StringView* field) noexcept {
    auto read = ReadLinks(registry, access, solver);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    SolverFields fields(registry, access, solver);
    const Span<const IkSolverLink> links = read.Value().fields;
    for (usize index = 0; index < links.Size(); ++index) {
        const IkSolverLink& link = links[index];
        bool isValid = true;
        for (usize other = 0; other < index; ++other) {
            isValid =
                isValid && (link.kind == IkSolverLinkKind::Goal || links[other].kind != link.kind);
        }

        if (IsList(link.kind)) {
            // 줄의 칸은 줄이 있어야 읽을 수 있으므로 하나를 넣었다가 뺀다.
            auto count = fields.Count(link.path);
            isValid = isValid && count && fields.AddItem(link, Name{}) &&
                      fields.RemoveItem(link, count.Value());
        } else {
            isValid = isValid && fields.Read(link.path) &&
                      (link.followingBonePath.IsEmpty() || fields.Read(link.followingBonePath));
        }

        if (!isValid) {
            if (field != nullptr) {
                *field = link.path;
            }

            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
