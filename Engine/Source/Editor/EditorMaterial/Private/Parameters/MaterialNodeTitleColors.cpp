#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialNodeTitleColors.h"

#include "MaterialParameterList.h"

#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <NodeGraph/GraphReadView.h>

namespace rocks::editor {

namespace {

// UE FColor::Cyan이다(바이트 색을 선형으로 옮긴 값 — 0과 255는 그대로다).
constexpr LinearColor DuplicateParameterTitleColor{0.0f, 1.0f, 1.0f, 1.0f};

} // namespace

Result<bool>
MaterialNodeTitleColors::Update(const nodegraph::GraphReadView& view,
                                const material::MaterialNodeCatalog& catalog) noexcept {
    Array<MaterialParameterEntry> entries(allocator_);
    if (auto listed = CollectMaterialParameters(allocator_, view, catalog, entries); !listed) {
        return Result<bool>::Failure(listed.Error());
    }

    HashMap<Guid, LinearColor> next(allocator_);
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
