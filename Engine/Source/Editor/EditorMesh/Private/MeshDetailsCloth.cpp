#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshDetailsLayout.h"

#include "Clothing/ClothNotice.h"
#include "EditorMeshLog.h"
#include "MeshFileImport.h"

#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <MeshTools/Clothing/ClothingEditing.h>
#include <ToolElements/PropertyGrid/PropertyGridConstants.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Object/ObjectRegistry.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Layout/UniformGrid.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// 스킨 메시 Details의 천이다(Docs/Design/MeshEditor 12.4절 — UE FPersonaMeshDetails의 섹션 Clothing
// 콤보와 CustomizeClothingProperties).
namespace rocks::editor {

namespace {

constexpr StringView ClothingCategory = "Clothing";
constexpr TextLiteral ClothCategoryText = Loc("MeshEditor.Details.Cloth.Category", "Clothing");
constexpr TextLiteral ClothNoneText = Loc("MeshEditor.Details.Cloth.None", "None");
constexpr TextLiteral ClothEntryText =
    Loc("MeshEditor.Details.Cloth.Entry", "{Name} - LOD{ClothLod}");
constexpr TextLiteral ClothIndexText = Loc("MeshEditor.Details.Cloth.Index", "Index [ {Cloth} ]");
constexpr TextLiteral ClothStatsText = Loc("MeshEditor.Details.Cloth.Stats", "Statistics");
constexpr TextLiteral ClothLodText = Loc("MeshEditor.Details.Cloth.Lod", "LOD {ClothLod}");
constexpr TextLiteral ClothTooManyText =
    Loc("MeshEditor.Details.Cloth.TooMany", "Too much clothing data to show ({Count})");
constexpr TextLiteral ClothNumberText = Invariant("{Count}");
// 묶기 실패 알림이다(UE UClothingAssetCommon::BindToSkeletalMesh).
constexpr TextLiteral ClothLodMissingText =
    Loc("MeshEditor.Cloth.LodMissing",
        "Failed to bind clothing asset {Name} LOD{ClothLod} as LOD{ClothLod} does not exist.");
constexpr TextLiteral ClothLodMappedText =
    Loc("MeshEditor.Cloth.LodMapped",
        "Failed to bind clothing asset {Name} LOD{ClothLod} as LOD{ClothLod} is already mapped to "
        "mesh LOD{MeshLod}.");

// 천 하나의 통계 열이다("LOD n" 뒤 — UE GetStats 차례).
constexpr TextLiteral ClothStatLabels[] = {
    Loc("MeshEditor.Details.Cloth.SimulatedVertices", "Simul Verts"),
    Loc("MeshEditor.Details.Cloth.FixedVertices", "Fixed Verts"),
    Loc("MeshEditor.Details.Cloth.Triangles", "Sim Triangles"),
    Loc("MeshEditor.Details.Cloth.BoneWeights", "Bone Weights"),
};
constexpr uint32 ClothStatCount = sizeof(ClothStatLabels) / sizeof(ClothStatLabels[0]);

// 통계 칸 여백이다(UE SlotPadding 2).
constexpr float ClothStatPadding = 2.0f;
// 천 묶음 수의 상한이다. 보기 하나의 묶음은 InspectorMaxCustomGroups개이고 LOD 범주도 쓴다.
constexpr usize ClothMaxGroups = InspectorMaxCustomGroups / 2;

// 묶지 못한 까닭이다(알릴 것만 — 나머지는 로그만 남는다).
enum class BindProblem : uint8 {
    None,
    // 천에 그 LOD가 없다.
    LodMissing,
    // 천 LOD가 이미 메시 LOD 하나에 매핑됐다.
    LodMapped,
    Other,
};

BindProblem FindBindProblem(const SkeletalMesh& mesh, uint32 cloth, uint32 clothLod,
                            uint32& mappedLod) noexcept {
    const ClothingData& data = mesh.clothing[cloth];
    if (clothLod >= data.lods.Size()) {
        return BindProblem::LodMissing;
    }

    for (usize lod = 0; lod < data.lodMap.Size(); ++lod) {
        if (data.lodMap[lod] == static_cast<int32>(clothLod)) {
            mappedLod = static_cast<uint32>(lod);
            return BindProblem::LodMapped;
        }
    }

    return BindProblem::Other;
}

// 섹션 하나의 천을 바꾸는 쓰기다. problem부터는 결과다.
struct ClothBindRequest {
    ClothEditContext context{};
    uint32 lod = 0;
    uint32 section = 0;
    uint32 cloth = MeshDetailsLayout::NoCloth;
    uint32 clothLod = 0;
    BindProblem problem = BindProblem::None;
    // problem이 LodMapped일 때 그 천 LOD를 쓰는 메시 LOD다.
    uint32 mappedLod = 0;
    ErrorCode error = ErrorCode::None;
};

// 지금 천을 끊고 새 천을 묶는다. 묶지 못하면 끊은 채 두고 까닭을 request에 적는다. 메시를 바꿨으면
// 참이다.
Result<bool> ChangeClothBinding(SkeletalMesh& mesh, ClothBindRequest& request) noexcept {
    auto unbound = UnbindCloth(mesh, request.context, request.lod, request.section);
    if (!unbound || request.cloth == MeshDetailsLayout::NoCloth) {
        return unbound;
    }

    // 끊은 뒤에 본다. 같은 천의 다른 LOD로 바꾸는 섹션은 자기 매핑에 걸리지 않는다.
    const BindProblem problem =
        FindBindProblem(mesh, request.cloth, request.clothLod, request.mappedLod);
    if (auto bound = BindCloth(mesh, request.context, request.lod, request.section, request.cloth,
                               request.clothLod);
        !bound) {
        request.problem = problem;
        request.error = bound.Error();
        return unbound;
    }

    return Result<bool>::Success(true);
}

} // namespace

Text MeshDetailsLayout::ClothText(uint32 cloth, uint32 clothLod) const noexcept {
    NamePool* names = started_ ? document_->History().Registry().Names() : nullptr;
    if (names == nullptr || cloth >= shape_.cloths.Size()) {
        return Text(ClothNoneText);
    }

    return ClothEntryText.Format(
        {{"Name", MeshNameText(*names, shape_.cloths[cloth].name)}, {"ClothLod", clothLod}});
}

bool MeshDetailsLayout::CanChangeSectionCloth(uint32 lod, uint32 section) const noexcept {
    const SectionState* state = started_ ? FindSection(lod, section) : nullptr;
    return state != nullptr && kind_ == MeshEditorKind::Skeletal && shape_.lods[lod].readable &&
           !state->info.disabled && CanEdit();
}

Result<SharedPtr<ui::ComboButton>>
MeshDetailsLayout::MakeSectionClothCombo(Allocator& allocator, uint32 lod,
                                         uint32 section) noexcept {
    using ComboResult = Result<SharedPtr<ui::ComboButton>>;
    const SectionState* state = started_ ? FindSection(lod, section) : nullptr;
    SectionWidgets* widgets = FindSectionWidgets(lod, section);
    if (state == nullptr || widgets == nullptr) {
        return ComboResult::Failure(!started_ ? ErrorCode::NotReady : ErrorCode::InvalidArgument);
    }

    auto label = ui::MakePlainLabel(allocator, rowUi_.shaper,
                                    ClothText(state->cloth, state->clothLod), rowUi_.fontSize);
    auto made = SharedPtr<ui::ComboButton>::TryMake(allocator, allocator);
    if (!label || !made) {
        return ComboResult::Failure(!label ? label.Error() : made.Error());
    }

    // 좁은 칸에서 글자가 화살표를 덮지 않게 끝을 줄인다.
    if (auto shortened =
            ui::EnableEllipsis(*label.Value(), allocator, rowUi_.shaper, rowUi_.fontSize);
        !shortened) {
        return ComboResult::Failure(shortened.Error());
    }

    // 메뉴 함수는 콤보가 쥐므로 콤보 주소는 늘 살아 있다.
    ui::ComboButton* combo = made.Value().Get();
    auto constructed = combo->Construct(
        {.content = label.Value(),
         .makeMenu = ui::MenuAnchor::MenuFactory::CreateLambda(
             [weak = WeakFromThis(), combo, lod, section]() noexcept {
                 const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
                 return layout ? layout->MakeSectionClothMenu(*combo, lod, section)
                               : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
             })});
    if (!constructed) {
        return ComboResult::Failure(constructed.Error());
    }

    combo->SetEnabled(CanChangeSectionCloth(lod, section));
    widgets->cloth = made.Value();
    widgets->clothText = label.Value();
    return ComboResult::Success(made.Value());
}

Result<SharedPtr<ui::Element>> MeshDetailsLayout::MakeSectionClothMenu(ui::ComboButton& combo,
                                                                       uint32 lod,
                                                                       uint32 section) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    if (!started_ || FindSection(lod, section) == nullptr) {
        return ElementResult::Failure(!started_ ? ErrorCode::NotReady : ErrorCode::InvalidArgument);
    }

    auto context = ui::MenuContext::ForElement(allocator_, combo, rowUi_.shaper, combo);
    if (!context) {
        return ElementResult::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), &combo);
    const auto addEntry = [&](uint32 cloth, uint32 clothLod) noexcept {
        menu.AddEntry(ClothText(cloth, clothLod),
                      {.execute = Delegate<void()>::CreateLambda(
                           [weak = WeakFromThis(), revision = document_->Revision(), lod, section,
                            cloth, clothLod]() noexcept {
                               if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
                                   layout->PickSectionCloth(revision, lod, section, cloth,
                                                            clothLod);
                               }
                           })});
    };
    addEntry(NoCloth, 0);
    for (uint32 cloth = 0; cloth < shape_.cloths.Size(); ++cloth) {
        for (uint32 clothLod = 0; clothLod < shape_.cloths[cloth].lods.Size(); ++clothLod) {
            addEntry(cloth, clothLod);
        }
    }

    auto panel = menu.MakePanel();
    return panel ? ElementResult::Success(panel.Value()) : ElementResult::Failure(panel.Error());
}

void MeshDetailsLayout::PickSectionCloth(uint64 revision, uint32 lod, uint32 section, uint32 cloth,
                                         uint32 clothLod) noexcept {
    if (!started_) {
        return;
    }

    if (document_->Revision() != revision) {
        Log::Warning(LogEditorMesh, "The mesh changed while the clothing menu was open; the "
                                    "section clothing was not changed");
        return;
    }

    SetSectionCloth(lod, section, cloth, clothLod);
}

void MeshDetailsLayout::SetSectionCloth(uint32 lod, uint32 section, uint32 cloth,
                                        uint32 clothLod) noexcept {
    if (!CanChangeSectionCloth(lod, section) ||
        (cloth != NoCloth && cloth >= shape_.cloths.Size())) {
        Warn("change the section clothing",
             started_ ? ErrorCode::InvalidArgument : ErrorCode::NotReady);
        return;
    }

    const SectionState& state = *FindSection(lod, section);
    if (state.cloth == cloth && (cloth == NoCloth || state.clothLod == clothLod)) {
        return;
    }

    ClothBindRequest request{.lod = lod, .section = section, .cloth = cloth, .clothLod = clothLod};
    request.context.registry = &document_->History().Registry();
    request.context.access = &document_->History().Access();
    request.context.mesh = mesh_;
    request.context.names = request.context.registry->Names();
    const StringView fields[] = {"clothing", "sourceLods"};
    const bool edited = Edit(fields, "Persona editor: Section cloth changed",
                             MeshVisitor::CreateLambda([&request](const MeshView& view) noexcept {
                                 return ChangeClothBinding(*view.skeletalMesh, request);
                             }));
    if (!edited || request.problem == BindProblem::None) {
        return;
    }

    // 문서 알림을 받아 shape_가 이미 새 값이다. 천 이름과 수는 이 편집이 바꾸지 않는다.
    NamePool& names = *request.context.names;
    const Text name = MeshNameText(names, shape_.cloths[cloth].name);
    String logged(allocator_);
    Log::Warning(LogEditorMesh,
                 "Could not bind the clothing '{Cloth}' LOD {ClothLod} to section {Section} of LOD "
                 "{Lod}: {Error}",
                 MeshNameForLog(names, shape_.cloths[cloth].name, logged), clothLod, section, lod,
                 ErrorCodeName(request.error));
    if (request.problem == BindProblem::LodMissing) {
        ShowClothNotice(allocator_, window_,
                        ClothLodMissingText.Format({{"Name", name}, {"ClothLod", clothLod}}));
    } else if (request.problem == BindProblem::LodMapped) {
        ShowClothNotice(
            allocator_, window_,
            ClothLodMappedText.Format(
                {{"Name", name}, {"ClothLod", clothLod}, {"MeshLod", request.mappedLod}}));
    }
}

// ---- Clothing 범주 ----

Result<void> MeshDetailsLayout::AddClothing(InspectorLayoutBuilder& layout,
                                            usize& rowsLeft) noexcept {
    const usize count = shape_.cloths.Size();
    if (count == 0) {
        return Result<void>::Success();
    }

    // 천마다 통계 행 하나다. 넘치면 넘친 만큼 대신 알림 행 하나를 둔다.
    usize shown = count < ClothMaxGroups ? count : ClothMaxGroups;
    if (shown > rowsLeft || (shown < count && shown == rowsLeft)) {
        shown = rowsLeft > 0 ? rowsLeft - 1 : 0;
    }

    if (shown < count) {
        Log::Warning(LogEditorMesh,
                     "The mesh details can show only {Shown} of the {Count} clothing data", shown,
                     count);
    }

    if (rowsLeft == 0) {
        return Result<void>::Success();
    }

    if (auto edited = layout.EditCategory(ClothingCategory, InspectorCategoryPriority::Default,
                                          Text(ClothCategoryText));
        !edited) {
        return edited;
    }

    const WeakPtr<MeshDetailsLayout> weak = WeakFromThis();
    for (uint32 cloth = 0; cloth < shown; ++cloth) {
        StringBuilder<> tag(allocator_);
        if (auto written = tag.TryAppendFormat("Cloth{}", cloth); !written) {
            return written;
        }

        InspectorCustomRow row;
        row.tag = "Stats";
        row.name = Text(ClothStatsText);
        row.filterText = Text(ClothStatsText);
        row.makeWholeRow =
            InspectorRowFactory::CreateLambda([weak, cloth](Allocator& allocator) noexcept {
                const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
                return layout ? layout->MakeClothStats(allocator, cloth)
                              : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
            });

        NamePool* names = document_->History().Registry().Names();
        InspectorCustomGroup group;
        group.tag = tag.View();
        group.name = ClothIndexText.Format({{"Cloth", cloth}});
        group.filterText =
            names != nullptr ? MeshNameText(*names, shape_.cloths[cloth].name) : Text();
        group.makeWholeRow =
            InspectorRowFactory::CreateLambda([weak, cloth](Allocator& allocator) noexcept {
                const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
                return layout ? layout->MakeClothHeader(allocator, cloth)
                              : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
            });
        group.rows = Span<InspectorCustomRow>(&row, 1);
        if (auto added = layout.AddCustomGroup(ClothingCategory, Move(group)); !added) {
            return added;
        }
    }

    rowsLeft -= shown;
    if (shown == count) {
        return Result<void>::Success();
    }

    --rowsLeft;
    InspectorCustomRow note;
    note.tag = "TooManyCloths";
    note.name = ClothTooManyText.Format({{"Count", count}});
    note.makeWholeRow =
        InspectorRowFactory::CreateLambda([weak, count](Allocator& allocator) noexcept {
            const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
            return layout ? layout->MakeSectionNote(allocator,
                                                    ClothTooManyText.Format({{"Count", count}}))
                          : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
        });
    return layout.AddCustomRow(ClothingCategory, Move(note));
}

Result<SharedPtr<ui::Element>> MeshDetailsLayout::MakeClothHeader(Allocator& allocator,
                                                                  uint32 cloth) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    NamePool* names = started_ ? document_->History().Registry().Names() : nullptr;
    if (names == nullptr || cloth >= shape_.cloths.Size()) {
        return ElementResult::Failure(names == nullptr ? ErrorCode::NotReady
                                                       : ErrorCode::InvalidArgument);
    }

    // 묶음 머리에는 값 칸이 없다(InspectorCustomGroup). 이름과 천 이름을 격자의 처음 열 비율로
    // 놓는다.
    auto line =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Horizontal);
    auto index = ui::MakePlainLabel(allocator, rowUi_.shaper,
                                    ClothIndexText.Format({{"Cloth", cloth}}), rowUi_.fontSize);
    auto name = ui::MakePlainLabel(
        allocator, rowUi_.shaper, MeshNameText(*names, shape_.cloths[cloth].name), rowUi_.fontSize);
    if (!line || !index || !name) {
        return ElementResult::Failure(!line ? line.Error() : !index ? index.Error() : name.Error());
    }

    auto made =
        line.Value()->TryAddSlot(index.Value(), {.rule = ui::StackSizeRule::Fill,
                                                 .weight = 1.0f - ui::PropertyGridValueColumnRatio,
                                                 .alignment = ui::StackAlignment::Center});
    if (made) {
        made = line.Value()->TryAddSlot(name.Value(), {.rule = ui::StackSizeRule::Fill,
                                                       .weight = ui::PropertyGridValueColumnRatio,
                                                       .alignment = ui::StackAlignment::Center});
    }

    return made ? ElementResult::Success(line.Value()) : ElementResult::Failure(made.Error());
}

Result<SharedPtr<ui::Element>> MeshDetailsLayout::MakeClothStats(Allocator& allocator,
                                                                 uint32 cloth) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    if (!started_ || cloth >= shape_.cloths.Size()) {
        return ElementResult::Failure(!started_ ? ErrorCode::NotReady : ErrorCode::InvalidArgument);
    }

    auto grid = SharedPtr<ui::UniformGrid>::TryMake(allocator, allocator);
    auto marker = ui::MakeEllipsisMarker(allocator, rowUi_.shaper, rowUi_.fontSize);
    if (!grid || !marker) {
        return ElementResult::Failure(!grid ? grid.Error() : marker.Error());
    }

    // 창이 좁으면 칸이 글보다 좁다. 옆 칸과 겹치지 않게 칸 안에서 줄이고, 줄인 칸은 전체 글을
    // 툴팁으로 보인다(UE는 겹친다).
    const auto addCell = [&](const Text& text, uint32 row, uint32 column) noexcept -> Result<void> {
        auto label = ui::MakePlainLabel(allocator, rowUi_.shaper, text, rowUi_.fontSize);
        if (!label) {
            return Result<void>::Failure(label.Error());
        }

        label.Value()->SetEllipsisMarker(marker.Value());
        label.Value()->SetOverflow(ui::TextOverflow::End);
        label.Value()->SetClipToBounds(true);
        if (auto tipped = label.Value()->SetFullTextToolTip(true); !tipped) {
            return tipped;
        }

        return grid.Value()->TryAddSlot(label.Value(), row, column, ui::StackAlignment::Center);
    };

    // LOD마다 두 줄이다: 위는 이름, 아래는 값("LOD n"은 값이 없다).
    auto made = grid.Value()->SetCellPadding(
        Vec4(ClothStatPadding, ClothStatPadding, ClothStatPadding, ClothStatPadding));
    const Array<ClothLodStats>& lods = shape_.cloths[cloth].lods;
    for (uint32 lod = 0; made && lod < lods.Size(); ++lod) {
        const uint32 row = lod * 2;
        const uint32 values[ClothStatCount] = {lods[lod].simulatedVertices, lods[lod].fixedVertices,
                                               lods[lod].triangles, lods[lod].boneWeights};
        made = addCell(ClothLodText.Format({{"ClothLod", lod}}), row, 0);
        for (uint32 stat = 0; made && stat < ClothStatCount; ++stat) {
            made = addCell(Text(ClothStatLabels[stat]), row, stat + 1);
            if (made) {
                made =
                    addCell(ClothNumberText.Format({{"Count", values[stat]}}), row + 1, stat + 1);
            }
        }
    }

    return made ? ElementResult::Success(grid.Value()) : ElementResult::Failure(made.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
