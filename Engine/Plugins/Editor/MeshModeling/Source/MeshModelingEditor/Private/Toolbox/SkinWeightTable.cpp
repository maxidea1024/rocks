#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkinWeightTable.h"

#include "../MeshModelingEditorLog.h"
#include "SkinWeightTableRow.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <MeshModelingTools/Tools/EditSkinWeightsActions.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/ListView.h>

namespace rocks::editor {

namespace skin_weight_table_file {

constexpr TextLiteral BoneText = Loc("MeshTools.EditSkinWeights.Table.Bone", "Bone");
constexpr TextLiteral WeightText =
    Loc("MeshTools.EditSkinWeights.Table.Weight", "Weight (Average)");
constexpr TextLiteral PruneText = Loc("MeshTools.EditSkinWeights.Table.Prune", "Prune");
constexpr float PruneWidth = 60.0f;

} // namespace skin_weight_table_file

using namespace skin_weight_table_file;

SkinWeightTable::SkinWeightTable(Allocator& allocator, const SkinWeightPanelLink& link) noexcept
    : Element(allocator), allocator_(allocator), link_(link), averages_(allocator) {
}

SkinWeightTable::~SkinWeightTable() noexcept {
    // 목록은 이 객체를 원본으로 쓴다. 다른 곳이 목록을 쥐고 있어도 줄을 더 묻지 않게 한다.
    if (list_) {
        list_->ReleaseAllRows();
        (void)RemoveChild(*list_);
        list_.Reset();
    }
}

Result<void> SkinWeightTable::Initialize(const InspectorRowUi& rowUi) noexcept {
    if (header_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    rowUi_ = rowUi;
    SetVisibility(ui::Visibility::Collapsed);
    auto built = BuildHeader();
    if (built) {
        built = BuildList();
    }

    if (built) {
        Follow();
    }

    return built;
}

Result<void> SkinWeightTable::BuildHeader() noexcept {
    auto header = SharedPtr<ui::HeaderRow>::TryMake(allocator_, allocator_, rowUi_.shaper);
    if (!header) {
        return Result<void>::Failure(header.Error());
    }

    header_ = Move(header.Value());
    auto built = header_->Initialize(rowUi_.fontSize);
    const auto add = [&](StringView id, TextLiteral label, ui::HeaderColumnSizing sizing,
                         float width) noexcept {
        if (built) {
            const auto added = header_->AddColumn({.id = id,
                                                   .label = Text(label),
                                                   .sizing = sizing,
                                                   .width = width,
                                                   .align = ui::StackAlignment::Center,
                                                   .sortable = false,
                                                   .hideable = false});
            built = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
        }
    };
    // 열의 차례는 BoneColumn부터의 번호다.
    add("Bone", BoneText, ui::HeaderColumnSizing::Fill, 1.0f);
    add("Weight", WeightText, ui::HeaderColumnSizing::Fill, 1.0f);
    add("Prune", PruneText, ui::HeaderColumnSizing::Fixed, PruneWidth);
    header_->SetOnColumnsChanged(Delegate<void()>::CreateLambda([this]() noexcept {
        ForEachRow([](SkinWeightTableRow& row) noexcept { row.InvalidateArrangement(); });
    }));
    return built ? TryAddChild(header_) : Move(built);
}

Result<void> SkinWeightTable::BuildList() noexcept {
    auto list = SharedPtr<ui::ListView>::TryMake(allocator_, allocator_,
                                                 static_cast<ui::TableRowSource&>(*this));
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    list_ = Move(list.Value());
    list_->SetShowScrollbar(false);
    list_->SetPointerScrolling(false);
    list_->SetSelectionMode(ui::ListSelectionMode::Single);
    list_->SetOnSelectionChanged(
        Delegate<void(ui::SelectionCause)>::CreateLambda([this](ui::SelectionCause cause) noexcept {
            if (cause != ui::SelectionCause::Direct) {
                OnPicked();
            }
        }));
    auto built = list_->SetRowHeight(RowHeight);
    return built ? TryAddChild(list_) : Move(built);
}

void SkinWeightTable::Follow() noexcept {
    const EditSkinWeightsActions* const actions = link_.Actions();
    const bool isShown = actions != nullptr && actions->HasSelection();
    SetVisibility(isShown ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    if (!isShown || actions->Revision() == revision_) {
        return;
    }

    bool bonesChanged = false;
    if (auto read = ReadAverages(*actions, bonesChanged); !read) {
        Log::Warning(LogMeshModelingEditor, "The weights of the bones could not be shown: {Error}",
                     ErrorCodeName(read.Error()));
        return;
    }

    revision_ = actions->Revision();
    if (bonesChanged) {
        list_->RefreshItems();
        InvalidateLayout();
    }

    ShowWeights();
}

Result<void> SkinWeightTable::ReadAverages(const EditSkinWeightsActions& actions,
                                           bool& bonesChanged) noexcept {
    Array<EditSkinWeightsBoneAverage> read(allocator_);
    if (auto done = actions.ReadBoneAverages(read); !done) {
        return done;
    }

    bonesChanged = read.Size() != averages_.Size();
    for (usize index = 0; !bonesChanged && index < read.Size(); ++index) {
        bonesChanged = read[index].bone != averages_[index].bone;
    }

    averages_ = Move(read);
    return Result<void>::Success();
}

void SkinWeightTable::ShowWeights() noexcept {
    ForEachRow([this](SkinWeightTableRow& row) noexcept {
        for (const EditSkinWeightsBoneAverage& average : averages_) {
            if (average.bone == row.Bone()) {
                row.ShowWeight(average.weight);
            }
        }
    });
}

void SkinWeightTable::OnPicked() noexcept {
    const Span<const uint64> picked = list_->SelectedKeys();
    EditSkinWeightsActions* const actions = link_.Actions();
    if (!picked.IsEmpty() && actions != nullptr) {
        actions->SelectBone(static_cast<uint32>(picked[0] - 1));
    }
}

template <class Work>
void SkinWeightTable::ForEachRow(const Work& work) const noexcept {
    for (usize index = 0; list_ && index < list_->RowCount(); ++index) {
        if (auto* const row = ui::ElementCast<SkinWeightTableRow>(list_->ChildAt(index));
            row != nullptr) {
            work(*row);
        }
    }
}

SkinWeightTableRow* SkinWeightTable::RowOf(uint32 bone) const noexcept {
    SkinWeightTableRow* found = nullptr;
    ForEachRow([&](SkinWeightTableRow& row) noexcept {
        if (row.Bone() == bone) {
            found = &row;
        }
    });
    return found;
}

uint32 SkinWeightTable::RootCount() const noexcept {
    return static_cast<uint32>(averages_.Size());
}

uint64 SkinWeightTable::RootKey(uint32 index) const noexcept {
    return static_cast<uint64>(averages_[index].bone) + 1;
}

Result<SharedPtr<ui::Element>> SkinWeightTable::CreateRow(Allocator& allocator) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto row = SharedPtr<SkinWeightTableRow>::TryMake(allocator, allocator, link_, header_);
    if (!row) {
        return Made::Failure(row.Error());
    }

    auto ready = row.Value()->Initialize(rowUi_);
    return ready ? Made::Success(SharedPtr<ui::Element>(Move(row.Value())))
                 : Made::Failure(ready.Error());
}

Result<void> SkinWeightTable::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    auto& shown = static_cast<SkinWeightTableRow&>(row);
    auto bound = shown.Bind(static_cast<uint32>(item.key - 1));
    if (bound && item.listIndex < averages_.Size()) {
        shown.ShowWeight(averages_[item.listIndex].weight);
    }

    return bound;
}

Vec2 SkinWeightTable::ComputeDesiredSize(float scale) const noexcept {
    (void)scale;
    const Vec2 header = header_ ? header_->GetDesiredSize() : Vec2{};
    return {header.x, header.y + ListHeight()};
}

Result<void> SkinWeightTable::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    const float headerHeight = header_->GetDesiredSize().y;
    auto arranged = header_->ArrangeIfNeeded(
        geometry.MakeChild({geometry.size.x, headerHeight}, {1, 0, 0, 1, 0, 0}, {}, {}));
    if (arranged) {
        arranged = list_->ArrangeIfNeeded(geometry.MakeChild(
            {geometry.size.x, ListHeight()}, {1, 0, 0, 1, 0, headerHeight}, {}, {}));
    }

    return arranged;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
