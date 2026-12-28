#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialTextureList.h"

#include "../EditorMaterialLog.h"
#include "../Parameters/MaterialTableRow.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Lists/TableRowSource.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral TextureListTitleText = Loc("MaterialEditor.Overview.Textures", "Textures");
constexpr TextLiteral TextureListNameText = Loc("MaterialEditor.Overview.Name", "Name");
constexpr TextLiteral TextureListCountText =
    Loc("MaterialEditor.Overview.ReferenceCount", "Reference Count",
        {.note = "How many nodes of the material read the texture"});
constexpr TextLiteral TextureListCountValueText =
    Loc("MaterialEditor.Overview.ReferenceCountValue", "{Count, number}");

constexpr usize TextureListNameColumn = 0;
constexpr usize TextureListCountColumn = 1;

// 제목 둘레의 여백이다(UE 3, 4).
constexpr Vec2 TextureListTitlePadding{6.0f, 4.0f};
// 호스트가 자리를 정하지 않을 때의 크기다.
constexpr Vec2 TextureListDesiredSize{240.0f, 160.0f};

} // namespace

// 목록 키는 줄의 번호 + 1이다. 줄이 바뀌면 목록을 새로 채운다.
class MaterialTextureList::Rows final : public ui::TableRowSource {
public:
    Rows(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
         SharedPtr<ui::HeaderRow> header) noexcept
        : uses(allocator), shaper_(Move(shaper)), header_(Move(header)) {
    }

    uint32 RootCount() const noexcept override {
        return static_cast<uint32>(uses.Size());
    }

    uint64 RootKey(uint32 index) const noexcept override {
        return static_cast<uint64>(index) + 1;
    }

    Optional<uint32> FindRootIndex(uint64 key) const noexcept override {
        return key != 0 && key <= uses.Size() ? Optional<uint32>(static_cast<uint32>(key - 1))
                                              : Optional<uint32>();
    }

    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override {
        auto row = SharedPtr<MaterialTableRow>::TryMake(allocator, allocator, header_);
        if (!row) {
            return Result<SharedPtr<ui::Element>>::Failure(row.Error());
        }

        for (usize column = 0; column < header_->ColumnCount(); ++column) {
            auto label = SharedPtr<ui::TextLabel>::TryMake(allocator, allocator);
            if (!label) {
                return Result<SharedPtr<ui::Element>>::Failure(label.Error());
            }

            Result<void> added =
                ui::EnableEllipsis(*label.Value(), allocator, shaper_, ui::NormalFontSize);
            if (added) {
                added = row.Value()->AddCell(label.Value());
            }

            if (!added) {
                return Result<SharedPtr<ui::Element>>::Failure(added.Error());
            }
        }

        return Result<SharedPtr<ui::Element>>::Success(row.Value());
    }

    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override {
        const Optional<uint32> index = FindRootIndex(item.key);
        if (!index) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        const MaterialTextureUse& use = uses[*index];
        Result<void> bound = Bind(row, TextureListNameColumn, Text::FromValue(use.name.View()));
        return bound ? Bind(row, TextureListCountColumn,
                            Text::Format(Text(TextureListCountValueText),
                                         {{"Count", static_cast<uint64>(use.count)}}))
                     : Move(bound);
    }

    Array<MaterialTextureUse> uses;

private:
    Result<void> Bind(ui::Element& row, usize column, const Text& text) noexcept {
        auto* label = ui::ElementCast<ui::TextLabel>(row.ChildAt(column));
        return label != nullptr ? ui::BindPlainLabel(*label, shaper_, text, ui::NormalFontSize)
                                : Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::HeaderRow> header_;
};

MaterialTextureList::MaterialTextureList(Allocator& allocator,
                                         SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)) {
}

MaterialTextureList::~MaterialTextureList() noexcept = default;

Result<void> MaterialTextureList::Initialize() noexcept {
    if (list_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto title =
        ui::MakePlainLabel(allocator_, shaper_, Text(TextureListTitleText), ui::NormalFontSize);
    auto header = SharedPtr<ui::HeaderRow>::TryMake(allocator_, allocator_, shaper_);
    if (!title || !header) {
        return Result<void>::Failure(!title ? title.Error() : header.Error());
    }

    if (auto ready = header.Value()->Initialize(ui::NormalFontSize); !ready) {
        return ready;
    }

    auto name = header.Value()->AddColumn(
        {.id = "Name", .label = Text(TextureListNameText), .sortable = false, .hideable = false});
    auto count = header.Value()->AddColumn({.id = "ReferenceCount",
                                            .label = Text(TextureListCountText),
                                            .sortable = false,
                                            .hideable = false});
    if (!name || !count) {
        return Result<void>::Failure(!name ? name.Error() : count.Error());
    }

    auto rows = SharedPtr<Rows>::TryMake(allocator_, allocator_, shaper_, header.Value());
    if (!rows) {
        return Result<void>::Failure(rows.Error());
    }

    // 목록이 행을 다 돌려줄 때까지 줄을 붙잡는다.
    auto list = SharedPtr<ui::ListView>::TryMake(
        allocator_, allocator_, SharedRef<ui::TableRowSource>(rows.Value().ToSharedRef()));
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    list.Value()->SetSelectionMode(ui::ListSelectionMode::Single);
    list.Value()->SetHeaderRow(header.Value());
    list.Value()->SetOnItemClicked(
        Delegate<void(uint64)>::CreateLambda([this](uint64 key) noexcept {
            if (const MaterialTextureUse* use = FindUse(key); use != nullptr) {
                onClicked_.ExecuteIfBound(*use);
            }
        }));
    LinkMaterialTableColumns(*header.Value(), *list.Value());
    Result<void> ready = list.Value()->SetRowHeight(MaterialTableRowHeight);
    if (ready) {
        ready = TryAddChild(title.Value());
    }

    if (ready) {
        ready = TryAddChild(header.Value());
    }

    if (ready) {
        ready = TryAddChild(list.Value());
    }

    if (!ready) {
        return ready;
    }

    rows_ = Move(rows.Value());
    title_ = Move(title.Value());
    header_ = Move(header.Value());
    list_ = Move(list.Value());
    return Result<void>::Success();
}

const MaterialTextureUse* MaterialTextureList::FindUse(uint64 key) const noexcept {
    const Optional<uint32> index = rows_ ? rows_->FindRootIndex(key) : Optional<uint32>();
    return index ? &rows_->uses[*index] : nullptr;
}

void MaterialTextureList::SetUses(Array<MaterialTextureUse>&& uses) noexcept {
    if (!list_) {
        return;
    }

    const Optional<uint64> key = list_->SelectedKey();
    const MaterialTextureUse* selected = key ? FindUse(*key) : nullptr;
    const Optional<Guid> chosen =
        selected != nullptr ? Optional<Guid>(selected->key) : Optional<Guid>();
    rows_->uses = Move(uses);
    list_->ClearSelection();
    list_->Refresh();
    for (uint32 index = 0; chosen && index < rows_->RootCount(); ++index) {
        if (rows_->uses[index].key == *chosen) {
            if (auto kept = list_->SetItemSelection(rows_->RootKey(index), true); !kept) {
                Log::Warning(LogEditorMaterial,
                             "The selected texture could not be selected again ({Error})",
                             ErrorCodeName(kept.Error()));
            }

            break;
        }
    }
}

Span<const MaterialTextureUse> MaterialTextureList::Uses() const noexcept {
    return rows_ ? static_cast<const Rows&>(*rows_).uses.View() : Span<const MaterialTextureUse>();
}

SharedPtr<ui::Element> MaterialTextureList::FocusDelegate() const noexcept {
    return SharedPtr<ui::Element>(list_);
}

Vec2 MaterialTextureList::ComputeDesiredSize(float) const noexcept {
    return TextureListDesiredSize;
}

Result<void> MaterialTextureList::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!list_) {
        return Result<void>::Success();
    }

    const float width = geometry.size.x;
    const float titleHeight = title_->GetDesiredSize().y;
    const float headerHeight = header_->GetDesiredSize().y;
    const float headerTop = titleHeight + TextureListTitlePadding.y * 2.0f;
    const float listTop = headerTop + headerHeight;
    Result<void> placed = title_->ArrangeIfNeeded(geometry.MakeChild(
        {math::Max(width - TextureListTitlePadding.x * 2.0f, 0.0f), titleHeight},
        {1, 0, 0, 1, TextureListTitlePadding.x, TextureListTitlePadding.y}, {}, {}));
    if (placed) {
        placed = header_->ArrangeIfNeeded(
            geometry.MakeChild({width, headerHeight}, {1, 0, 0, 1, 0, headerTop}, {}, {}));
    }

    return placed ? list_->ArrangeIfNeeded(
                        geometry.MakeChild({width, math::Max(geometry.size.y - listTop, 0.0f)},
                                           {1, 0, 0, 1, 0, listTop}, {}, {}))
                  : Move(placed);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
