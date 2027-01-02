#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshDetailsLayout.h"

#include "EditorMeshLog.h"

#include <Inspector/InspectorLayoutBuilder.h>

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetRuntime/OutermostPackage.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Localization/Loc.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// LOD Picker 범주와 LOD 설정 행이다(Docs/Design/MeshEditor 8.7절 — UE FPersonaMeshDetails::
// AddLODLevelCategories·CustomizeLODInfoSetingsDetails, FLevelOfDetailSettingsLayout).
namespace rocks::editor {

namespace {

// LOD Picker다(UE P 2992행·5999행·6067행).
constexpr StringView LodPickerCategory = "LODCustomMode";
constexpr TextLiteral LodPickerCategoryText =
    Loc("MeshEditor.Details.LodPicker.Category", "LOD Picker");
constexpr TextLiteral LodPickerNameText = Loc("MeshEditor.Details.LodPicker.Name", "LOD");
constexpr TextLiteral LodPickerFilterText =
    Loc("MeshEditor.Details.LodPicker.Filter", "Select LOD");
constexpr TextLiteral LodPickerAutoText = Loc("MeshEditor.Details.LodPicker.Auto", "Auto (LOD 0)");
constexpr TextLiteral LodPickerAutoToolTipText =
    Loc("MeshEditor.Details.LodPicker.AutoToolTip",
        "With Auto LOD selected, LOD 0's properties are shown by default");
constexpr TextLiteral LodPickerAutoEntryToolTipText =
    Loc("MeshEditor.Details.LodPicker.AutoEntryToolTip",
        "With Auto LOD selected, LOD 0's properties are visible for editing.");
constexpr TextLiteral LodPickerLodText = Loc("MeshEditor.Details.LodPicker.Lod", "LOD {Lod}");
constexpr TextLiteral LodPickerCustomText = Loc("MeshEditor.Details.LodPicker.Custom", "Custom");
constexpr TextLiteral LodPickerCustomToolTipText =
    Loc("MeshEditor.Details.LodPicker.CustomToolTip",
        "Custom Mode shows multiple LOD's properties at the same time for easier editing.");
// LOD 설정 묶음이다(UE P 2791행, 축소·빌드 배치의 머리 글).
constexpr TextLiteral LodInfoText = Loc("MeshEditor.Details.Lod.Info", "LOD Info");
constexpr TextLiteral BuildSettingsText = Loc("MeshEditor.Details.Lod.Build", "Build Settings");

// LOD를 고르는 행과 Custom 행이다(그 뒤로 LOD마다 하나 — 고급 행).
constexpr usize LodPickerFixedRows = 2;

// 원본 LOD 멤버 하나의 경로 행이다.
struct LodFieldRow {
    StringView tag;
    StringView member;
    // 메시와 같은 스켈레톤의 클립만 받는다(UE P FilterOutBakePose).
    bool ownClips = false;
    // LOD 설정 에셋이 정하지 않는 값이다. 에셋을 써도 고칠 수 있다.
    bool ownValue = false;
};

// 스킨 메시 LOD Info 묶음의 행 차례다(UE P 2801–2835행).
constexpr LodFieldRow LodInfoRows[] = {
    {"ScreenSize", "screenSize"},
    {"LodHysteresis", "lodHysteresis"},
    {"BonesToPrioritize", "bonesToPrioritize"},
    {"SectionsToPrioritize", "sectionsToPrioritize"},
    {"WeightOfPrioritization", "weightOfPrioritization"},
    {"BakePose", "bakePose", true},
    {"BakePoseOverride", "bakePoseOverride", true, true},
    {"BonesToRemove", "bonesToRemove"},
};
constexpr usize LodInfoRowCount = sizeof(LodInfoRows) / sizeof(LodInfoRows[0]);

// LOD lod 멤버의 경로 글을 out에 쓴다("sourceLods[1].screenSize").
Result<void> WriteLodPath(uint32 lod, StringView member, String& out) noexcept {
    StringBuilder<> path(out.GetAllocator());
    if (auto written = path.TryAppendFormat("sourceLods[{}].{}", lod, member); !written) {
        return written;
    }

    return out.TryAssign(path.View());
}

} // namespace

// ---- 상태 ----

bool MeshDetailsLayout::SharesSkeleton(AssetId clip) const noexcept {
    if (!started_ || assets_.assets == nullptr) {
        return false;
    }

    AssetId skeleton{};
    const auto read = VisitMesh(
        false, MeshVisitor::CreateLambda([this, &skeleton](const MeshView& view) noexcept {
            const ObjectHandle used = view.skeletalMesh != nullptr
                                          ? view.skeletalMesh->skeleton.Handle()
                                          : ObjectHandle{};
            if (used.IsNull()) {
                return Result<bool>::Success(false);
            }

            const TransactionHistory& history = document_->History();
            auto id = OutermostPackageId(history.Registry(), history.Access(), used);
            if (!id) {
                return Result<bool>::Failure(id.Error());
            }

            skeleton = id.Value();
            return Result<bool>::Success(true);
        }));
    if (!read || skeleton.IsNull()) {
        return false;
    }

    // 클립의 스켈레톤은 Hard 의존이다. 열지 않고 색인에서 본다.
    const auto entry = assets_.assets->Service().Index().FindById(clip);
    if (!entry) {
        return false;
    }

    for (const PackageDependencyEntry& dependency : entry.Value()->dependencies) {
        if (dependency.asset == skeleton && dependency.kind == PackageDependencyKind::Hard) {
            return true;
        }
    }

    return false;
}

bool MeshDetailsLayout::IsLodChecked(uint32 lod) const noexcept {
    return lod >= lodUnchecked_.Size() || !lodUnchecked_[lod];
}

bool MeshDetailsLayout::IsLodShown(uint32 lod) const noexcept {
    if (lod >= shape_.lods.Size()) {
        return false;
    }

    if (customLods_) {
        return IsLodChecked(lod);
    }

    const int32 selected = SelectedLod();
    return lod == (selected == AutoLod ? 0u : static_cast<uint32>(selected));
}

void MeshDetailsLayout::SelectLod(int32 lod) noexcept {
    if (!started_) {
        return;
    }

    // Custom이면 콤보가 꺼져 있다.
    if (customLods_ || lod < AutoLod || lod >= static_cast<int32>(LodCount())) {
        Warn("select the LOD to show", ErrorCode::InvalidArgument);
        return;
    }

    preview_->SetLod(lod);
}

void MeshDetailsLayout::SetCustomLods(bool on) noexcept {
    if (!started_ || customLods_ == on) {
        return;
    }

    customLods_ = on;
    if (on) {
        // UE SetLODCustomModeCheck — 켜면 고른 LOD가 Auto로 돌아간다(끄면 그대로).
        preview_->SetLod(AutoLod);
    }

    refresh_.Request();
}

void MeshDetailsLayout::SetLodChecked(uint32 lod, bool checked) noexcept {
    if (!started_) {
        return;
    }

    // Custom이 꺼져 있으면 체크도 꺼져 있다.
    if (!customLods_ || lod >= LodCount()) {
        Warn("show or hide the LOD", ErrorCode::InvalidArgument);
        return;
    }

    if (IsLodChecked(lod) == checked) {
        return;
    }

    while (lodUnchecked_.Size() <= lod) {
        if (auto added = lodUnchecked_.TryPushBack(false); !added) {
            Warn("show or hide the LOD", added.Error());
            return;
        }
    }

    lodUnchecked_[lod] = !checked;
    refresh_.Request();
}

Result<void> MeshDetailsLayout::DropMissing() noexcept {
    droppingMissing_ = true;
    preview_->KeepLodBelow(LodCount());
    Result<void> marks = DropMissingMarks();
    droppingMissing_ = false;
    return marks;
}

void MeshDetailsLayout::OnPreviewChanged() noexcept {
    if (!started_ || droppingMissing_) {
        return;
    }

    // 강조·격리만 바뀌면 행 구성은 그대로다.
    SyncMarks();
    if (shownPreviewLod_ != preview_->Lod()) {
        refresh_.Request();
    }
}

// ---- LOD Picker 행 ----

Result<void> MeshDetailsLayout::AddLodPicker(InspectorLayoutBuilder& layout,
                                             usize& rowsLeft) noexcept {
    const usize rowCount = LodPickerFixedRows + LodCount();
    if (rowCount > rowsLeft) {
        Log::Warning(LogEditorMesh,
                     "The mesh details cannot show the LOD picker: the panel has {Room} rows left",
                     rowsLeft);
        return Result<void>::Success();
    }

    rowsLeft -= rowCount;
    const WeakPtr<MeshDetailsLayout> weak = WeakFromThis();
    if (auto edited = layout.EditCategory(LodPickerCategory, InspectorCategoryPriority::Important,
                                          Text(LodPickerCategoryText));
        !edited) {
        return edited;
    }

    InspectorCustomRow select;
    select.tag = "SelectLOD";
    select.name = Text(LodPickerNameText);
    select.filterText = Text(LodPickerFilterText);
    // LOD가 하나면 고를 것이 없다(UE는 빈 메뉴 — P 6083행). 격자가 값 칸의 켜짐을 행의 켜짐으로
    // 덮으므로 콤보가 아니라 행이 정한다.
    select.enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
        const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
        return layout && !layout->customLods_ && layout->LodCount() > 1 &&
               layout->preview_ != nullptr && layout->preview_->CanChangeLod();
    });
    select.makeValue = InspectorRowFactory::CreateLambda([weak](Allocator& allocator) noexcept {
        const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
        return layout ? layout->MakeLodCombo(allocator)
                      : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
    });
    if (auto added = layout.AddCustomRow(LodPickerCategory, Move(select)); !added) {
        return added;
    }

    InspectorCustomRow custom;
    custom.tag = "LODCustomMode";
    custom.name = Text(LodPickerCustomText);
    custom.toolTip = Text(LodPickerCustomToolTipText);
    custom.makeValue = InspectorRowFactory::CreateLambda([weak](Allocator& allocator) noexcept {
        const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
        if (!layout) {
            return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
        }

        return layout->MakeLodCheck(
            allocator, layout->customLods_, Text(LodPickerCustomToolTipText),
            Delegate<void(ui::CheckState)>::CreateLambda([weak](ui::CheckState state) noexcept {
                if (const SharedPtr<MeshDetailsLayout> now = weak.Lock()) {
                    now->SetCustomLods(state == ui::CheckState::Checked);
                }
            }));
    });
    if (auto added = layout.AddCustomRow(LodPickerCategory, Move(custom)); !added) {
        return added;
    }

    for (uint32 lod = 0; lod < LodCount(); ++lod) {
        StringBuilder<> tag(allocator_);
        if (auto written = tag.TryAppendFormat("LOD{}", lod); !written) {
            return written;
        }

        InspectorCustomRow row;
        row.tag = tag.View();
        row.name = LodPickerLodText.Format({{"Lod", lod}});
        row.advanced = true;
        row.enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
            const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
            return layout && layout->customLods_;
        });
        row.makeValue =
            InspectorRowFactory::CreateLambda([weak, lod](Allocator& allocator) noexcept {
                const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
                if (!layout) {
                    return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
                }

                return layout->MakeLodCheck(
                    allocator, layout->IsLodChecked(lod), Text(),
                    Delegate<void(ui::CheckState)>::CreateLambda(
                        [weak, lod](ui::CheckState state) noexcept {
                            if (const SharedPtr<MeshDetailsLayout> now = weak.Lock()) {
                                now->SetLodChecked(lod, state == ui::CheckState::Checked);
                            }
                        }));
            });
        if (auto added = layout.AddCustomRow(LodPickerCategory, Move(row)); !added) {
            return added;
        }
    }

    return layout.SetShowAdvanced(LodPickerCategory, customLods_);
}

Result<SharedPtr<ui::Element>> MeshDetailsLayout::MakeLodCombo(Allocator& allocator) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    if (!started_) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    const int32 selected = SelectedLod();
    const bool automatic = selected == AutoLod;
    auto label = ui::MakePlainLabel(allocator, rowUi_.shaper,
                                    automatic ? Text(LodPickerAutoText)
                                              : LodPickerLodText.Format({{"Lod", selected}}),
                                    rowUi_.fontSize);
    auto made = SharedPtr<ui::ComboButton>::TryMake(allocator, allocator);
    if (!label || !made) {
        return ElementResult::Failure(!label ? label.Error() : made.Error());
    }

    // 좁은 칸에서 글자가 화살표를 덮지 않게 끝을 줄인다.
    if (auto ellipsis =
            ui::EnableEllipsis(*label.Value(), allocator, rowUi_.shaper, rowUi_.fontSize);
        !ellipsis) {
        return ElementResult::Failure(ellipsis.Error());
    }

    // 메뉴 함수는 콤보가 쥐므로 콤보 주소는 늘 살아 있다.
    ui::ComboButton* combo = made.Value().Get();
    auto built = combo->Construct(
        {.content = label.Value(),
         .makeMenu =
             ui::MenuAnchor::MenuFactory::CreateLambda([weak = WeakFromThis(), combo]() noexcept {
                 const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
                 return layout ? layout->MakeLodMenu(*combo)
                               : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
             })});
    if (built && automatic) {
        built =
            ui::SetTextToolTip(*combo, allocator, rowUi_.shaper, Text(LodPickerAutoToolTipText));
    }

    if (!built) {
        return ElementResult::Failure(built.Error());
    }

    return ElementResult::Success(made.Value());
}

Result<SharedPtr<ui::Element>> MeshDetailsLayout::MakeLodMenu(ui::ComboButton& combo) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    if (!started_) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    auto context = ui::MenuContext::ForElement(allocator_, combo, rowUi_.shaper, combo);
    if (!context) {
        return ElementResult::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), &combo);
    for (int32 lod = AutoLod; lod < static_cast<int32>(LodCount()); ++lod) {
        const bool automatic = lod == AutoLod;
        menu.AddEntry(
            automatic ? Text(LodPickerAutoText) : LodPickerLodText.Format({{"Lod", lod}}),
            {.execute = Delegate<void()>::CreateLambda([weak = WeakFromThis(), lod]() noexcept {
                 if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
                     layout->SelectLod(lod);
                 }
             }),
             .toolTip = automatic ? Text(LodPickerAutoEntryToolTipText) : Text()});
    }

    auto panel = menu.MakePanel();
    return panel ? ElementResult::Success(panel.Value()) : ElementResult::Failure(panel.Error());
}

Result<SharedPtr<ui::Element>>
MeshDetailsLayout::MakeLodCheck(Allocator& allocator, bool checked, const Text& toolTip,
                                Delegate<void(ui::CheckState)>&& onChanged) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    auto check = SharedPtr<ui::CheckBox>::TryMake(allocator, allocator);
    if (!check) {
        return ElementResult::Failure(check.Error());
    }

    auto made =
        check.Value()->SetState(checked ? ui::CheckState::Checked : ui::CheckState::Unchecked);
    if (made && !toolTip.IsEmpty()) {
        made = ui::SetTextToolTip(*check.Value(), allocator, rowUi_.shaper, toolTip);
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    check.Value()->SetOnChanged(Move(onChanged));
    return ElementResult::Success(check.Value());
}

// ---- LOD 설정 행 ----

usize MeshDetailsLayout::LodSettingRows(uint32 lod) const noexcept {
    const LodState& state = shape_.lods[lod];
    // 정적 메시는 Screen Size와, 원본이 있으면 빌드 묶음의 설정 행·Apply Changes(LOD 1부터는 Source
    // Import Filename도), 축소 묶음의 보이는 행, LOD 1부터 Remove LOD다.
    if (kind_ == MeshEditorKind::Static) {
        return 1 + (state.showsBuild ? BuildRowCount + 1 : 0) + SettingRowCount(lod) +
               (lod > 0 ? 1 + (state.hasSource ? 1 : 0) : 0);
    }

    return LodInfoRowCount + SettingRowCount(lod) + (state.showsBuild ? 1 : 0) +
           (HasLodButtons(lod) ? 1 : 0);
}

Result<void> MeshDetailsLayout::AddLodSettings(InspectorLayoutBuilder& layout, StringView category,
                                               uint32 lod) noexcept {
    // struct 하나나 멤버 하나의 경로 행이다.
    const auto addField = [&](StringView tag, StringView member, const TextLiteral* name,
                              Delegate<bool()>&& enabled) noexcept -> Result<void> {
        String path(allocator_);
        if (auto written = WriteLodPath(lod, member, path); !written) {
            return written;
        }

        InspectorCustomRow row;
        row.tag = tag;
        row.field = path.View();
        row.enabled = Move(enabled);
        if (name != nullptr) {
            row.name = Text(*name);
        }

        return layout.AddCustomRow(category, Move(row));
    };

    if (kind_ == MeshEditorKind::Static) {
        // 자동 계산이면 저장된 값을 쓰지 않는다(UE CanChangeLODScreenSize). 다시 읽기 차례와
        // 무관하게 지금 메시를 읽는다.
        auto added = addField(
            "ScreenSize", "screenSize", nullptr,
            Delegate<bool()>::CreateLambda([weak = WeakFromThis()]() noexcept {
                const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
                if (!layout || !layout->started_) {
                    return false;
                }

                const auto manual = layout->VisitMesh(
                    false, MeshVisitor::CreateLambda([](const MeshView& view) noexcept {
                        return Result<bool>::Success(!view.staticMesh->autoComputeLodScreenSize);
                    }));
                if (!manual) {
                    layout->Warn("read Auto Compute LOD Distances", manual.Error());
                    return false;
                }

                return manual.Value();
            }));
        if (added && lod > 0 && shape_.lods[lod].hasSource) {
            added = layout.AddCustomRow(category, MakeSourceFileRow(lod));
        }

        if (added && shape_.lods[lod].showsBuild) {
            added = AddBuildGroup(layout, category, lod);
        }

        if (added && shape_.lods[lod].showsReduction) {
            added = AddReductionGroup(layout, category, lod);
        }

        // LOD 0은 지우지 못한다(UE는 행이 없다).
        if (!added || lod == 0) {
            return added;
        }

        return layout.AddCustomRow(category, MakeRemoveLodRow(lod));
    }

    // 행이 경로 글을 빌리므로 자리를 미리 잡아 옮겨지지 않게 한다.
    Array<String> paths(allocator_);
    if (!paths.TryReserve(LodInfoRowCount)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    InspectorCustomRow rows[LodInfoRowCount];
    for (usize index = 0; index < LodInfoRowCount; ++index) {
        String path(allocator_);
        if (auto written = WriteLodPath(lod, LodInfoRows[index].member, path); !written) {
            return written;
        }

        (void)paths.TryPushBack(Move(path));
        rows[index].tag = LodInfoRows[index].tag;
        rows[index].field = paths[index].View();
        if (!LodInfoRows[index].ownValue) {
            rows[index].enabled =
                Delegate<bool()>::CreateLambda([weak = WeakFromThis(), lod]() noexcept {
                    const SharedPtr<MeshDetailsLayout> self = weak.Lock();
                    return self && !self->IsLodLocked(lod);
                });
        }

        if (LodInfoRows[index].ownClips) {
            rows[index].acceptsAsset = Delegate<bool(AssetId)>::CreateLambda(
                [weak = WeakFromThis()](AssetId clip) noexcept {
                    const SharedPtr<MeshDetailsLayout> self = weak.Lock();
                    return self && self->SharesSkeleton(clip);
                });
        }
    }

    InspectorCustomGroup info;
    info.tag = "LODInfo";
    info.name = Text(LodInfoText);
    info.filterText = Text(LodInfoText);
    info.initiallyCollapsed = true;
    info.rows = Span<InspectorCustomRow>(rows, LodInfoRowCount);
    if (auto added = layout.AddCustomGroup(category, Move(info)); !added) {
        return added;
    }

    const LodState& state = shape_.lods[lod];
    if (state.showsReduction) {
        if (auto added = AddReductionGroup(layout, category, lod); !added) {
            return added;
        }
    }

    if (state.showsBuild) {
        if (auto added = addField("BuildSettings", "build", &BuildSettingsText, {}); !added) {
            return added;
        }
    }

    return HasLodButtons(lod) ? layout.AddCustomRow(category, MakeLodButtonsRow(lod))
                              : Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
