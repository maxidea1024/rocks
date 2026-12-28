#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshDetailsLayout.h"

#include "EditorMeshLog.h"
#include "MeshNotice.h"
#include "MeshSettingNumbers.h"

#include <EditorBackend/Documents/EditDocument.h>
#include <Inspector/InspectorLayoutBuilder.h>

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <MeshTools/MeshLodEditing.h>
#include <Meta/EditorMetadata.h>
#include <Object/EditorDisplayText.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// 축소·Polyte 설정과 LOD 수를 모으고, 정적 메시에 모은 것 전부를 적용한다(Docs/Design/MeshEditor
// 18.3–18.7절 — UE FMeshReductionSettingsLayout·FNaniteSettingsLayout). 스킨 메시의 적용은
// MeshDetailsSkeletalLods.cpp다.
namespace rocks::editor {

namespace {

namespace mesh_details_staged_file {

constexpr StringView PolyteCategory = "Polyte Settings";
constexpr TextLiteral PolyteCategoryText =
    Loc("MeshEditor.Details.Polyte.Category", "Polyte Settings");
constexpr TextLiteral ReductionGroupText =
    Loc("MeshEditor.Details.LodSettings.ReductionGroup", "Reduction Settings");
constexpr TextLiteral VoxelNoticeText =
    Loc("MeshEditor.Details.Polyte.VoxelNotice",
        "Voxels are not supported yet. The mesh is built with Preserve Area instead.");
constexpr TextLiteral SizesNotReadyText =
    Loc("MeshEditor.Details.LodSettings.SizesNotReady",
        "The LOD distances are not known yet. Try again when the mesh has finished building.");
constexpr TextLiteral HeaderTrianglesFormat =
    Loc("MeshEditor.Details.Lod.Triangles", "Triangles: {Count}");
constexpr TextLiteral HeaderVerticesFormat =
    Loc("MeshEditor.Details.Lod.Vertices", "Vertices: {Count}");

// 행 구성에서 보이는 행 뒤의 bit다. Polyte 행의 켜짐과 알림 행은 다시 지어야 바뀐다.
constexpr uint32 PolyteEnabledBit = 1u << 31;
constexpr uint32 VoxelNoticeBit = 1u << 30;
static_assert(MeshSettingMaxRows <= 30);

constexpr StringView PolyteEnabledField = "enabled";
// 이 행 뒤에 Displacement Maps 묶음이 온다(UE NaniteLayout.h).
constexpr StringView DisplacementUvField = "displacementUvChannel";
constexpr StringView BaseLodField = "baseLod";

ui::CheckState SettingCheckState(bool on) noexcept {
    return on ? ui::CheckState::Checked : ui::CheckState::Unchecked;
}

bool ShowsVoxelNotice(MeshSettingGroup group, const MeshSettingValues& values) noexcept {
    return group == MeshSettingGroup::Polyte && values.polyte.enabled &&
           values.polyte.shapePreservation == VirtualGeometryShapePreservation::Voxelize;
}

// 지금 값의 행 구성이다.
uint32 SettingLayoutOf(MeshSettingGroup group, const MeshSettingValues& values) noexcept {
    uint32 layout = 0;
    const Span<const MeshSettingRow> rows = MeshSettingRows(group);
    for (usize row = 0; row < rows.Size(); ++row) {
        layout |= IsMeshSettingShown(rows[row], values) ? 1u << row : 0u;
    }

    if (group == MeshSettingGroup::Polyte && values.polyte.enabled) {
        layout |= PolyteEnabledBit;
    }

    return ShowsVoxelNotice(group, values) ? layout | VoxelNoticeBit : layout;
}

// 콤보의 항목이다. 콤보의 두 함수가 함께 쥔다.
struct ChoiceList {
    explicit ChoiceList(Allocator& allocator) noexcept : items(allocator) {
    }

    Array<MeshSettingChoice> items;
};

} // namespace mesh_details_staged_file

} // namespace

using namespace mesh_details_staged_file;

// ---- 모으기 ----

MeshSettingGroup MeshDetailsLayout::GroupOf(uint32 target) const noexcept {
    if (target == PolyteTarget) {
        return MeshSettingGroup::Polyte;
    }

    return kind_ == MeshEditorKind::Skeletal ? MeshSettingGroup::SkeletalReduction
                                             : MeshSettingGroup::Reduction;
}

bool MeshDetailsLayout::HasApplyRow(uint32 target) const noexcept {
    return GroupOf(target) != MeshSettingGroup::SkeletalReduction;
}

uint32 MeshDetailsLayout::MaxLods() const noexcept {
    return kind_ == MeshEditorKind::Skeletal ? SkeletalMeshMaxLods : StaticMeshMaxLods;
}

const MeshSettingValues* MeshDetailsLayout::StoredSettings(const Shape& shape,
                                                           uint32 target) const noexcept {
    // 스킨 메시에는 Polyte 설정이 없다.
    if (target == PolyteTarget) {
        return kind_ == MeshEditorKind::Static ? &shape.polyte : nullptr;
    }

    return target < shape.lods.Size() && shape.lods[target].showsReduction
               ? &shape.lods[target].settings
               : nullptr;
}

const MeshSettingValues* MeshDetailsLayout::FindSettings(uint32 target) const noexcept {
    const MeshSettingValues* stored = StoredSettings(shape_, target);
    if (stored == nullptr) {
        return nullptr;
    }

    for (const StagedSettings& staged : stagedSettings_) {
        if (staged.target == target) {
            return &staged.value;
        }
    }

    return stored;
}

bool MeshDetailsLayout::IsSettingsStaged(uint32 target) const noexcept {
    for (const StagedSettings& staged : stagedSettings_) {
        if (staged.target == target) {
            return true;
        }
    }

    return false;
}

bool MeshDetailsLayout::StageSettings(uint32 target, const MeshSettingValues& value) noexcept {
    if (!started_) {
        return false;
    }

    const StringView action =
        target == PolyteTarget ? "change the Polyte settings" : "change the reduction settings";
    const MeshSettingValues* stored = StoredSettings(shape_, target);
    if (stored == nullptr || !CanEdit() || IsLodLocked(target)) {
        Warn(action, ErrorCode::InvalidArgument);
        return false;
    }

    // value가 FindSettings의 값을 가리킬 수 있으므로 목록을 바꾸기 전에 복사한다.
    const MeshSettingValues next = value;
    usize index = 0;
    while (index < stagedSettings_.Size() && stagedSettings_[index].target != target) {
        ++index;
    }

    const bool found = index < stagedSettings_.Size();
    if (AreMeshSettingsEqual(GroupOf(target), next, *stored)) {
        if (found) {
            (void)stagedSettings_.TryRemoveAt(index);
        }
    } else if (found) {
        stagedSettings_[index].value = next;
    } else if (auto added =
                   stagedSettings_.TryPushBack({.target = target, .base = *stored, .value = next});
               !added) {
        Warn(action, added.Error());
        return false;
    }

    SyncSettings(target);
    SyncApplyButtons();
    return true;
}

const MeshReductionSettings* MeshDetailsLayout::FindReduction(uint32 lod) const noexcept {
    const bool other = lod == PolyteTarget || kind_ != MeshEditorKind::Static;
    const MeshSettingValues* values = other ? nullptr : FindSettings(lod);
    return values != nullptr ? &values->reduction : nullptr;
}

const SkeletalMeshReductionSettings*
MeshDetailsLayout::FindSkeletalReduction(uint32 lod) const noexcept {
    const bool other = lod == PolyteTarget || kind_ != MeshEditorKind::Skeletal;
    const MeshSettingValues* values = other ? nullptr : FindSettings(lod);
    return values != nullptr ? &values->skeletalReduction : nullptr;
}

bool MeshDetailsLayout::IsReductionStaged(uint32 lod) const noexcept {
    return lod != PolyteTarget && IsSettingsStaged(lod);
}

bool MeshDetailsLayout::StageReduction(uint32 lod, const MeshReductionSettings& value) noexcept {
    MeshSettingValues next;
    next.reduction = value;
    // 다른 종류의 메시와 PolyteTarget(LOD가 아니다)은 없는 LOD로 거절된다.
    const bool other = lod == PolyteTarget || kind_ != MeshEditorKind::Static;
    return StageSettings(other ? NoTarget : lod, next);
}

bool MeshDetailsLayout::StageSkeletalReduction(
    uint32 lod, const SkeletalMeshReductionSettings& value) noexcept {
    MeshSettingValues next;
    next.skeletalReduction = value;
    const bool other = lod == PolyteTarget || kind_ != MeshEditorKind::Skeletal;
    return StageSettings(other ? NoTarget : lod, next);
}

const VirtualGeometrySettings* MeshDetailsLayout::FindPolyte() const noexcept {
    const MeshSettingValues* values = FindSettings(PolyteTarget);
    return values != nullptr ? &values->polyte : nullptr;
}

bool MeshDetailsLayout::IsPolyteStaged() const noexcept {
    return IsSettingsStaged(PolyteTarget) || displacementStaged_;
}

bool MeshDetailsLayout::StagePolyte(const VirtualGeometrySettings& value) noexcept {
    MeshSettingValues next;
    next.polyte = value;
    return StageSettings(PolyteTarget, next);
}

uint32 MeshDetailsLayout::ShownLodCount() const noexcept {
    return stagedLodCount_.HasValue() ? stagedLodCount_.Value().value : LodCount();
}

bool MeshDetailsLayout::IsLodCountStaged() const noexcept {
    return stagedLodCount_.HasValue();
}

bool MeshDetailsLayout::StageLodCount(uint32 count) noexcept {
    if (!started_) {
        return false;
    }

    const uint32 now = LodCount();
    const bool fixed = kind_ == MeshEditorKind::Skeletal && !reductionAvailable_;
    if (fixed || now == 0 || !CanEdit()) {
        Warn("change the number of LODs", ErrorCode::InvalidArgument);
        return false;
    }

    stagedLodCount_.Reset();
    if (count != now) {
        const uint32 next = math::Clamp(count, 1u, MaxLods());
        if (next != now) {
            stagedLodCount_ = StagedCount{.base = now, .value = next};
        }
    }

    SyncLodSettings();
    return true;
}

bool MeshDetailsLayout::IsApplyNeeded(ApplyScope scope) const noexcept {
    const bool polyte = IsPolyteStaged();
    const usize reductions = stagedSettings_.Size() - (IsSettingsStaged(PolyteTarget) ? 1 : 0);
    const bool lods = !stagedBuilds_.IsEmpty() || reductions > 0 || stagedLodCount_.HasValue();
    return (scope != ApplyScope::Polyte && lods) || (scope != ApplyScope::Lods && polyte);
}

void MeshDetailsLayout::DropStaleSettings(Shape& before, const Shape& next,
                                          const SlotEdit& slots) noexcept {
    const auto warnLod = [](StringView kind, uint32 lod) noexcept {
        Log::Warning(LogEditorMesh,
                     "The unapplied {Kind} settings of LOD {Lod} were dropped because the mesh "
                     "changed",
                     kind, lod);
    };

    // LOD 수가 바뀌면 번호가 다른 LOD일 수 있다. 밖에서 모은 값과 같은 값으로 바꿨으면 남은 일이
    // 없다.
    const bool lodsChanged = next.lods.Size() != before.lods.Size();
    for (usize index = stagedBuilds_.Size(); index-- > 0;) {
        const StagedBuild& staged = stagedBuilds_[index];
        const bool missing = lodsChanged || !next.lods[staged.lod].showsBuild;
        if (!missing && AreMeshBuildSettingsEqual(next.lods[staged.lod].build, staged.base)) {
            continue;
        }

        if (missing || !AreMeshBuildSettingsEqual(next.lods[staged.lod].build, staged.value)) {
            warnLod("build", staged.lod);
        }

        (void)stagedBuilds_.TryRemoveAt(index);
    }

    // 제 원본을 줄이려던 LOD가 원본을 잃으면 그 값은 쓸 수 없다.
    const auto lostItsBase = [&](const StagedSettings& staged) noexcept {
        const int32 base = kind_ == MeshEditorKind::Skeletal
                               ? staged.value.skeletalReduction.baseLod
                               : staged.value.reduction.baseLod;
        return before.lods[staged.target].hasSource && !next.lods[staged.target].hasSource &&
               base == static_cast<int32>(staged.target);
    };
    for (usize index = stagedSettings_.Size(); index-- > 0;) {
        const StagedSettings& staged = stagedSettings_[index];
        if (staged.target == PolyteTarget) {
            continue;
        }

        const MeshSettingGroup group = GroupOf(staged.target);
        const bool unusable = lodsChanged || lostItsBase(staged);
        const MeshSettingValues* stored = unusable ? nullptr : StoredSettings(next, staged.target);
        if (stored != nullptr && AreMeshSettingsEqual(group, *stored, staged.base)) {
            continue;
        }

        if (stored == nullptr || !AreMeshSettingsEqual(group, *stored, staged.value)) {
            warnLod("reduction", staged.target);
        }

        (void)stagedSettings_.TryRemoveAt(index);
    }

    // Polyte 설정과 높이 그림은 함께 적용하는 한 묶음이다. 모은 동안 before의 값이 모으기 시작할
    // 때의 메시 값이다(메시 값이 바뀌면 여기서 버린다).
    const auto samePolyte = [&next](const MeshSettingValues& values,
                                    Span<const DisplacementEntry> maps) noexcept {
        return AreMeshSettingsEqual(MeshSettingGroup::Polyte, next.polyte, values) &&
               AreDisplacementMapsEqual(next.displacement.View(), maps);
    };
    if (slots.removed.HasValue()) {
        DropRemovedSlot(slots.removed.Value(), before.displacement);
    }

    if (IsPolyteStaged() && !samePolyte(before.polyte, before.displacement.View())) {
        if (!samePolyte(*FindSettings(PolyteTarget), FindDisplacementMaps())) {
            Log::Warning(LogEditorMesh,
                         "The unapplied Polyte settings were dropped because the mesh changed");
        }

        ClearStagedPolyte();
    }

    // 높이 그림의 번호는 머티리얼 슬롯 번호다. 무엇이 바뀌었는지 모르면 다른 슬롯에 붙을 수 있다.
    if (displacementStaged_ && !slots.known && next.slots != before.slots) {
        Log::Warning(LogEditorMesh, "The unapplied displacement maps were dropped because the "
                                    "material slots of the mesh changed");
        ClearStagedDisplacement();
    }

    if (lodsChanged && stagedLodCount_.HasValue()) {
        if (stagedLodCount_.Value().value != next.lods.Size()) {
            Log::Warning(LogEditorMesh, "The unapplied number of LODs was dropped because the mesh "
                                        "changed");
        }

        stagedLodCount_.Reset();
    }
}

// ---- 적용 ----

bool MeshDetailsLayout::ApplyChanges(ApplyScope scope) noexcept {
    if (!started_) {
        return false;
    }

    if (!IsApplyNeeded(scope)) {
        return true;
    }

    if (kind_ == MeshEditorKind::Skeletal) {
        return ApplySkeletalChanges();
    }

    const bool lods = scope != ApplyScope::Polyte && IsApplyNeeded(ApplyScope::Lods);

    // LOD마다 모은 값을 한 항목으로 합친다.
    Array<StaticMeshLodChange> changes(allocator_);
    const auto changeOf = [&changes](uint32 lod) noexcept -> StaticMeshLodChange* {
        for (StaticMeshLodChange& change : changes) {
            if (change.lod == lod) {
                return &change;
            }
        }

        StaticMeshLodChange added;
        added.lod = lod;
        return changes.TryPushBack(added) ? &changes[changes.Size() - 1] : nullptr;
    };
    bool copied = true;
    Optional<uint32> lodCount;
    if (lods) {
        for (const StagedBuild& staged : stagedBuilds_) {
            StaticMeshLodChange* change = changeOf(staged.lod);
            copied = copied && change != nullptr;
            if (change != nullptr) {
                change->build = staged.value;
            }
        }

        for (const StagedSettings& staged : stagedSettings_) {
            if (staged.target == PolyteTarget) {
                continue;
            }

            StaticMeshLodChange* change = changeOf(staged.target);
            copied = copied && change != nullptr;
            if (change != nullptr) {
                change->reduction = staged.value.reduction;
            }
        }

        if (stagedLodCount_.HasValue()) {
            lodCount = stagedLodCount_.Value().value;
        }
    }

    if (!copied) {
        Warn("apply the changes", ErrorCode::OutOfMemory);
        return false;
    }

    // Polyte 쪽에서 쓸 값이다. 텍스처는 쓰기 전에 연다(패키지 열기는 Borrow 밖). 열지 못하면
    // 아무것도 쓰지 않는다.
    struct PolyteChange {
        bool write = false;
        bool writeMaps = false;
        VirtualGeometrySettings settings{};
        Array<DisplacementEntry> maps;
        Array<ObjectHandle> textures;
    };
    PolyteChange polyte{.write = scope != ApplyScope::Lods && IsPolyteStaged(),
                        .maps = Array<DisplacementEntry>(allocator_),
                        .textures = Array<ObjectHandle>(allocator_)};
    if (polyte.write) {
        polyte.settings = *FindPolyte();
        polyte.writeMaps = displacementStaged_;
    }

    if (polyte.writeMaps) {
        auto opened = polyte.maps.TryAppend(stagedDisplacement_.View());
        if (opened) {
            opened = OpenDisplacementTextures(polyte.maps.View(), polyte.textures);
        }

        if (!opened) {
            Warn("open the textures of the displacement maps", opened.Error());
            return false;
        }
    }

    StringView fields[4];
    usize fieldCount = 0;
    if (lods) {
        fields[fieldCount++] = "sourceLods";
        // 축소 설정을 고치면 baked 원본과 함께 섹션 정보도 바뀔 수 있다(18.2절 1).
        bool writesSections = lodCount.HasValue();
        for (const StaticMeshLodChange& change : changes) {
            writesSections = writesSections || change.reduction.HasValue();
        }

        if (writesSections) {
            fields[fieldCount++] = "sectionInfo";
        }
    }

    if (polyte.write) {
        fields[fieldCount++] = "virtualGeometry";
    }

    if (polyte.writeMaps) {
        fields[fieldCount++] = "displacementMaps";
    }

    writing_ = true;
    const bool applied =
        Edit(Span<const StringView>(fields, fieldCount), "Apply Changes",
             MeshVisitor::CreateLambda([&](const MeshView& view) noexcept -> Result<bool> {
                 StaticMesh& mesh = *view.staticMesh;
                 bool changed = false;
                 if (lods) {
                     auto written = ApplyStaticMeshLodSettings(
                         mesh, {.lodCount = lodCount, .changes = changes.View()});
                     if (!written) {
                         return written;
                     }

                     changed = written.Value();
                 }

                 if (polyte.write &&
                     !AreVirtualGeometrySettingsEqual(mesh.virtualGeometry, polyte.settings)) {
                     mesh.virtualGeometry = polyte.settings;
                     changed = true;
                 }

                 if (polyte.writeMaps) {
                     auto written =
                         WriteDisplacementMaps(mesh, polyte.maps.View(), polyte.textures.View());
                     if (!written) {
                         return written;
                     }

                     changed = changed || written.Value();
                 }

                 return Result<bool>::Success(changed);
             }));
    writing_ = false;
    if (!applied) {
        // 편집이 메시를 되돌렸으므로 모은 값은 남는다.
        ReadMesh(SlotEdit{});
        return false;
    }

    if (lods) {
        ClearStagedLods();
    }

    if (polyte.write) {
        ClearStagedPolyte();
    }

    ReadMesh(SlotEdit{});

    // 메시를 다시 읽지 못했어도 칸은 적용한 값을 보인다.
    if (lods) {
        for (const StaticMeshLodChange& change : changes) {
            if (change.lod >= shape_.lods.Size()) {
                continue;
            }

            LodState& state = shape_.lods[change.lod];
            if (change.build.HasValue()) {
                state.build = change.build.Value();
            }

            if (change.reduction.HasValue()) {
                state.settings.reduction = change.reduction.Value();
            }
        }
    }

    if (polyte.write) {
        shape_.polyte.polyte = polyte.settings;
        if (polyte.writeMaps) {
            shape_.displacement = Move(polyte.maps);
        }
    }

    SyncLodSettings();
    return true;
}

void MeshDetailsLayout::ClearStagedLods() noexcept {
    stagedBuilds_.Clear();
    stagedLodCount_.Reset();
    for (usize index = stagedSettings_.Size(); index-- > 0;) {
        if (stagedSettings_[index].target != PolyteTarget) {
            (void)stagedSettings_.TryRemoveAt(index);
        }
    }
}

void MeshDetailsLayout::ClearStagedPolyte() noexcept {
    ClearStagedDisplacement();
    for (usize index = stagedSettings_.Size(); index-- > 0;) {
        if (stagedSettings_[index].target == PolyteTarget) {
            (void)stagedSettings_.TryRemoveAt(index);
        }
    }
}

void MeshDetailsLayout::SyncApplyButtons() noexcept {
    const bool lods = CanEdit() && IsApplyNeeded(ApplyScope::Lods);
    const auto set = [](const WeakPtr<ui::Button>& weak, bool enabled) noexcept {
        if (const SharedPtr<ui::Button> button = weak.Lock()) {
            button->SetEnabled(enabled);
        }
    };
    set(applyButton_, lods);
    for (const BuildWidgets& widgets : buildWidgets_) {
        set(widgets.apply, lods);
    }

    for (const SettingWidgets& widgets : reductionWidgets_) {
        set(widgets.apply, lods);
    }

    set(polyteWidgets_.apply, CanEdit() && IsApplyNeeded(ApplyScope::Polyte));
}

// ---- 쿠킹 결과와 LOD 머리의 수 ----

void MeshDetailsLayout::SetBuiltLods(Span<const BuiltLod> lods) noexcept {
    builtLods_.Clear();
    if (auto kept = builtLods_.TryAppend(lods); !kept) {
        builtLods_.Clear();
        Warn("keep the built LOD sizes", kept.Error());
    }

    SyncHeaders();
}

void MeshDetailsLayout::SetBuiltLodsCurrent(BuiltLodsCurrent&& current) noexcept {
    builtLodsCurrent_ = Move(current);
}

const MeshDetailsLayout::BuiltLod* MeshDetailsLayout::FindBuiltLod(uint32 lod) const noexcept {
    return builtLods_.Size() == shape_.lods.Size() && lod < builtLods_.Size() ? &builtLods_[lod]
                                                                              : nullptr;
}

Text MeshDetailsLayout::HeaderTrianglesText(uint32 lod) const noexcept {
    if (const BuiltLod* built = FindBuiltLod(lod)) {
        return HeaderTrianglesFormat.Format({{"Count", built->triangles}});
    }

    const LodState& state = shape_.lods[lod];
    return state.hasData && !state.generated
               ? HeaderTrianglesFormat.Format({{"Count", state.triangles}})
               : Text::FromValue(StringView());
}

Text MeshDetailsLayout::HeaderVerticesText(uint32 lod) const noexcept {
    const BuiltLod* built = FindBuiltLod(lod);
    return built != nullptr ? HeaderVerticesFormat.Format({{"Count", built->vertices}})
                            : Text::FromValue(StringView());
}

void MeshDetailsLayout::SyncHeaders() noexcept {
    if (!started_) {
        return;
    }

    const auto bind = [this](const WeakPtr<ui::TextLabel>& weak, const Text& text) noexcept {
        if (const SharedPtr<ui::TextLabel> label = weak.Lock()) {
            if (auto bound = ui::BindPlainLabel(*label, rowUi_.shaper, text, rowUi_.fontSize);
                !bound) {
                Warn("refresh the LOD sizes", bound.Error());
            }
        }
    };
    const usize count = math::Min(headerWidgets_.Size(), shape_.lods.Size());
    for (uint32 lod = 0; lod < count; ++lod) {
        bind(headerWidgets_[lod].triangles, HeaderTrianglesText(lod));
        bind(headerWidgets_[lod].vertices, HeaderVerticesText(lod));
    }
}

void MeshDetailsLayout::SetAutoScreenSize(bool automatic) noexcept {
    if (!started_ || kind_ != MeshEditorKind::Static) {
        return;
    }

    // 고친 뒤 새 결과가 오기 전이면 앞 결과의 크기를 쓰지 않는다.
    Array<float> sizes(allocator_);
    const bool current = !builtLodsCurrent_.IsBound() || builtLodsCurrent_.Execute();
    const Span<const BuiltLod> known = current ? builtLods_.View() : Span<const BuiltLod>();
    for (const BuiltLod& built : known) {
        if (auto added = sizes.TryPushBack(built.screenSize); !added) {
            Warn("turn off Auto Compute LOD Distances", added.Error());
            SyncLodSettings();
            return;
        }
    }

    bool notReady = false;
    const StringView fields[] = {"autoComputeLodScreenSize", "sourceLods"};
    if (Edit(fields, "Set Auto Compute LOD Distances",
             MeshVisitor::CreateLambda([&](const MeshView& view) noexcept {
                 auto set = SetStaticMeshAutoScreenSize(*view.staticMesh, automatic, sizes.View());
                 notReady = !set && set.Error() == ErrorCode::NotReady;
                 return set;
             }))) {
        return;
    }

    if (notReady) {
        ShowMeshNotice(allocator_, window_, Text(SizesNotReadyText));
    }

    // 쓰지 못했으면 누른 체크를 메시 값으로 되돌린다.
    SyncLodSettings();
}

// ---- 행 ----

MeshDetailsLayout::SettingWidgets* MeshDetailsLayout::FindSettingWidgets(uint32 target) noexcept {
    if (target == PolyteTarget) {
        return &polyteWidgets_;
    }

    return target < reductionWidgets_.Size() ? &reductionWidgets_[target] : nullptr;
}

MeshDetailsLayout::SettingRange
MeshDetailsLayout::RangeOf(uint32 target, const MeshSettingRow& row) const noexcept {
    SettingRange range;
    const FieldSchema* field = FindMeshSettingField(GroupOf(target), row);
    if (field != nullptr && field->editor != nullptr) {
        range.low = FieldLimit(field->editor->min);
        range.high = FieldLimit(field->editor->max);
        if (range.low.HasValue()) {
            range.low = range.low.Value() * row.scale;
        }

        if (range.high.HasValue()) {
            range.high = range.high.Value() * row.scale;
        }
    }

    // 자기 원본이 있으면 자기를 줄일 수 있고, 없으면 앞 LOD만 줄인다(원본 없는 LOD 0에는 묶음이
    // 없다).
    if (target < shape_.lods.Size() && row.field == BaseLodField) {
        const bool own = shape_.lods[target].hasSource;
        range.high = static_cast<double>(own || target == 0 ? target : target - 1);
    }

    return range;
}

double MeshDetailsLayout::BoxSetting(uint32 target, const MeshSettingRow& row,
                                     const MeshSettingValues& values) const noexcept {
    const SettingRange range = RangeOf(target, row);
    double shown = ShownMeshSetting(row, values);
    if (range.low.HasValue()) {
        shown = math::Max(shown, range.low.Value());
    }

    return range.high.HasValue() ? math::Min(shown, range.high.Value()) : shown;
}

usize MeshDetailsLayout::SettingRowCount(uint32 target) const noexcept {
    const MeshSettingValues* now = FindSettings(target);
    if (now == nullptr) {
        return 0;
    }

    usize count = HasApplyRow(target) ? 1 : 0;
    for (const MeshSettingRow& row : MeshSettingRows(GroupOf(target))) {
        count += IsMeshSettingShown(row, *now) ? 1 : 0;
    }

    return count + (ShowsVoxelNotice(GroupOf(target), *now) ? 1 : 0);
}

Result<void> MeshDetailsLayout::AppendSettingRows(uint32 target,
                                                  Array<InspectorCustomRow>& rows) noexcept {
    const MeshSettingValues* now = FindSettings(target);
    SettingWidgets* widgets = FindSettingWidgets(target);
    if (now == nullptr || widgets == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const MeshSettingGroup group = GroupOf(target);
    const WeakPtr<MeshDetailsLayout> weak = WeakFromThis();
    *widgets = SettingWidgets{};
    widgets->shown = *now;
    widgets->layout = SettingLayoutOf(group, *now);
    widgets->built = true;
    const Span<const MeshSettingRow> table = MeshSettingRows(group);
    for (usize index = 0; index < table.Size(); ++index) {
        const MeshSettingRow& setting = table[index];
        if (!IsMeshSettingShown(setting, *now)) {
            continue;
        }

        const FieldSchema* field = FindMeshSettingField(group, setting);
        if (field == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        auto name = FieldDisplayName(MeshSettingSchema(group), *field);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        InspectorCustomRow row;
        row.tag = setting.field;
        row.name = Move(name.Value());
        if (setting.toolTip != nullptr) {
            row.toolTip = Text(*setting.toolTip);
        }

        const bool needsPolyte =
            group == MeshSettingGroup::Polyte && setting.field != PolyteEnabledField;
        row.enabled = Delegate<bool()>::CreateLambda([weak, needsPolyte, target]() noexcept {
            const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
            return layout && !layout->IsLodLocked(target) &&
                   (needsPolyte ? layout->CanEditPolyte() : layout->CanEdit());
        });
        row.makeValue =
            InspectorRowFactory::CreateLambda([weak, target, index](Allocator& allocator) noexcept {
                const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
                return layout ? layout->MakeSettingCell(allocator, target, index)
                              : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
            });
        if (auto added = rows.TryPushBack(Move(row)); !added) {
            return added;
        }
    }

    if (ShowsVoxelNotice(group, *now)) {
        InspectorCustomRow notice;
        notice.tag = "VoxelNotice";
        notice.name = Text(VoxelNoticeText);
        notice.makeWholeRow =
            InspectorRowFactory::CreateLambda([weak](Allocator& allocator) noexcept {
                using ElementResult = Result<SharedPtr<ui::Element>>;
                const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
                if (!layout) {
                    return ElementResult::Failure(ErrorCode::NotReady);
                }

                const InspectorRowUi& ui = layout->rowUi_;
                auto label =
                    ui::MakePlainLabel(allocator, ui.shaper, Text(VoxelNoticeText), ui.fontSize);
                if (!label) {
                    return ElementResult::Failure(label.Error());
                }

                // 좁은 패널에서는 끝을 줄이고 전체 글을 툴팁으로 보인다.
                auto ellipsis =
                    ui::EnableEllipsis(*label.Value(), allocator, ui.shaper, ui.fontSize);
                return ellipsis ? ElementResult::Success(label.Value())
                                : ElementResult::Failure(ellipsis.Error());
            });
        if (auto added = rows.TryPushBack(Move(notice)); !added) {
            return added;
        }
    }

    if (!HasApplyRow(target)) {
        return Result<void>::Success();
    }

    return rows.TryPushBack(target == PolyteTarget ? MakeApplyRow(ApplyPlace::Polyte, 0)
                                                   : MakeApplyRow(ApplyPlace::Reduction, target));
}

Result<void> MeshDetailsLayout::AddReductionGroup(InspectorLayoutBuilder& layout,
                                                  StringView category, uint32 lod) noexcept {
    Array<InspectorCustomRow> rows(allocator_);
    if (auto made = AppendSettingRows(lod, rows); !made) {
        return made;
    }

    InspectorCustomGroup group;
    group.tag = "ReductionSettings";
    group.name = Text(ReductionGroupText);
    group.filterText = Text(ReductionGroupText);
    group.initiallyCollapsed = true;
    group.rows = Span<InspectorCustomRow>(rows.Data(), rows.Size());
    return layout.AddCustomGroup(category, Move(group));
}

Result<void> MeshDetailsLayout::AddPolyteCategory(InspectorLayoutBuilder& layout,
                                                  usize& rowsLeft) noexcept {
    polyteWidgets_ = SettingWidgets{};
    displacementWidgets_.Reset();
    const usize needed = SettingRowCount(PolyteTarget) + DisplacementRowCount();
    const usize maps = FindDisplacementMaps().Size();
    if (rowsLeft < needed || maps > MaxDisplacementMaps) {
        Log::Warning(LogEditorMesh,
                     "The mesh details show the plain Polyte settings: the panel has {Room} rows "
                     "left and the mesh has {Maps} displacement maps",
                     rowsLeft, maps);
        return Result<void>::Success();
    }

    rowsLeft -= needed;
    for (const StringView field : {StringView("virtualGeometry"), StringView("displacementMaps")}) {
        if (auto hidden = layout.HideField(field); !hidden) {
            return hidden;
        }
    }

    if (auto edited = layout.EditCategory(PolyteCategory, InspectorCategoryPriority::Important,
                                          Text(PolyteCategoryText));
        !edited) {
        return edited;
    }

    Array<InspectorCustomRow> rows(allocator_);
    if (auto made = AppendSettingRows(PolyteTarget, rows); !made) {
        return made;
    }

    for (InspectorCustomRow& row : rows) {
        const bool mapsNext = row.tag == DisplacementUvField;
        if (auto added = layout.AddCustomRow(PolyteCategory, Move(row)); !added) {
            return added;
        }

        if (mapsNext) {
            if (auto added = AddDisplacementGroups(layout, PolyteCategory); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

// ---- 칸 ----

Result<SharedPtr<ui::Element>>
MeshDetailsLayout::MakeSettingCell(Allocator& allocator, uint32 target, usize row) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    const MeshSettingValues* now = started_ ? FindSettings(target) : nullptr;
    SettingWidgets* widgets = FindSettingWidgets(target);
    const Span<const MeshSettingRow> rows = MeshSettingRows(GroupOf(target));
    if (now == nullptr || widgets == nullptr || row >= rows.Size()) {
        return ElementResult::Failure(started_ ? ErrorCode::InvalidArgument : ErrorCode::NotReady);
    }

    // 새 칸은 지금 값으로 만든다. 다른 칸도 이 값으로 맞춰져 있다.
    widgets->shown = *now;
    switch (rows[row].kind) {
    case MeshSettingRow::Kind::Check:
        return MakeSettingCheck(allocator, target, row);
    case MeshSettingRow::Kind::Number:
        return MakeSettingNumber(allocator, target, row);
    case MeshSettingRow::Kind::Choice:
        break;
    }

    return MakeSettingChoice(allocator, target, row);
}

Result<SharedPtr<ui::Element>>
MeshDetailsLayout::MakeSettingCheck(Allocator& allocator, uint32 target, usize row) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    const MeshSettingRow& setting = MeshSettingRows(GroupOf(target))[row];
    auto check = SharedPtr<ui::CheckBox>::TryMake(allocator, allocator);
    if (!check) {
        return ElementResult::Failure(check.Error());
    }

    if (auto set =
            check.Value()->SetState(SettingCheckState(setting.get(*FindSettings(target)) != 0.0));
        !set) {
        return ElementResult::Failure(set.Error());
    }

    check.Value()->SetOnChanged(Delegate<void(ui::CheckState)>::CreateLambda(
        [weak = WeakFromThis(), own = WeakPtr<ui::CheckBox>(check.Value()), target,
         row](ui::CheckState state) noexcept {
            const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
            SettingWidgets* widgets = layout ? layout->FindSettingWidgets(target) : nullptr;
            // 다시 짓기 전의 칸은 다른 LOD를 가리킬 수 있다.
            const SharedPtr<ui::CheckBox> live =
                widgets != nullptr ? widgets->checks[row].Lock() : SharedPtr<ui::CheckBox>();
            if (live && live == own.Lock()) {
                layout->CommitSetting(target, row, state == ui::CheckState::Checked ? 1.0 : 0.0);
            }
        }));
    FindSettingWidgets(target)->checks[row] = check.Value();
    return ElementResult::Success(check.Value());
}

Result<SharedPtr<ui::Element>>
MeshDetailsLayout::MakeSettingNumber(Allocator& allocator, uint32 target, usize row) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    const MeshSettingRow& setting = MeshSettingRows(GroupOf(target))[row];
    auto box = SharedPtr<ui::NumericEntryBox>::TryMake(allocator, allocator, rowUi_.shaper,
                                                       rowUi_.platform);
    if (!box) {
        return ElementResult::Failure(box.Error());
    }

    const SettingRange range = RangeOf(target, setting);
    ui::NumericEntryBox& entry = *box.Value();
    auto made = entry.Initialize(rowUi_.fontSize, true);
    if (made) {
        made = entry.SetNumericKind(setting.number);
    }

    if (made) {
        made = entry.SetValueRange(range.low, range.high);
    }

    if (made) {
        made = entry.SetSliderRange(range.low, range.high);
    }

    if (made) {
        made = entry.SetValue(BoxSetting(target, setting, *FindSettings(target)));
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    const WeakPtr<MeshDetailsLayout> weak = WeakFromThis();
    const WeakPtr<ui::NumericEntryBox> own(box.Value());
    // 끄는 동안의 값도 모은다(UE OnValueChanged).
    entry.SetOnValueChanged(
        Delegate<void(double)>::CreateLambda([weak, own, target, row](double value) noexcept {
            if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
                layout->CommitSettingNumber(target, row, own, value);
            }
        }));
    entry.SetOnValueCommitted(Delegate<void(double, ui::SpinCommitReason)>::CreateLambda(
        [weak, own, target, row](double value, ui::SpinCommitReason) noexcept {
            if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
                layout->CommitSettingNumber(target, row, own, value);
            }
        }));
    FindSettingWidgets(target)->numbers[row] = box.Value();
    return ElementResult::Success(box.Value());
}

Result<SharedPtr<ui::Element>>
MeshDetailsLayout::MakeSettingChoice(Allocator& allocator, uint32 target, usize row) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    const MeshSettingRow& setting = MeshSettingRows(GroupOf(target))[row];
    auto list = SharedPtr<ChoiceList>::TryMake(allocator, allocator);
    auto combo = SharedPtr<ui::TextComboBox>::TryMake(allocator, allocator, rowUi_.shaper);
    if (!list || !combo) {
        return ElementResult::Failure(!list ? list.Error() : combo.Error());
    }

    Array<MeshSettingChoice>& items = list.Value()->items;
    auto made = setting.choices(items);

    // 콤보는 글자로 항목을 가린다. 보이는 글은 labelFor가 준다.
    Array<String> names(allocator_);
    Array<StringView> options(allocator_);
    for (usize index = 0; made && index < items.Size(); ++index) {
        StringBuilder<> number(allocator_);
        String name(allocator_);
        made = number.TryAppendFormat("{}", index);
        if (made) {
            made = name.TryAssign(number.View());
        }

        if (made) {
            made = names.TryPushBack(Move(name));
        }
    }

    for (usize index = 0; made && index < names.Size(); ++index) {
        made = options.TryPushBack(names[index].View());
    }

    if (made) {
        made = combo.Value()->Initialize(
            {.options = options.View(),
             .selected = FindMeshSettingChoice(items.View(), setting.get(*FindSettings(target))),
             .fontSize = rowUi_.fontSize,
             .onSelectionChanged = ui::TextComboBox::SelectionHandler::CreateLambda(
                 [weak = WeakFromThis(), own = WeakPtr<ui::TextComboBox>(combo.Value()),
                  target = target, row = static_cast<uint32>(row)](int32 index, StringView,
                                                                   ui::SelectionCause) noexcept {
                     const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
                     SettingWidgets* widgets =
                         layout ? layout->FindSettingWidgets(target) : nullptr;
                     const SharedPtr<ui::TextComboBox> live = widgets != nullptr
                                                                  ? widgets->choices[row].Lock()
                                                                  : SharedPtr<ui::TextComboBox>();
                     if (index >= 0 && live && live == own.Lock()) {
                         layout->CommitSettingChoice(target, row, index);
                     }
                 }),
             .labelFor = ui::TextComboBox::LabelFactory::CreateLambda(
                 [list = list.Value()](usize index) noexcept {
                     return index < list->items.Size() ? list->items[index].label.Clone() : Text();
                 })});
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    FindSettingWidgets(target)->choices[row] = combo.Value();
    return ElementResult::Success(combo.Value());
}

void MeshDetailsLayout::CommitSetting(uint32 target, usize row, double shown) noexcept {
    const MeshSettingValues* now = started_ ? FindSettings(target) : nullptr;
    if (now == nullptr) {
        return;
    }

    MeshSettingValues next = *now;
    StoreMeshSetting(MeshSettingRows(GroupOf(target))[row], next, shown);
    if (!StageSettings(target, next)) {
        SyncSettings(target);
    }
}

void MeshDetailsLayout::CommitSettingNumber(uint32 target, usize row,
                                            const WeakPtr<ui::NumericEntryBox>& box,
                                            double value) noexcept {
    const MeshSettingValues* now = started_ ? FindSettings(target) : nullptr;
    SettingWidgets* widgets = FindSettingWidgets(target);
    if (now == nullptr || widgets == nullptr) {
        return;
    }

    const SharedPtr<ui::NumericEntryBox> live = widgets->numbers[row].Lock();
    if (!live || !(live == box.Lock())) {
        return;
    }

    // 고치지 않은 글의 확정은 편집이 아니다.
    const MeshSettingRow& setting = MeshSettingRows(GroupOf(target))[row];
    if (!ShowsSameNumber(BoxSetting(target, setting, *now), value, setting.number, allocator_)) {
        CommitSetting(target, row, value);
    }
}

void MeshDetailsLayout::CommitSettingChoice(uint32 target, usize row, int32 index) noexcept {
    const MeshSettingValues* now = started_ ? FindSettings(target) : nullptr;
    if (now == nullptr) {
        return;
    }

    const MeshSettingRow& setting = MeshSettingRows(GroupOf(target))[row];
    Array<MeshSettingChoice> items(allocator_);
    if (auto listed = setting.choices(items); !listed) {
        Warn("read the setting choices", listed.Error());
        SyncSettings(target);
        return;
    }

    // 값에 맞춘 고름이다. 목록에 없는 저장 값은 고르기 전까지 그대로다.
    if (static_cast<usize>(index) < items.Size() &&
        index != FindMeshSettingChoice(items.View(), setting.get(*now))) {
        CommitSetting(target, row, items[static_cast<usize>(index)].value);
    }
}

void MeshDetailsLayout::CommitLodCount(const WeakPtr<ui::NumericEntryBox>& box,
                                       double value) noexcept {
    const SharedPtr<ui::NumericEntryBox> live = lodCountBox_.Lock();
    if (!started_ || !live || !(live == box.Lock()) || value < 1.0 ||
        value == static_cast<double>(ShownLodCount())) {
        return;
    }

    if (!StageLodCount(static_cast<uint32>(value))) {
        SyncLodSettings();
    }
}

void MeshDetailsLayout::SyncSettings(uint32 target) noexcept {
    const MeshSettingValues* now = FindSettings(target);
    SettingWidgets* widgets = FindSettingWidgets(target);
    if (now == nullptr || widgets == nullptr || !widgets->built) {
        return;
    }

    Result<void> made = Result<void>::Success();
    const auto keep = [&made](Result<void> next) noexcept {
        if (made && !next) {
            made = Move(next);
        }
    };
    const MeshSettingGroup group = GroupOf(target);
    const Span<const MeshSettingRow> rows = MeshSettingRows(group);
    for (usize row = 0; row < rows.Size(); ++row) {
        const MeshSettingRow& setting = rows[row];
        if (const SharedPtr<ui::CheckBox> check = widgets->checks[row].Lock()) {
            keep(check->SetState(SettingCheckState(setting.get(*now) != 0.0)));
        } else if (const SharedPtr<ui::NumericEntryBox> box = widgets->numbers[row].Lock()) {
            keep(ShowNumber(*box, setting.number, BoxSetting(target, setting, widgets->shown),
                            BoxSetting(target, setting, *now), allocator_));
        } else if (const SharedPtr<ui::TextComboBox> combo = widgets->choices[row].Lock()) {
            Array<MeshSettingChoice> items(allocator_);
            keep(setting.choices(items));
            const int32 index = FindMeshSettingChoice(items.View(), setting.get(*now));
            if (made && index != combo->SelectedIndex()) {
                keep(combo->Select(index));
            }
        }
    }

    widgets->shown = *now;
    if (!made) {
        Warn("refresh the mesh settings", made.Error());
    }

    // 보이거나 켜지는 행이 달라졌으면 다시 짓는다. 모은 값은 남는다.
    const uint32 layout = SettingLayoutOf(group, *now);
    if (layout != widgets->layout) {
        widgets->layout = layout;
        refresh_.Request();
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
