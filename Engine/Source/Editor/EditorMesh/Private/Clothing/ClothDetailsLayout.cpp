#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ClothDetailsLayout.h"

#include "ClothingState.h"

#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Mesh/SkeletalMesh/Clothing/ClothConfig.generated.h>
#include <Mesh/SkeletalMesh/Clothing/ClothSharedConfig.generated.h>
#include <Object/EditorDisplayText.h>

namespace rocks::editor {

namespace {

constexpr StringView ClothPhysicsCategory = "Clothing";
constexpr StringView ClothPhysicsPath = "physicsAsset";

StringView ToolNameOf(const FieldSchema& field) noexcept {
    const Span<const char> name = EffectiveToolName(field);
    return StringView(name.Data(), name.Size());
}

// 자기 행이 있는 필드인지다(인라인 토글은 짝 필드 행의 체크 상자다).
bool HasClothRow(const FieldSchema& field) noexcept {
    return field.kind != FieldKind::Event && field.editor != nullptr &&
           field.editor->exposure != EditExposure::None &&
           !HasFlag(field.editor->flags, FieldEditFlags::InlineToggle);
}

const FieldSchema* FindClothField(const TypeSchema& schema, Guid id) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (field.id == id) {
            return &field;
        }
    }

    return nullptr;
}

} // namespace

ClothDetailsLayout::ClothDetailsLayout(Allocator& allocator,
                                       SharedPtr<ClothingState> state) noexcept
    : allocator_(allocator), state_(Move(state)), categories_(allocator),
      shownCloth_(ClothingState::None) {
}

Result<void> ClothDetailsLayout::Customize(InspectorLayoutBuilder& layout) noexcept {
    refresh_ = layout.RefreshRequest();
    shownCloth_ = state_->ClothIndex();
    categories_.Clear();
    for (const FieldSchema& field : layout.BaseType().Schema().fields) {
        if (auto hidden = layout.HideField(ToolNameOf(field)); !hidden) {
            return hidden;
        }
    }

    if (state_->SelectedCloth() == nullptr) {
        return Result<void>::Success();
    }

    auto added = UseCategory(layout, ClothPhysicsCategory);
    if (added) {
        added = AddRow(layout, ClothPhysicsCategory, ClothPhysicsPath);
    }

    if (added) {
        added = AddMembers(layout, "config", GeneratedType<ClothConfig>::Schema());
    }

    if (added) {
        added = AddMembers(layout, "sharedConfig", GeneratedType<ClothSharedConfig>::Schema());
    }

    if (!added) {
        return added;
    }

    return layout.SortCategories(categories_.View());
}

Result<void> ClothDetailsLayout::AddMembers(InspectorLayoutBuilder& layout, StringView member,
                                            const TypeSchema& schema) noexcept {
    // 필드 표는 ID 순이다. 선언 순서는 편집 블록에 있다.
    if (schema.editor == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const Guid id : schema.editor->fieldOrder) {
        const FieldSchema* field = FindClothField(schema, id);
        if (field == nullptr || !HasClothRow(*field)) {
            continue;
        }

        const StringView category = FieldCategorySource(*field);
        StringBuilder<> path(allocator_);
        auto added = path.TryAppendFormat("{}.{}", member, ToolNameOf(*field));
        if (added) {
            added = UseCategory(layout, category);
        }

        if (added) {
            added = AddRow(layout, category, path.View());
        }

        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ClothDetailsLayout::UseCategory(InspectorLayoutBuilder& layout,
                                             StringView category) noexcept {
    for (const StringView known : categories_) {
        if (known == category) {
            return Result<void>::Success();
        }
    }

    auto name = CategoryText(category);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    if (auto added = categories_.TryPushBack(category); !added) {
        return added;
    }

    return layout.EditCategory(category, InspectorCategoryPriority::Default, Move(name.Value()));
}

Result<void> ClothDetailsLayout::AddRow(InspectorLayoutBuilder& layout, StringView category,
                                        StringView path) noexcept {
    StringBuilder<> field(allocator_);
    if (auto written = field.TryAppendFormat("clothing[{}].{}", state_->ClothIndex(), path);
        !written) {
        return written;
    }

    // 태그에는 천 번호가 없다. 다른 천을 골라도 펼침과 스크롤이 남는다.
    InspectorCustomRow row;
    row.tag = path;
    row.field = field.View();
    return layout.AddCustomRow(category, Move(row));
}

void ClothDetailsLayout::Sync() noexcept {
    if (state_->ClothIndex() != shownCloth_) {
        refresh_.Request();
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
