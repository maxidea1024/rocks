#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialInstanceGroups.h"

#include "../Parameters/MaterialParameterList.h"
#include "MaterialInstanceRow.h"

#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <NodeGraph/GraphNameOrder.h>

namespace rocks::editor {

namespace {

constexpr StringView GroupSeparator = "|";
constexpr usize GroupTagBytes = 128;

// tag의 묶음을 찾거나 만든다.
Result<usize> FindOrAddGroup(StringView tag, StringView name,
                             MaterialParameterDefaultGroup defaultGroup, usize parent,
                             Array<MaterialInstanceGroup>& groups) noexcept {
    for (usize index = 0; index < groups.Size(); ++index) {
        if (nodegraph::CompareNameText(groups[index].tag.View(), tag) == 0) {
            return Result<usize>::Success(index);
        }
    }

    MaterialInstanceGroup group(groups.GetAllocator());
    group.defaultGroup = defaultGroup;
    group.parent = parent;
    Result<void> made = group.tag.TryAssign(tag);
    if (made) {
        made = group.name.TryAssign(name);
    }

    if (made) {
        made = groups.TryPushBack(Move(group));
    }

    return made ? Result<usize>::Success(groups.Size() - 1) : Result<usize>::Failure(made.Error());
}

// 이름 path의 묶음을 바깥부터 만든다. 이름이 없으면 IndexNone이다.
Result<usize> AddNamedGroup(StringView path, Array<MaterialInstanceGroup>& groups) noexcept {
    StringBuilder<GroupTagBytes> tag(groups.GetAllocator());
    usize parent = IndexNone;
    while (!path.IsEmpty()) {
        const Optional<usize> separator = path.Find(GroupSeparator);
        const StringView part = path.SliceBytes(0, separator.ValueOr(path.ByteCount())).TrimAscii();
        path =
            separator
                ? path.SliceBytes(separator.Value() + GroupSeparator.ByteCount(),
                                  path.ByteCount() - separator.Value() - GroupSeparator.ByteCount())
                : StringView();
        if (part.IsEmpty()) {
            continue;
        }

        Result<void> named =
            parent == IndexNone ? Result<void>::Success() : tag.TryAppend(GroupSeparator);
        if (named) {
            named = AppendEscapedMaterialName(tag, part);
        }

        if (!named) {
            return Result<usize>::Failure(named.Error());
        }

        auto added =
            FindOrAddGroup(tag.View(), part, MaterialParameterDefaultGroup::Scalar, parent, groups);
        if (!added) {
            return added;
        }

        parent = added.Value();
    }

    return Result<usize>::Success(parent);
}

// 종류로 나눈 묶음이다. 이름 붙은 묶음의 tag에는 '%' 뒤에 늘 16진수 두 글자가 온다.
Result<usize> AddDefaultGroup(MaterialParameterDefaultGroup defaultGroup,
                              Array<MaterialInstanceGroup>& groups) noexcept {
    StringBuilder<GroupTagBytes> tag(groups.GetAllocator());
    if (auto named = tag.TryAppendFormat("%Default{}", static_cast<uint32>(defaultGroup)); !named) {
        return Result<usize>::Failure(named.Error());
    }

    return FindOrAddGroup(tag.View(), {}, defaultGroup, IndexNone, groups);
}

} // namespace

Result<void> BuildMaterialInstanceGroups(Span<const MaterialInstanceRow> rows,
                                         Array<MaterialInstanceGroup>& out) noexcept {
    out.Clear();
    for (usize index = 0; index < rows.Size(); ++index) {
        const MaterialInstanceRow& row = rows[index];
        if (row.kind != MaterialInstanceRowKind::Parameter ||
            row.cell == MaterialInstanceCell::None) {
            continue;
        }

        auto group = AddNamedGroup(row.parameter.group.View(), out);
        if (group && group.Value() == IndexNone) {
            group = AddDefaultGroup(DefaultGroupOf(row.parameter.type), out);
        }

        if (!group) {
            return Result<void>::Failure(group.Error());
        }

        if (auto added = out[group.Value()].rows.TryPushBack(index); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> CollectMaterialInstanceGroupRows(Span<const MaterialInstanceGroup> groups, usize group,
                                              Array<usize>& out) noexcept {
    for (usize index = group; index < groups.Size(); ++index) {
        // 바깥 묶음이 늘 앞이라 거슬러 오르면 끝난다.
        usize outer = index;
        while (outer != group && outer != IndexNone) {
            outer = groups[outer].parent;
        }

        if (outer != group) {
            continue;
        }

        if (auto added = out.TryAppend(groups[index].rows.View()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
