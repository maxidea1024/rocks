#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditorMeshLog.h"
#include "MeshDetailsLayout.h"
#include "MeshDetailsStoredGroupNames.h"
#include "MeshFileImport.h"
#include "Extensions/MeshEditorExtensions.h"

#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Inspector/InspectorLayoutBuilder.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSourceLod.h>
#include <MeshTools/SkeletalMeshLodEditing.h>
#include <Object/ObjectRegistry.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/WrapStack.h>

// 스킨 메시의 LOD Settings 행, LOD 단추 행, LOD 설정 쓰기다(Docs/Design/MeshEditor 19.5·19.6절 — UE
// FPersonaMeshDetails::CustomizeLODSettingsCategories, SSkeletalLODActions).
namespace rocks::editor {

namespace {

constexpr TextLiteral LodButtonsText = Loc("MeshEditor.Details.LodButtons.Name", "LOD Actions");
constexpr TextLiteral RemoveThisLodText =
    Loc("MeshEditor.Details.LodButtons.RemoveLod", "Remove this LOD");
constexpr TextLiteral RemoveGeometryText =
    Loc("MeshEditor.Details.LodButtons.RemoveGeometry", "Remove Geometry");
constexpr TextLiteral RemoveGeometryToolTipText =
    Loc("MeshEditor.Details.LodButtons.RemoveGeometryToolTip",
        "Remove the geometry stored on this LOD. The LOD will instead be automatically generated, "
        "based on another LOD.");

// 단추 사이와 줄 사이 간격이다.
constexpr float LodButtonGap = 4.0f;
// 축소기가 있을 때 LOD Import 뒤에 더하는 행 수다(Number of LODs, Apply Changes).
constexpr usize ReductionSettingRows = 2;
// 늘 있는 행 수다(LOD Import, LOD Settings, Minimum LOD).
constexpr usize FixedSettingRows = 3;
// LOD 하나의 원본 자리 수다(source, bakedSource).
constexpr usize SourcesPerLod = 2;

} // namespace

// ---- 쓰기 ----

Result<void> MeshDetailsLayout::ReadStoredGroupNames(StoredGroupNames& out) noexcept {
    // 원본 열기는 Borrow 밖이다.
    Array<const MeshSourceData*> sources(allocator_);
    auto listed = VisitMesh(
        false, MeshVisitor::CreateLambda([&sources](const MeshView& view) noexcept -> Result<bool> {
            for (const SkeletalMeshSourceLod& lod : view.skeletalMesh->sourceLods) {
                if (!sources.TryPushBack(lod.hasSource ? &lod.source : nullptr) ||
                    !sources.TryPushBack(lod.hasBakedSource ? &lod.bakedSource : nullptr)) {
                    return Result<bool>::Failure(ErrorCode::OutOfMemory);
                }
            }

            return Result<bool>::Success(false);
        }));
    if (!listed) {
        return Result<void>::Failure(listed.Error());
    }

    for (usize index = 0; index < sources.Size(); ++index) {
        Array<String> names(allocator_);
        if (sources[index] != nullptr) {
            auto key = KeyOf(*sources[index]);
            if (!key) {
                return Result<void>::Failure(key.Error());
            }

            const LodNames* known = nullptr;
            for (const LodNames& one : lodNames_) {
                if (one.loaded && one.key.SameContent(key.Value())) {
                    known = &one;
                }
            }

            Result<void> read = Result<void>::Success();
            if (known == nullptr) {
                read = LoadGroupNames(*sources[index], names);
            } else {
                // 읽지 못한 원본은 이름이 비어 있다(Warning은 그때 남겼다).
                for (const String& name : known->names) {
                    String copy(allocator_);
                    if (read && (!copy.TryAssign(name.View()) || !names.TryPushBack(Move(copy)))) {
                        read = Result<void>::Failure(ErrorCode::OutOfMemory);
                    }
                }
            }

            if (!read) {
                if (read.Error() == ErrorCode::OutOfMemory || read.Error() == ErrorCode::NotReady) {
                    return read;
                }

                Log::Warning(LogEditorMesh,
                             "The sections of LOD {Lod} are matched by number because its source "
                             "could not be read: {Error}",
                             index / SourcesPerLod, ErrorCodeName(read.Error()));
                names.Clear();
            }
        }

        if (!out.names.TryPushBack(Move(names))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    // 이름이 자리를 잡은 뒤에 그 글을 가리킨다.
    for (const Array<String>& names : out.names) {
        Array<StringView> views(allocator_);
        if (auto viewed = ViewNames(names.View(), views); !viewed) {
            return viewed;
        }

        if (!out.views.TryPushBack(Move(views))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    for (usize index = 0; index < out.views.Size(); index += SourcesPerLod) {
        if (!out.lods.TryPushBack(
                {.source = out.views[index].View(), .bakedSource = out.views[index + 1].View()})) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

bool MeshDetailsLayout::EditSkeletalLods(StringView title, const SkeletalLodWrite& write,
                                         Span<const StringView> extraFields) noexcept {
    StoredGroupNames groups(allocator_);
    if (auto read = ReadStoredGroupNames(groups); !read) {
        Warn("read the sections of the LODs", read.Error());
        return false;
    }

    // 천은 LOD마다 lodMap 칸과 바인딩을 가진다. 천이 없으면 고칠 것도 없다.
    Array<StringView> fields(allocator_);
    bool listed = fields.TryPushBack("sourceLods") && fields.TryPushBack("sectionInfo") &&
                  fields.TryAppend(extraFields);
    if (listed && !shape_.cloths.IsEmpty()) {
        listed = fields.TryPushBack("clothing").IsOk();
    }

    if (!listed) {
        Warn("change the LODs", ErrorCode::OutOfMemory);
        return false;
    }

    Array<LostClothBinding> lost(allocator_);
    Array<Name> lostNames(allocator_);
    // 편집의 알림이 창을 닫을 수 있으므로 쓴 뒤에 볼 것은 미리 얻는다.
    NamePool& names = *document_->History().Registry().Names();
    if (!Edit(fields.View(), title,
              MeshVisitor::CreateLambda([&](const MeshView& view) noexcept -> Result<bool> {
                  auto written = write.Execute(*view.skeletalMesh, groups.lods.View(), lost);
                  if (!written) {
                      return written;
                  }

                  for (const LostClothBinding& binding : lost) {
                      if (!lostNames.TryPushBack(view.skeletalMesh->clothing[binding.cloth].name)) {
                          return Result<bool>::Failure(ErrorCode::OutOfMemory);
                      }
                  }

                  return written;
              }))) {
        return false;
    }

    for (usize index = 0; index < lost.Size(); ++index) {
        WarnUnboundCloth(allocator_, names, lostNames[index], lost[index].lod);
    }

    return true;
}

bool MeshDetailsLayout::ApplySkeletalChanges() noexcept {
    if (extensions_ != nullptr && !extensions_->BeforeMeshEdit("Apply Changes")) {
        return false;
    }

    Array<SkeletalMeshLodChange> changes(allocator_);
    for (const StagedSettings& staged : stagedSettings_) {
        SkeletalMeshLodChange change;
        change.lod = staged.target;
        change.reduction = staged.value.skeletalReduction;
        if (!changes.TryPushBack(change)) {
            Warn("apply the changes", ErrorCode::OutOfMemory);
            return false;
        }
    }

    Optional<uint32> lodCount;
    if (stagedLodCount_.HasValue()) {
        lodCount = stagedLodCount_.Value().value;
    }

    writing_ = true;
    const bool applied = EditSkeletalLods(
        "Apply Changes",
        SkeletalLodWrite::CreateLambda([&](SkeletalMesh& mesh,
                                           Span<const SkeletalLodGroupNames> groups,
                                           Array<LostClothBinding>& lost) noexcept {
            return ApplySkeletalMeshLodSettings(
                mesh, {.lodCount = lodCount, .changes = changes.View(), .groups = groups}, lost);
        }));
    writing_ = false;
    if (!applied) {
        // 편집이 메시를 되돌렸으므로 모은 값은 남는다.
        ReadMesh(SlotEdit{});
        return false;
    }

    ClearStagedLods();
    ReadMesh(SlotEdit{});

    // 메시를 다시 읽지 못했어도 칸은 적용한 값을 보인다.
    for (const SkeletalMeshLodChange& change : changes) {
        if (change.lod < shape_.lods.Size()) {
            shape_.lods[change.lod].settings.skeletalReduction = change.reduction;
        }
    }

    SyncLodSettings();
    return true;
}

// ---- LOD Settings 범주 ----

Result<void> MeshDetailsLayout::AddSkeletalLodSettings(InspectorLayoutBuilder& layout,
                                                       usize& rowsLeft) noexcept {
    // 기본 행은 에셋이 정하는 값도 고치게 하므로 자리가 모자라도 숨긴다.
    if (auto hidden = HideLodSettingsFields(layout); !hidden) {
        return hidden;
    }

    const usize needed = FixedSettingRows + (reductionAvailable_ ? ReductionSettingRows : 0);
    if (rowsLeft < needed) {
        Log::Warning(LogEditorMesh,
                     "The mesh details cannot show LOD Import and the other LOD settings: the "
                     "panel has {Room} rows left",
                     rowsLeft);
        return Result<void>::Success();
    }

    rowsLeft -= needed;
    auto added = EditLodSettingsCategory(layout, InspectorCategoryPriority::Default);
    if (added) {
        added = layout.AddCustomRow(LodSettingsCategory, MakeLodImportRow());
    }

    if (added && reductionAvailable_) {
        added = layout.AddCustomRow(LodSettingsCategory, MakeLodCountRow());
        if (added) {
            added =
                layout.AddCustomRow(LodSettingsCategory, MakeApplyRow(ApplyPlace::LodSettings, 0));
        }
    }

    return added ? AddLodSettingsAssetRows(layout) : Move(added);
}

// ---- LOD 단추 행 ----

bool MeshDetailsLayout::HasLodButtons(uint32 lod) const noexcept {
    // 기본 메시는 지우지 못하고, 다시 가져오기는 툴바가 맡는다(10.14절 6).
    return kind_ == MeshEditorKind::Skeletal && (lod > 0 || shape_.lods[lod].showsReduction);
}

InspectorCustomRow MeshDetailsLayout::MakeLodButtonsRow(uint32 lod) noexcept {
    const WeakPtr<MeshDetailsLayout> weak = WeakFromThis();
    InspectorCustomRow row = MakeButtonRow("LODButtons", Text(LodButtonsText));
    row.enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
        const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
        return layout && layout->CanEdit();
    });
    row.makeValue = InspectorRowFactory::CreateLambda([weak, lod](Allocator& allocator) noexcept {
        const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
        return layout ? layout->MakeLodButtonsCell(allocator, lod)
                      : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
    });
    return row;
}

Result<SharedPtr<ui::Element>> MeshDetailsLayout::MakeLodButtonsCell(Allocator& allocator,
                                                                     uint32 lod) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    if (!started_ || lod >= shape_.lods.Size() || lod >= buildWidgets_.Size()) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    auto line = SharedPtr<ui::WrapStack>::TryMake(allocator, allocator);
    if (!line) {
        return ElementResult::Failure(line.Error());
    }

    line.Value()->SetUseAllottedSize(true);
    auto made = line.Value()->SetSpacing({LodButtonGap, LodButtonGap});
    if (made && shape_.lods[lod].showsReduction) {
        auto apply = MakeApplyCell(allocator, ApplyPlace::Reduction, lod);
        made = apply ? line.Value()->TryAddSlot(apply.Value(), {})
                     : Result<void>::Failure(apply.Error());
    }

    if (made && lod > 0) {
        auto remove =
            MakeRemovalButton(allocator, LodRemoval::Lod, lod, RemoveThisLodText, nullptr);
        auto geometry = MakeRemovalButton(allocator, LodRemoval::Geometry, lod, RemoveGeometryText,
                                          &RemoveGeometryToolTipText);
        if (!remove || !geometry) {
            return ElementResult::Failure(!remove ? remove.Error() : geometry.Error());
        }

        // 형상이 생기거나 없어지면 행을 다시 지으므로 켜짐은 지을 때 정한다.
        geometry.Value().button->SetEnabled(reductionAvailable_ && shape_.lods[lod].hasGeometry);
        made = line.Value()->TryAddSlot(remove.Value().holder, {});
        if (made) {
            made = line.Value()->TryAddSlot(geometry.Value().holder, {});
        }

        if (made) {
            made = AddReimportButtons(allocator, *line.Value(), lod);
        }
    }

    return made ? ElementResult::Success(line.Value()) : ElementResult::Failure(made.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
