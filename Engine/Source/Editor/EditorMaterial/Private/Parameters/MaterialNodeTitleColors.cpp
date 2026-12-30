#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialNodeTitleColors.h"

#include "../GraphTools/MaterialReroutes.h"
#include "MaterialParameterList.h"

#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <MaterialSchema/MaterialReroute.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks::editor {

namespace {

// UE FColor::Cyan이다(바이트 색을 선형으로 옮긴 값 — 0과 255는 그대로다).
constexpr LinearColor DuplicateParameterTitleColor{0.0f, 1.0f, 1.0f, 1.0f};

// 선언을 잃은 사용 노드의 색이다.
constexpr LinearColor LostRerouteTitleColor{0.0f, 0.0f, 0.0f, 1.0f};

// 선언과 사용 노드의 색을 colors에 더한다.
Result<void> AddRerouteColors(Allocator& allocator, const nodegraph::GraphReadView& view,
                              HashMap<Guid, LinearColor>& colors) noexcept {
    Array<material::MaterialRerouteDeclaration> declarations(allocator);
    if (auto read = material::CollectMaterialReroutes(view, allocator, declarations); !read) {
        return read;
    }

    HashMap<Guid, LinearColor> declared(allocator);
    for (const material::MaterialRerouteDeclaration& declaration : declarations) {
        auto kept = declared.InsertOrAssign(declaration.node, declaration.color);
        if (kept) {
            kept = colors.InsertOrAssign(declaration.node, declaration.color);
        }

        if (!kept) {
            return Result<void>::Failure(kept.Error());
        }
    }

    const auto usage = view.Registry().Names().TryFind(material::MaterialRerouteUsageNodeTypeName);
    if (!usage || usage.Value().IsNone()) {
        return Result<void>::Success();
    }

    for (const nodegraph::Graph& graph : view.Document().graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (!(node.type == usage.Value())) {
                continue;
            }

            const auto target = ReadRerouteDeclaration(node, allocator);
            if (!target && target.Error() == ErrorCode::OutOfMemory) {
                return Result<void>::Failure(target.Error());
            }

            const LinearColor* color = target ? declared.Find(target.Value()) : nullptr;
            if (auto kept = colors.InsertOrAssign(
                    node.id, color != nullptr ? LinearColor(*color) : LostRerouteTitleColor);
                !kept) {
                return Result<void>::Failure(kept.Error());
            }
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<bool>
MaterialNodeTitleColors::Update(const nodegraph::GraphReadView& view,
                                const material::MaterialNodeCatalog& catalog) noexcept {
    Array<MaterialParameterEntry> entries(allocator_);
    if (auto listed = CollectMaterialParameters(allocator_, view, catalog, entries); !listed) {
        return Result<bool>::Failure(listed.Error());
    }

    HashMap<Guid, LinearColor> next(allocator_);
    if (auto added = AddRerouteColors(allocator_, view, next); !added) {
        return Result<bool>::Failure(added.Error());
    }

    for (usize index = 0; index < entries.Size(); ++index) {
        const MaterialParameterEntry& entry = entries[index];
        bool isDuplicate = false;
        for (usize other = 0; other < entries.Size() && !isDuplicate; ++other) {
            isDuplicate = other != index && entries[other].type == entry.type &&
                          SameMaterialParameterName(entries[other].name.View(), entry.name.View());
        }

        if (!isDuplicate) {
            continue;
        }

        if (auto kept = next.InsertOrAssign(entry.place.node, DuplicateParameterTitleColor);
            !kept) {
            return Result<bool>::Failure(kept.Error());
        }
    }

    bool isChanged = next.Count() != colors_.Count();
    next.ForEach([&](const Guid& node, const LinearColor& color) noexcept {
        const LinearColor* before = colors_.Find(node);
        isChanged = isChanged || before == nullptr || !(*before == color);
    });
    colors_ = Move(next);
    return Result<bool>::Success(isChanged);
}

Optional<LinearColor> MaterialNodeTitleColors::Find(const Guid& node) const noexcept {
    const LinearColor* color = colors_.Find(node);
    return color != nullptr ? Optional<LinearColor>(*color) : Optional<LinearColor>();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
