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

// 이름 path의 묶음을 root 안에 바깥부터 만든다. 이름이 없으면 root다. root가 IndexNone이면 맨
// 위다.
Result<usize> AddNamedGroup(StringView path, usize root,
                            Array<MaterialInstanceGroup>& groups) noexcept {
    StringBuilder<GroupTagBytes> tag(groups.GetAllocator());
    if (root != IndexNone) {
        if (auto started = tag.TryAppend(groups[root].tag.View()); !started) {
            return Result<usize>::Failure(started.Error());
        }
    }

    usize parent = root;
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
Result<usize> AddDefaultGroup(MaterialParameterDefaultGroup defaultGroup, usize root,
                              Array<MaterialInstanceGroup>& groups) noexcept {
    StringBuilder<GroupTagBytes> tag(groups.GetAllocator());
    if (auto named = tag.TryAppendFormat("{}%Default{}",
                                         root == IndexNone ? StringView() : groups[root].tag.View(),
                                         static_cast<uint32>(defaultGroup));
        !named) {
        return Result<usize>::Failure(named.Error());
    }

    return FindOrAddGroup(tag.View(), {}, defaultGroup, root, groups);
}

// index 줄을 root 안의 제 묶음에 넣는다.
Result<void> AddRow(const MaterialInstanceRow& row, usize index, usize root,
                    Array<MaterialInstanceGroup>& groups) noexcept {
    auto group = AddNamedGroup(row.parameter.group.View(), root, groups);
    if (group && group.Value() == root) {
        group = AddDefaultGroup(DefaultGroupOf(row.parameter.type), root, groups);
    }

    return group ? groups[group.Value()].rows.TryPushBack(index)
                 : Result<void>::Failure(group.Error());
}

bool HasValueCell(const MaterialInstanceRow& row) noexcept {
    return row.kind == MaterialInstanceRowKind::Parameter && row.cell != MaterialInstanceCell::None;
}

bool IsLayerRow(const MaterialInstanceRow& row) noexcept {
    const material::ParameterScopeKind kind = row.parameter.key.scope.kind;
    return kind == material::ParameterScopeKind::Layer ||
           kind == material::ParameterScopeKind::LayerBlend;
}

} // namespace

Result<void> BuildMaterialInstanceGroups(Span<const MaterialInstanceRow> rows,
                                         Array<MaterialInstanceGroup>& out) noexcept {
    out.Clear();
    for (usize index = 0; index < rows.Size(); ++index) {
        if (!HasValueCell(rows[index]) || IsLayerRow(rows[index])) {
            continue;
        }

        if (auto added = AddRow(rows[index], index, IndexNone, out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<usize> AddMaterialLayerGroups(Span<const MaterialInstanceRow> rows,
                                     const MaterialLayerScope& scope,
                                     Array<MaterialInstanceGroup>& out) noexcept {
    usize root = IndexNone;
    for (usize index = 0; index < rows.Size(); ++index) {
        const material::ParameterScope& at = rows[index].parameter.key.scope;
        if (!HasValueCell(rows[index]) || at.kind != scope.kind || at.layer != scope.layerId) {
            continue;
        }

        if (root == IndexNone) {
            StringBuilder<GroupTagBytes> tag(out.GetAllocator());
            if (auto named =
                    tag.TryAppendFormat("{}.{}", scope.layerId, static_cast<uint32>(scope.kind));
                !named) {
                return Result<usize>::Failure(named.Error());
            }

            auto added = FindOrAddGroup(tag.View(), {}, MaterialParameterDefaultGroup::Scalar,
                                        IndexNone, out);
            if (!added) {
                return added;
            }

            root = added.Value();
            out[root].slot = scope.kind;
        }

        if (auto added = AddRow(rows[index], index, root, out); !added) {
            return Result<usize>::Failure(added.Error());
        }
    }

    return Result<usize>::Success(root);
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
