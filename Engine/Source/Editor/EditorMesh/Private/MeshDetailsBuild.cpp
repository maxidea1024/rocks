#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshDetailsLayout.h"

#include "EditorMeshLog.h"

#include <EditorBackend/Documents/EditDocument.h>
#include <Inspector/InspectorLayoutBuilder.h>

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <Mesh/MeshBuildSettings.generated.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <MeshTools/MeshLodEditing.h>
#include <MeshTools/StaticMeshBuilder.h>
#include <Meta/EditorMetadata.h>
#include <Object/EditorDisplayText.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Controls/VectorInputBox.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Numeric/NumericFormat.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// 정적 메시의 LOD Settings 범주와 빌드 묶음이다(Docs/Design/MeshEditor 9장 — UE
// FLevelOfDetailSettingsLayout·FMeshBuildSettingsLayout). 빌드 설정은 모았다가 Apply Changes가 한
// 번에 쓴다.
namespace rocks::editor {

namespace {

constexpr TextLiteral LodSettingsCategoryText =
    Loc("MeshEditor.Details.LodSettings.Category", "LOD Settings");
constexpr TextLiteral LodCountText =
    Loc("MeshEditor.Details.LodSettings.LodCount", "Number of LODs");
constexpr TextLiteral LodCountToolTipText =
    Loc("MeshEditor.Details.LodSettings.LodCountToolTip",
        "Automatic mesh reduction is not available. Import LOD levels instead.");
constexpr TextLiteral AutoScreenSizeText =
    Loc("MeshEditor.Details.LodSettings.AutoScreenSize", "Auto Compute LOD Distances");
constexpr TextLiteral ApplyChangesText =
    Loc("MeshEditor.Details.LodSettings.ApplyChanges", "Apply Changes");
constexpr TextLiteral BuildGroupText =
    Loc("MeshEditor.Details.LodSettings.BuildGroup", "Build Settings");
constexpr TextLiteral BuildScaleToolTipText =
    Loc("MeshEditor.Details.LodSettings.BuildScaleToolTip",
        "The local scale applied when building the mesh");

// LOD Settings 범주의 행 수다(9.4절 표).
constexpr usize LodSettingsRowCount = 7;
// LOD Settings 범주의 단추를 가리키는 LOD 번호다(LOD가 될 수 없는 값).
constexpr uint32 LodSettingsApply = NumericLimits<uint32>::Max();
// 배율 성분이 0으로 보이는 크기다(UE FMath::IsNearlyEqual 기본 오차).
constexpr double ScaleNearZero = 1e-8;
constexpr uint32 ScaleAxisCount = 3;
// 배율 칸 폭이다(UE S 820행 — 125 × 3).
constexpr ui::PropertyGridValueWidth ScaleValueWidth{375.0f, 375.0f};

// LOD 값이 둘 이상이어야 뜻이 있는 행의 조건이다.
constexpr uint32 MinLodsToChoose = 2;

// 빌드 묶음의 행 하나다. 멤버는 하나만 있고, 모두 비면 배율이다.
struct BuildRow {
    MeshBuildSettingField field{};
    bool MeshBuildSettings::* flag = nullptr;
    int32 MeshBuildSettings::* integer = nullptr;
    float MeshBuildSettings::* real = nullptr;
};

// 행 차례다(UE S 584–943행).
constexpr BuildRow BuildRows[] = {
    {.field = MeshBuildSettingField::RecomputeNormals,
     .flag = &MeshBuildSettings::recomputeNormals},
    {.field = MeshBuildSettingField::RecomputeTangents,
     .flag = &MeshBuildSettings::recomputeTangents},
    {.field = MeshBuildSettingField::UseMikkTSpace, .flag = &MeshBuildSettings::useMikkTSpace},
    {.field = MeshBuildSettingField::ComputeWeightedNormals,
     .flag = &MeshBuildSettings::computeWeightedNormals},
    {.field = MeshBuildSettingField::RemoveDegenerates,
     .flag = &MeshBuildSettings::removeDegenerates},
    {.field = MeshBuildSettingField::BuildReversedIndexBuffer,
     .flag = &MeshBuildSettings::buildReversedIndexBuffer},
    {.field = MeshBuildSettingField::UseHighPrecisionTangentBasis,
     .flag = &MeshBuildSettings::useHighPrecisionTangentBasis},
    {.field = MeshBuildSettingField::UseFullPrecisionUVs,
     .flag = &MeshBuildSettings::useFullPrecisionUVs},
    {.field = MeshBuildSettingField::GenerateLightmapUVs,
     .flag = &MeshBuildSettings::generateLightmapUVs},
    {.field = MeshBuildSettingField::MinLightmapResolution,
     .integer = &MeshBuildSettings::minLightmapResolution},
    {.field = MeshBuildSettingField::SrcLightmapIndex,
     .integer = &MeshBuildSettings::srcLightmapIndex},
    {.field = MeshBuildSettingField::DstLightmapIndex,
     .integer = &MeshBuildSettings::dstLightmapIndex},
    {.field = MeshBuildSettingField::BuildScale},
    {.field = MeshBuildSettingField::DistanceFieldResolutionScale,
     .real = &MeshBuildSettings::distanceFieldResolutionScale},
    {.field = MeshBuildSettingField::GenerateDistanceFieldAsIfTwoSided,
     .flag = &MeshBuildSettings::generateDistanceFieldAsIfTwoSided},
    {.field = MeshBuildSettingField::MaxLumenMeshCards,
     .integer = &MeshBuildSettings::maxLumenMeshCards},
};
constexpr usize BuildRowTotal = sizeof(BuildRows) / sizeof(BuildRows[0]);

ui::NumericKind NumberKindOf(const BuildRow& row) noexcept {
    return row.integer != nullptr ? ui::NumericKind::Int32 : ui::NumericKind::Float;
}

double NumberOf(const BuildRow& row, const MeshBuildSettings& settings) noexcept {
    return row.integer != nullptr ? static_cast<double>(settings.*row.integer)
                                  : static_cast<double>(settings.*row.real);
}

double ScaleAxis(const Vec3d& scale, uint32 axis) noexcept {
    return axis == 0 ? scale.x : axis == 1 ? scale.y : scale.z;
}

void SetScaleAxis(Vec3d& scale, uint32 axis, double value) noexcept {
    (axis == 0 ? scale.x : axis == 1 ? scale.y : scale.z) = value;
}

ui::CheckState StateOf(bool on) noexcept {
    return on ? ui::CheckState::Checked : ui::CheckState::Unchecked;
}

// 빌드 설정 필드의 스키마다(이름·범위의 출처). 없으면 null이다.
const FieldSchema* FindBuildField(MeshBuildSettingField field) noexcept {
    const StringView wanted = MeshBuildSettingFieldName(field);
    for (const FieldSchema& schema : GeneratedType<MeshBuildSettings>::Schema().fields) {
        if (StringView(schema.name.Data(), schema.name.Size()) == wanted) {
            return &schema;
        }
    }

    return nullptr;
}

// 메타 수의 값이다(없으면 빈 값).
Optional<double> LimitOf(const EditNumber& number) noexcept {
    switch (number.kind) {
    case EditNumber::Kind::Int:
        return static_cast<double>(number.integer);
    case EditNumber::Kind::UInt:
        return static_cast<double>(number.unsignedValue);
    case EditNumber::Kind::Float:
        return number.real;
    case EditNumber::Kind::None:
        break;
    }

    return {};
}

// 칸이 보이는 수다: 저장된 값이 필드 범위 밖이면 칸은 잘라 보이고, 초점을 잃을 때 자른 값을
// 확정한다.
double BoxNumberOf(const BuildRow& row, const MeshBuildSettings& settings) noexcept {
    double value = NumberOf(row, settings);
    const FieldSchema* field = FindBuildField(row.field);
    if (field == nullptr || field->editor == nullptr) {
        return value;
    }

    if (const Optional<double> low = LimitOf(field->editor->min); low && value < low.Value()) {
        value = low.Value();
    }

    if (const Optional<double> high = LimitOf(field->editor->max); high && value > high.Value()) {
        value = high.Value();
    }

    return value;
}

// 두 수가 칸에 같은 글로 보이는지다(고치지 않고 초점을 잃으면 반올림된 글이 확정된다 — 그것은
// 편집이 아니다).
bool ShowsSameNumber(double left, double right, ui::NumericKind kind,
                     Allocator& allocator) noexcept {
    if (left == right) {
        return true;
    }

    String leftText(allocator);
    String rightText(allocator);
    return ui::FormatNumber(left, {.kind = kind}, leftText).IsOk() &&
           ui::FormatNumber(right, {.kind = kind}, rightText).IsOk() &&
           leftText.View() == rightText.View();
}

// 칸을 value로 맞춘다. 치는 중인 칸은 글자를 두지만, 그 글이 앞서 맞춘 값 shown 그대로면(아직
// 고치지 않았으면) 새 값의 글로 바꾼다 — 초점을 잃을 때 옛 값을 확정하지 않게 한다.
Result<void> ShowNumber(ui::NumericEntryBox& box, ui::NumericKind kind, double shown, double value,
                        Allocator& allocator) noexcept {
    if (auto set = box.SetValue(value); !set) {
        return set;
    }

    ui::EditableText* editor = nullptr;
    if (const ui::SpinBox* spin = box.Spin()) {
        editor = spin->IsEditing() ? spin->Editor() : nullptr;
    } else if (ui::EditableTextBox* text = box.TextBox()) {
        editor = text->Editor().IsFocused() ? &text->Editor() : nullptr;
    }

    if (editor == nullptr || shown == value) {
        return Result<void>::Success();
    }

    String before(allocator);
    String after(allocator);
    if (auto made = ui::FormatNumber(shown, {.kind = kind}, before); !made) {
        return made;
    }

    if (auto made = ui::FormatNumber(value, {.kind = kind}, after); !made) {
        return made;
    }

    if (editor->GetText() != before.View()) {
        return Result<void>::Success();
    }

    if (auto set = editor->SetText(after.View()); !set) {
        return set;
    }

    // 스핀 칸은 Esc에 초점을 받을 때의 글로 돌아간다. 그 글도 새 값으로 바꾼다(껐다 켜면 지금 글을
    // 기억한다) — 옛 값이 되살아나지 않게 한다. 다른 칸은 Esc 되돌리기가 없다.
    if (box.Spin() != nullptr) {
        editor->SetRevertTextOnEscape(false);
        editor->SetRevertTextOnEscape(true);
    }

    return Result<void>::Success();
}

} // namespace

// ---- 모으기 ----

bool MeshDetailsLayout::CanEdit() const noexcept {
    return started_ && !document_->IsReadOnly();
}

const MeshBuildSettings* MeshDetailsLayout::FindBuild(uint32 lod) const noexcept {
    if (kind_ != MeshEditorKind::Static || lod >= shape_.lods.Size() ||
        !shape_.lods[lod].showsBuild) {
        return nullptr;
    }

    for (const StagedBuild& staged : stagedBuilds_) {
        if (staged.lod == lod) {
            return &staged.value;
        }
    }

    return &shape_.lods[lod].build;
}

bool MeshDetailsLayout::IsBuildStaged(uint32 lod) const noexcept {
    for (const StagedBuild& staged : stagedBuilds_) {
        if (staged.lod == lod) {
            return true;
        }
    }

    return false;
}

bool MeshDetailsLayout::IsApplyNeeded() const noexcept {
    return !stagedBuilds_.IsEmpty();
}

bool MeshDetailsLayout::StageBuild(uint32 lod, const MeshBuildSettings& value) noexcept {
    if (!started_) {
        return false;
    }

    const MeshBuildSettings* now = FindBuild(lod);
    if (now == nullptr || !CanEdit()) {
        Warn("change the build settings", ErrorCode::InvalidArgument);
        return false;
    }

    // 바꾼 성분만 본다. 이미 잘못된 값을 가진 메시라도 다른 설정은 고칠 수 있어야 한다.
    for (uint32 axis = 0; axis < ScaleAxisCount; ++axis) {
        const double next = ScaleAxis(value.buildScale, axis);
        if (next != ScaleAxis(now->buildScale, axis) &&
            (math::Abs(next) <= ScaleNearZero || !IsMeshBuildScaleAxisValid(next))) {
            return false;
        }
    }

    // value가 FindBuild의 값을 가리킬 수 있으므로 목록을 바꾸기 전에 복사한다.
    const MeshBuildSettings next = value;
    const MeshBuildSettings& stored = shape_.lods[lod].build;
    usize index = 0;
    while (index < stagedBuilds_.Size() && stagedBuilds_[index].lod != lod) {
        ++index;
    }

    const bool found = index < stagedBuilds_.Size();
    if (AreMeshBuildSettingsEqual(next, stored)) {
        if (found) {
            (void)stagedBuilds_.TryRemoveAt(index);
        }
    } else if (found) {
        stagedBuilds_[index].value = next;
    } else if (auto added = stagedBuilds_.TryPushBack({.lod = lod, .base = stored, .value = next});
               !added) {
        Warn("change the build settings", added.Error());
        return false;
    }

    SyncBuild(lod);
    SyncApplyButtons();
    return true;
}

void MeshDetailsLayout::DropStaleBuilds(const Shape& next) noexcept {
    const bool lodsChanged = next.lods.Size() != shape_.lods.Size();
    for (usize index = stagedBuilds_.Size(); index-- > 0;) {
        const StagedBuild& staged = stagedBuilds_[index];
        const bool missing = lodsChanged || !next.lods[staged.lod].showsBuild;
        if (!missing && AreMeshBuildSettingsEqual(next.lods[staged.lod].build, staged.base)) {
            continue;
        }

        // 메시가 모은 값이 됐으면(적용했거나 밖에서 같은 값으로 바꿨다) 남은 일이 없다.
        if (missing || !AreMeshBuildSettingsEqual(next.lods[staged.lod].build, staged.value)) {
            Log::Warning(LogEditorMesh,
                         "The unapplied build settings of LOD {Lod} were dropped because the mesh "
                         "changed",
                         staged.lod);
        }

        (void)stagedBuilds_.TryRemoveAt(index);
    }
}

bool MeshDetailsLayout::ApplyChanges() noexcept {
    if (!started_) {
        return false;
    }

    if (stagedBuilds_.IsEmpty()) {
        return true;
    }

    // 쓰는 동안 오는 문서 알림이 stagedBuilds_를 줄이므로(DropStaleBuilds) 따로 복사해 쓴다.
    Array<StaticMeshLodBuildChange> changes(allocator_);
    for (const StagedBuild& staged : stagedBuilds_) {
        if (auto added = changes.TryPushBack({.lod = staged.lod, .build = staged.value}); !added) {
            Warn("apply the changes", added.Error());
            return false;
        }
    }

    const StringView fields[] = {"sourceLods"};
    const bool applied =
        Edit(fields, "Apply Changes",
             MeshVisitor::CreateLambda([&changes](const MeshView& view) noexcept {
                 return ApplyStaticMeshLodSettings(*view.staticMesh, changes.View());
             }));
    if (applied) {
        stagedBuilds_.Clear();
        // 문서 알림이 메시를 다시 읽지 못했어도 칸은 적용한 값을 보인다.
        for (const StaticMeshLodBuildChange& change : changes) {
            if (change.lod < shape_.lods.Size()) {
                shape_.lods[change.lod].build = change.build;
            }

            SyncBuild(change.lod);
        }

        SyncLodSettings();
    }

    return applied;
}

bool MeshDetailsLayout::AddSourceLod() noexcept {
    if (!started_ || kind_ != MeshEditorKind::Static) {
        return false;
    }

    const StringView fields[] = {"sourceLods"};
    return Edit(fields, "Add Source LOD",
                MeshVisitor::CreateLambda([this](const MeshView& view) noexcept -> Result<bool> {
                    StaticMeshSourceLod lod(allocator_);
                    lod.hasSource = true;
                    if (auto added = view.staticMesh->sourceLods.TryPushBack(Move(lod)); !added) {
                        return Result<bool>::Failure(added.Error());
                    }

                    return Result<bool>::Success(true);
                }));
}

void MeshDetailsLayout::SetAutoScreenSize(bool automatic) noexcept {
    if (!started_ || kind_ != MeshEditorKind::Static) {
        return;
    }

    const StringView fields[] = {"autoComputeLodScreenSize", "sourceLods"};
    if (!Edit(fields, "Set Auto Compute LOD Distances",
              MeshVisitor::CreateLambda([automatic](const MeshView& view) noexcept {
                  return Result<bool>::Success(
                      SetStaticMeshAutoScreenSize(*view.staticMesh, automatic));
              }))) {
        // 쓰지 못했으면 누른 체크를 메시 값으로 되돌린다.
        SyncLodSettings();
    }
}

// ---- 값 맞추기 ----

void MeshDetailsLayout::SyncApplyButtons() noexcept {
    const bool enabled = CanEdit() && IsApplyNeeded();
    if (const SharedPtr<ui::Button> button = applyButton_.Lock()) {
        button->SetEnabled(enabled);
    }

    for (const BuildWidgets& widgets : buildWidgets_) {
        if (const SharedPtr<ui::Button> button = widgets.apply.Lock()) {
            button->SetEnabled(enabled);
        }
    }
}

void MeshDetailsLayout::SyncBuild(uint32 lod) noexcept {
    const MeshBuildSettings* now = FindBuild(lod);
    if (now == nullptr || lod >= buildWidgets_.Size()) {
        return;
    }

    BuildWidgets& widgets = buildWidgets_[lod];
    Result<void> made = Result<void>::Success();
    const auto keep = [&made](Result<void> next) noexcept {
        if (made && !next) {
            made = Move(next);
        }
    };
    for (usize row = 0; row < BuildRowTotal; ++row) {
        const BuildRow& build = BuildRows[row];
        if (build.flag != nullptr) {
            if (const SharedPtr<ui::CheckBox> check = widgets.flags[row].Lock()) {
                keep(check->SetState(StateOf(now->*build.flag)));
            }
        } else if (const SharedPtr<ui::NumericEntryBox> box = widgets.numbers[row].Lock()) {
            keep(ShowNumber(*box, NumberKindOf(build), BoxNumberOf(build, widgets.shown),
                            BoxNumberOf(build, *now), allocator_));
        }
    }

    if (const SharedPtr<ui::VectorInputBox> box = widgets.scale.Lock()) {
        for (uint32 axis = 0; axis < ScaleAxisCount; ++axis) {
            const double value = ScaleAxis(now->buildScale, axis);
            keep(box->SetComponent(axis, value));
            keep(ShowNumber(*box->Entry(axis), ui::NumericKind::Double,
                            ScaleAxis(widgets.shown.buildScale, axis), value, allocator_));
        }
    }

    widgets.shown = *now;
    if (!made) {
        Warn("refresh the build settings", made.Error());
    }
}

void MeshDetailsLayout::SyncLodSettings() noexcept {
    if (!started_ || kind_ != MeshEditorKind::Static) {
        return;
    }

    if (const SharedPtr<ui::CheckBox> check = autoScreenSizeCheck_.Lock()) {
        if (auto set = check->SetState(StateOf(shape_.autoScreenSize)); !set) {
            Warn("refresh Auto Compute LOD Distances", set.Error());
        }
    }

    if (const SharedPtr<ui::NumericEntryBox> box = lodCountBox_.Lock()) {
        if (auto set = box->SetValue(static_cast<double>(LodCount())); !set) {
            Warn("refresh the number of LODs", set.Error());
        }
    }

    for (uint32 lod = 0; lod < LodCount(); ++lod) {
        SyncBuild(lod);
    }

    SyncApplyButtons();
}

// ---- LOD Settings 범주 ----

Result<void>
MeshDetailsLayout::EditLodSettingsCategory(InspectorLayoutBuilder& layout,
                                           InspectorCategoryPriority priority) noexcept {
    return layout.EditCategory(LodSettingsCategory, priority, Text(LodSettingsCategoryText));
}

Result<void> MeshDetailsLayout::AddLodSettingsCategory(InspectorLayoutBuilder& layout,
                                                       usize& rowsLeft) noexcept {
    if (rowsLeft < LodSettingsRowCount) {
        Log::Warning(LogEditorMesh,
                     "The mesh details show the plain LOD settings: the panel has {Room} rows left",
                     rowsLeft);
        return Result<void>::Success();
    }

    rowsLeft -= LodSettingsRowCount;

    // 아래 행이 대신 보이는 필드다. 범주에 필드 행이 남지 않으므로 이름을 준다.
    constexpr StringView Hidden[] = {"sourceLods", "autoComputeLodScreenSize", "lodGroup", "minLod",
                                     "numStreamedLods"};
    for (const StringView field : Hidden) {
        if (auto hidden = layout.HideField(field); !hidden) {
            return hidden;
        }
    }

    // 필드 행이 없는 범주는 필드 범주 뒤로 가므로 우선순위로 앞에 둔다(UE는 고친 범주가 먼저다).
    if (auto edited = EditLodSettingsCategory(layout, InspectorCategoryPriority::TypeSpecific);
        !edited) {
        return edited;
    }

    const WeakPtr<MeshDetailsLayout> weak = WeakFromThis();
    const auto editable = [weak](uint32 minLods) noexcept {
        return Delegate<bool()>::CreateLambda([weak, minLods]() noexcept {
            const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
            return layout && layout->CanEdit() && layout->LodCount() >= minLods;
        });
    };

    struct FieldRow {
        StringView tag;
        StringView field;
        uint32 minLods;
    };
    constexpr FieldRow Fields[] = {
        {"LODGroup", "lodGroup", 0},
        {"MinLOD", "minLod", MinLodsToChoose},
        {"NumStreamedLODs", "numStreamedLods", MinLodsToChoose},
    };
    for (const FieldRow& field : Fields) {
        InspectorCustomRow row;
        row.tag = field.tag;
        row.field = field.field;
        row.enabled = editable(field.minLods);
        if (auto added = layout.AddCustomRow(LodSettingsCategory, Move(row)); !added) {
            return added;
        }

        // LOD Import는 LOD Group 바로 아래다(UE).
        if (field.field == "lodGroup") {
            if (auto added = layout.AddCustomRow(LodSettingsCategory, MakeLodImportRow()); !added) {
                return added;
            }
        }
    }

    InspectorCustomRow count;
    count.tag = "NumberOfLODs";
    count.name = Text(LodCountText);
    // LOD를 더하고 줄이는 일은 축소기와 함께 온다(MX2c4).
    count.enabled = Delegate<bool()>::CreateLambda([]() noexcept { return false; });
    count.makeValue = InspectorRowFactory::CreateLambda([weak](Allocator& allocator) noexcept {
        const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
        return layout ? layout->MakeLodCountBox(allocator)
                      : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
    });
    if (auto added = layout.AddCustomRow(LodSettingsCategory, Move(count)); !added) {
        return added;
    }

    InspectorCustomRow automatic;
    automatic.tag = "AutoComputeLOD";
    automatic.name = Text(AutoScreenSizeText);
    automatic.enabled = editable(0);
    automatic.makeValue = InspectorRowFactory::CreateLambda([weak](Allocator& allocator) noexcept {
        const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
        return layout ? layout->MakeAutoScreenSizeCheck(allocator)
                      : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
    });
    if (auto added = layout.AddCustomRow(LodSettingsCategory, Move(automatic)); !added) {
        return added;
    }

    return layout.AddCustomRow(LodSettingsCategory, MakeApplyRow(LodSettingsApply));
}

InspectorCustomRow MeshDetailsLayout::MakeButtonRow(StringView tag, Text&& name) noexcept {
    InspectorCustomRow row;
    row.tag = tag;
    row.name = Move(name);
    row.makeName = InspectorRowFactory::CreateLambda([](Allocator& allocator) noexcept {
        using ElementResult = Result<SharedPtr<ui::Element>>;
        auto empty = SharedPtr<ui::StackPanel>::TryMake(allocator, allocator,
                                                        ui::StackDirection::Horizontal);
        return empty ? ElementResult::Success(empty.Value())
                     : ElementResult::Failure(empty.Error());
    });
    return row;
}

InspectorCustomRow MeshDetailsLayout::MakeApplyRow(uint32 lod) noexcept {
    const WeakPtr<MeshDetailsLayout> weak = WeakFromThis();
    InspectorCustomRow row = MakeButtonRow("ApplyChanges", Text(ApplyChangesText));
    row.enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
        const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
        return layout && layout->CanEdit();
    });
    row.makeValue = InspectorRowFactory::CreateLambda([weak, lod](Allocator& allocator) noexcept {
        const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
        return layout ? layout->MakeApplyCell(allocator, lod)
                      : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
    });
    return row;
}

Result<SharedPtr<ui::Element>> MeshDetailsLayout::MakeLodCountBox(Allocator& allocator) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    auto box = SharedPtr<ui::NumericEntryBox>::TryMake(allocator, allocator, rowUi_.shaper,
                                                       rowUi_.platform);
    if (!box) {
        return ElementResult::Failure(box.Error());
    }

    ui::NumericEntryBox& entry = *box.Value();
    auto made = entry.Initialize(rowUi_.fontSize, true);
    if (made) {
        made = entry.SetNumericKind(ui::NumericKind::Int32);
    }

    // 상한을 넘거나 LOD가 없는 메시도 실제 수를 보인다(칸은 꺼져 있다).
    if (made) {
        made = entry.SetValue(static_cast<double>(LodCount()));
    }

    if (made) {
        made = ui::SetTextToolTip(entry, allocator, rowUi_.shaper, Text(LodCountToolTipText));
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    lodCountBox_ = box.Value();
    return ElementResult::Success(box.Value());
}

Result<SharedPtr<ui::Element>>
MeshDetailsLayout::MakeAutoScreenSizeCheck(Allocator& allocator) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    auto check = SharedPtr<ui::CheckBox>::TryMake(allocator, allocator);
    if (!check) {
        return ElementResult::Failure(check.Error());
    }

    if (auto set = check.Value()->SetState(StateOf(shape_.autoScreenSize)); !set) {
        return ElementResult::Failure(set.Error());
    }

    check.Value()->SetOnChanged(Delegate<void(ui::CheckState)>::CreateLambda(
        [weak = WeakFromThis()](ui::CheckState state) noexcept {
            if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
                layout->SetAutoScreenSize(state == ui::CheckState::Checked);
            }
        }));
    autoScreenSizeCheck_ = check.Value();
    return ElementResult::Success(check.Value());
}

Result<MeshDetailsLayout::ButtonCell>
MeshDetailsLayout::MakeButtonCell(Allocator& allocator, const Text& label,
                                  Delegate<void()>&& onClicked) noexcept {
    using CellResult = Result<ButtonCell>;
    auto holder =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Horizontal);
    auto button = SharedPtr<ui::Button>::TryMake(allocator, allocator);
    auto text = ui::MakePlainLabel(allocator, rowUi_.shaper, label, rowUi_.fontSize);
    if (!holder || !button || !text) {
        return CellResult::Failure(!holder   ? holder.Error()
                                   : !button ? button.Error()
                                             : text.Error());
    }

    auto made = button.Value()->Construct({.content = text.Value(),
                                           .horizontalAlignment = ui::StackAlignment::Center,
                                           .verticalAlignment = ui::StackAlignment::Center,
                                           .onClicked = Move(onClicked)});
    if (made) {
        made =
            holder.Value()->TryAddSlot(button.Value(), {.alignment = ui::StackAlignment::Center});
    }

    if (!made) {
        return CellResult::Failure(made.Error());
    }

    return CellResult::Success({.holder = holder.Value(), .button = button.Value()});
}

Result<SharedPtr<ui::Element>> MeshDetailsLayout::MakeApplyCell(Allocator& allocator,
                                                                uint32 lod) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    auto cell = MakeButtonCell(allocator, Text(ApplyChangesText),
                               Delegate<void()>::CreateLambda([weak = WeakFromThis()]() noexcept {
                                   if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
                                       (void)layout->ApplyChanges();
                                   }
                               }));
    if (!cell) {
        return ElementResult::Failure(cell.Error());
    }

    cell.Value().button->SetEnabled(CanEdit() && IsApplyNeeded());
    if (lod == LodSettingsApply) {
        applyButton_ = cell.Value().button;
    } else if (lod < buildWidgets_.Size()) {
        buildWidgets_[lod].apply = cell.Value().button;
    }

    return ElementResult::Success(cell.Value().holder);
}

// ---- 빌드 묶음 ----

Result<void> MeshDetailsLayout::AddBuildGroup(InspectorLayoutBuilder& layout, StringView category,
                                              uint32 lod) noexcept {
    static_assert(BuildRowTotal == BuildRowCount);
    const WeakPtr<MeshDetailsLayout> weak = WeakFromThis();
    const TypeSchema& schema = GeneratedType<MeshBuildSettings>::Schema();
    InspectorCustomRow rows[BuildRowCount + 1];
    for (usize index = 0; index < BuildRowCount; ++index) {
        const BuildRow& build = BuildRows[index];
        const FieldSchema* field = FindBuildField(build.field);
        if (field == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        auto name = FieldDisplayName(schema, *field);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        InspectorCustomRow& row = rows[index];
        row.tag = MeshBuildSettingFieldName(build.field);
        row.name = Move(name.Value());
        // Polyte 메시는 퇴화 삼각형을 늘 지우므로 고르지 못한다(UE S 1013행).
        const bool polyteOff = build.field == MeshBuildSettingField::RemoveDegenerates;
        row.enabled = Delegate<bool()>::CreateLambda([weak, polyteOff]() noexcept {
            const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
            return layout && layout->CanEdit() && !(polyteOff && layout->UsesPolyte());
        });
        if (build.field == MeshBuildSettingField::BuildScale) {
            row.valueWidth = ScaleValueWidth;
            row.toolTip = Text(BuildScaleToolTipText);
        }

        row.makeValue =
            InspectorRowFactory::CreateLambda([weak, lod, index](Allocator& allocator) noexcept {
                const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
                return layout ? layout->MakeBuildCell(allocator, lod, index)
                              : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
            });
    }

    rows[BuildRowCount] = MakeApplyRow(lod);
    InspectorCustomGroup group;
    group.tag = "BuildSettings";
    group.name = Text(BuildGroupText);
    group.filterText = Text(BuildGroupText);
    group.initiallyCollapsed = true;
    group.rows = Span<InspectorCustomRow>(rows, BuildRowCount + 1);
    return layout.AddCustomGroup(category, Move(group));
}

bool MeshDetailsLayout::UsesPolyte() const noexcept {
    // 행의 켜짐은 문서 알림보다 먼저 물을 수 있으므로 지금 메시를 읽는다(Screen Size 행과 같다).
    const auto read =
        VisitMesh(false, MeshVisitor::CreateLambda([](const MeshView& view) noexcept {
                      return Result<bool>::Success(view.staticMesh != nullptr &&
                                                   view.staticMesh->virtualGeometry.enabled);
                  }));
    if (!read) {
        Warn("read the Polyte settings", read.Error());
        return false;
    }

    return read.Value();
}

Result<SharedPtr<ui::Element>> MeshDetailsLayout::MakeBuildCell(Allocator& allocator, uint32 lod,
                                                                usize row) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    const MeshBuildSettings* now = FindBuild(lod);
    if (!started_ || now == nullptr || lod >= buildWidgets_.Size() || row >= BuildRowCount) {
        return ElementResult::Failure(started_ ? ErrorCode::InvalidArgument : ErrorCode::NotReady);
    }

    // 새 칸은 지금 값으로 만든다. 다른 칸도 이 값으로 맞춰져 있다(모으기·문서 알림마다 맞춘다).
    buildWidgets_[lod].shown = *now;
    const BuildRow& build = BuildRows[row];
    if (build.flag == nullptr) {
        return build.integer != nullptr || build.real != nullptr
                   ? MakeBuildNumber(allocator, lod, row)
                   : MakeBuildScale(allocator, lod);
    }

    auto check = SharedPtr<ui::CheckBox>::TryMake(allocator, allocator);
    if (!check) {
        return ElementResult::Failure(check.Error());
    }

    if (auto set = check.Value()->SetState(StateOf(now->*build.flag)); !set) {
        return ElementResult::Failure(set.Error());
    }

    check.Value()->SetOnChanged(Delegate<void(ui::CheckState)>::CreateLambda(
        [weak = WeakFromThis(), own = WeakPtr<ui::CheckBox>(check.Value()), lod,
         row](ui::CheckState state) noexcept {
            const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
            const MeshBuildSettings* current = layout ? layout->FindBuild(lod) : nullptr;
            if (current == nullptr || lod >= layout->buildWidgets_.Size()) {
                return;
            }

            // 다시 짓기 전의 칸은 다른 LOD를 가리킬 수 있다.
            const SharedPtr<ui::CheckBox> live = layout->buildWidgets_[lod].flags[row].Lock();
            if (!live || !(live == own.Lock())) {
                return;
            }

            MeshBuildSettings next = *current;
            next.*BuildRows[row].flag = state == ui::CheckState::Checked;
            if (!layout->StageBuild(lod, next)) {
                layout->SyncBuild(lod);
            }
        }));
    buildWidgets_[lod].flags[row] = check.Value();
    return ElementResult::Success(check.Value());
}

Result<SharedPtr<ui::Element>> MeshDetailsLayout::MakeBuildNumber(Allocator& allocator, uint32 lod,
                                                                  usize row) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    const BuildRow& build = BuildRows[row];
    const FieldSchema* field = FindBuildField(build.field);
    auto box = SharedPtr<ui::NumericEntryBox>::TryMake(allocator, allocator, rowUi_.shaper,
                                                       rowUi_.platform);
    if (field == nullptr || !box) {
        return ElementResult::Failure(field == nullptr ? ErrorCode::NotFound : box.Error());
    }

    ui::NumericEntryBox& entry = *box.Value();
    auto made = entry.Initialize(rowUi_.fontSize, true);
    if (made) {
        made = entry.SetNumericKind(NumberKindOf(build));
    }

    // 범위는 필드 메타데이터다. 끌기 막대도 그 범위다(UE SSpinBox MinValue·MaxValue).
    if (made && field->editor != nullptr) {
        const Optional<double> low = LimitOf(field->editor->min);
        const Optional<double> high = LimitOf(field->editor->max);
        made = entry.SetValueRange(low, high);
        if (made) {
            made = entry.SetSliderRange(low, high);
        }
    }

    if (made) {
        made = entry.SetValue(NumberOf(build, *FindBuild(lod)));
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    const WeakPtr<MeshDetailsLayout> weak = WeakFromThis();
    const WeakPtr<ui::NumericEntryBox> own(box.Value());
    // 끄는 동안의 값도 모은다(UE OnValueChanged).
    entry.SetOnValueChanged(
        Delegate<void(double)>::CreateLambda([weak, own, lod, row](double value) noexcept {
            if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
                layout->CommitBuildNumber(lod, row, own, value);
            }
        }));
    entry.SetOnValueCommitted(Delegate<void(double, ui::SpinCommitReason)>::CreateLambda(
        [weak, own, lod, row](double value, ui::SpinCommitReason) noexcept {
            if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
                layout->CommitBuildNumber(lod, row, own, value);
            }
        }));
    buildWidgets_[lod].numbers[row] = box.Value();
    return ElementResult::Success(box.Value());
}

Result<SharedPtr<ui::Element>> MeshDetailsLayout::MakeBuildScale(Allocator& allocator,
                                                                 uint32 lod) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    auto box = SharedPtr<ui::VectorInputBox>::TryMake(allocator, allocator, rowUi_.shaper,
                                                      rowUi_.platform);
    if (!box) {
        return ElementResult::Failure(box.Error());
    }

    // UE는 이 칸에 끌기와 축 색을 쓰지 않는다(S 820행).
    ui::VectorInputBox& entry = *box.Value();
    auto made = entry.Initialize(
        rowUi_.fontSize,
        {.componentCount = ScaleAxisCount, .allowSpin = false, .colorAxisLabels = false});
    const Vec3d& scale = FindBuild(lod)->buildScale;
    for (uint32 axis = 0; made && axis < ScaleAxisCount; ++axis) {
        made = entry.SetComponent(axis, ScaleAxis(scale, axis));
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    entry.SetOnComponentCommitted(
        Delegate<void(uint32, double, ui::SpinCommitReason)>::CreateLambda(
            [weak = WeakFromThis(), own = WeakPtr<ui::VectorInputBox>(box.Value()),
             lod](uint32 axis, double value, ui::SpinCommitReason) noexcept {
                if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
                    layout->CommitBuildScale(lod, own, axis, value);
                }
            }));
    buildWidgets_[lod].scale = box.Value();
    return ElementResult::Success(box.Value());
}

void MeshDetailsLayout::CommitBuildNumber(uint32 lod, usize row,
                                          const WeakPtr<ui::NumericEntryBox>& box,
                                          double value) noexcept {
    const MeshBuildSettings* now = started_ ? FindBuild(lod) : nullptr;
    if (now == nullptr || lod >= buildWidgets_.Size()) {
        return;
    }

    const SharedPtr<ui::NumericEntryBox> live = buildWidgets_[lod].numbers[row].Lock();
    if (!live || !(live == box.Lock())) {
        return;
    }

    const BuildRow& build = BuildRows[row];
    if (ShowsSameNumber(BoxNumberOf(build, *now), value, NumberKindOf(build), allocator_)) {
        return;
    }

    MeshBuildSettings next = *now;
    if (build.integer != nullptr) {
        next.*build.integer = static_cast<int32>(value);
    } else {
        next.*build.real = static_cast<float>(value);
    }

    if (!StageBuild(lod, next)) {
        SyncBuild(lod);
    }
}

void MeshDetailsLayout::CommitBuildScale(uint32 lod, const WeakPtr<ui::VectorInputBox>& box,
                                         uint32 axis, double value) noexcept {
    const MeshBuildSettings* now = started_ ? FindBuild(lod) : nullptr;
    if (now == nullptr || lod >= buildWidgets_.Size()) {
        return;
    }

    const SharedPtr<ui::VectorInputBox> live = buildWidgets_[lod].scale.Lock();
    if (!live || !(live == box.Lock())) {
        return;
    }

    MeshBuildSettings next = *now;
    SetScaleAxis(next.buildScale, axis, value);
    // 같은 값이거나 받지 않은 값이면 칸을 지금 값으로 되돌린다.
    if (ShowsSameNumber(ScaleAxis(now->buildScale, axis), value, ui::NumericKind::Double,
                        allocator_) ||
        !StageBuild(lod, next)) {
        SyncBuild(lod);
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
