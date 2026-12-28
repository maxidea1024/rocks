#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditorMeshLog.h"
#include "MeshDetailsLayout.h"
#include "MeshLodImport.h"

#include <EditorBackend/Documents/EditDocument.h>
#include <Inspector/InspectorLayoutBuilder.h>

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Localization/Loc.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <MeshTools/StaticMeshLodGroup.h>
#include <TargetProfiles/TargetProfile.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Controls/TextComboBox.h>

// 정적 메시의 LOD Group 콤보와 두 물음이다(Docs/Design/MeshAnimationAssets 5.8.4절 — UE
// FLevelOfDetailSettingsLayout::OnLODGroupChanged·OnImportLOD). 그룹의 값은 창이 준 호스트
// 프로파일의 것이다.
namespace rocks::editor {

namespace {

namespace mesh_details_lod_group_file {

constexpr TextLiteral LodGroupText = Loc("MeshEditor.Details.LodSettings.LodGroup", "LOD Group");
constexpr TextLiteral NoGroupText = Loc("MeshEditor.Details.LodSettings.NoLodGroup", "None");
constexpr TextLiteral ChangeGroupQuestionText =
    Loc("MeshEditor.Details.LodSettings.ChangeLodGroupQuestion",
        "Changing LOD group will overwrite the current settings with the defaults from LOD group "
        "''{Group}''. Do you wish to continue?");
constexpr TextLiteral ImportOverGroupQuestionText =
    Loc("MeshEditor.Details.LodImport.LodGroupQuestion",
        "This static mesh uses the LOD group \"{Group}\", which controls LOD {Lod}. Continuing "
        "resets the LOD group to None and imports the selected file.");

// 콤보의 첫 항목이다. 그룹 이름은 비울 수 없으므로 겹치지 않는다.
constexpr StringView NoGroupOption = "";
constexpr StringView SetGroupTitle = "Set LOD Group";

} // namespace mesh_details_lod_group_file

} // namespace

using namespace mesh_details_lod_group_file;

// ---- 그룹 테이블 ----

const TargetProfile* MeshDetailsLayout::HostProfile() noexcept {
    // 설정 파일을 읽는 일이라 창마다 한 번만 한다. 실패의 까닭은 읽은 쪽이 로그에 남긴다.
    if (profileAsked_ || !profileReader_.IsBound()) {
        return profile_.Get();
    }

    profileAsked_ = true;
    auto made = UniquePtr<TargetProfile>::TryMake(allocator_, allocator_);
    if (!made) {
        Warn("read the LOD groups", made.Error());
        return nullptr;
    }

    if (auto read = profileReader_.Execute(*made.Value()); !read) {
        Warn("read the LOD groups", read.Error());
        return nullptr;
    }

    profile_ = Move(made.Value());
    return profile_.Get();
}

Result<void> MeshDetailsLayout::ReadLodGroup(String& out) const noexcept {
    out.Clear();
    if (shape_.lodGroup.IsNone()) {
        return Result<void>::Success();
    }

    NamePool* pool = document_->History().Registry().Names();
    if (pool == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto lease = pool->Acquire(shape_.lodGroup);
    return lease ? out.TryAssign(lease.Value().View()) : Result<void>::Failure(lease.Error());
}

// ---- 콤보 ----

Result<void> MeshDetailsLayout::ListLodGroups(StringView current,
                                              Array<StringView>& options) noexcept {
    if (auto added = options.TryPushBack(NoGroupOption); !added) {
        return added;
    }

    const TargetProfile* profile = HostProfile();
    const MeshLodGroup* known = profile != nullptr ? FindMeshLodGroup(*profile, current) : nullptr;
    if (profile != nullptr) {
        for (const auto& entry : profile->meshLodGroups) {
            // 메시의 이름과 대소문자만 다르면 메시의 것을 보인다(콤보는 글자로 항목을 가린다).
            const StringView name = &entry.value == known ? current : entry.key.View();
            if (auto added = options.TryPushBack(name); !added) {
                return added;
            }
        }
    }

    // 테이블에 없는 이름도 그대로 보인다. 다른 그룹이나 None을 고를 때까지 메시에 남는다.
    if (known == nullptr && !current.IsEmpty()) {
        if (auto added = options.TryPushBack(current); !added) {
            return added;
        }
    }

    const usize groups = options.Size() - 1;
    algo::Sort(options.View().Slice(1, groups), [](StringView left, StringView right) noexcept {
        return CompareIgnoringAsciiCase(left, right) < 0;
    });
    return Result<void>::Success();
}

InspectorCustomRow MeshDetailsLayout::MakeLodGroupRow() noexcept {
    const WeakPtr<MeshDetailsLayout> weak = WeakFromThis();
    // 필드를 잇지 않는다. 필드의 되돌리기와 붙여넣기는 이름만 써서 그룹의 기본값이 빠진다.
    InspectorCustomRow row;
    row.tag = "LODGroup";
    row.name = Text(LodGroupText);
    row.enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
        const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
        return layout && layout->CanEdit();
    });
    row.makeValue = InspectorRowFactory::CreateLambda([weak](Allocator& allocator) noexcept {
        const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
        return layout ? layout->MakeLodGroupCombo(allocator)
                      : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
    });
    return row;
}

Result<SharedPtr<ui::Element>> MeshDetailsLayout::MakeLodGroupCombo(Allocator& allocator) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    if (!started_) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    auto combo = SharedPtr<ui::TextComboBox>::TryMake(allocator, allocator, rowUi_.shaper);
    if (!combo) {
        return ElementResult::Failure(combo.Error());
    }

    String current(allocator_);
    Array<StringView> options(allocator_);
    auto made = ReadLodGroup(current);
    if (made) {
        made = ListLodGroups(current.View(), options);
    }

    // 이름을 바꾸지 않고 보인다(UE — 표시 이름은 임포트 설정이 쓴다).
    const ui::TextComboBox* names = combo.Value().Get();
    if (made) {
        made = combo.Value()->Initialize(
            {.options = options.View(),
             .selected = IndexOfLodGroup(options.View(), current.View()),
             .fontSize = rowUi_.fontSize,
             .onSelectionChanged = ui::TextComboBox::SelectionHandler::CreateLambda(
                 [weak = WeakFromThis(), own = WeakPtr<ui::TextComboBox>(combo.Value())](
                     int32 index, StringView name, ui::SelectionCause) noexcept {
                     const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
                     const SharedPtr<ui::TextComboBox> live =
                         layout ? layout->lodGroupCombo_.Lock() : SharedPtr<ui::TextComboBox>();
                     if (index >= 0 && live && live == own.Lock()) {
                         layout->ChooseLodGroup(name);
                     }
                 }),
             .labelFor =
                 ui::TextComboBox::LabelFactory::CreateLambda([names](usize index) noexcept {
                     return index == 0 ? Text(NoGroupText)
                                       : Text::FromValue(names->OptionAt(index));
                 })});
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    lodGroupCombo_ = combo.Value();
    return ElementResult::Success(combo.Value());
}

int32 MeshDetailsLayout::IndexOfLodGroup(Span<const StringView> options, StringView name) noexcept {
    for (usize index = 0; index < options.Size(); ++index) {
        if (options[index] == name) {
            return static_cast<int32>(index);
        }
    }

    return -1;
}

void MeshDetailsLayout::SyncLodGroup() noexcept {
    const SharedPtr<ui::TextComboBox> combo = lodGroupCombo_.Lock();
    if (!combo) {
        return;
    }

    String current(allocator_);
    Array<StringView> options(allocator_);
    auto synced = ReadLodGroup(current);
    if (synced) {
        synced = ListLodGroups(current.View(), options);
    }

    // 테이블에 없는 이름은 항목이 그때그때 생기고 없어진다. 고르는 동안 부르는 처리기는 메시와 같은
    // 이름이라 아무 일도 하지 않는다.
    bool same = synced && combo->OptionCount() == options.Size();
    for (usize index = 0; same && index < options.Size(); ++index) {
        same = combo->OptionAt(index) == options[index];
    }

    if (synced && !same) {
        synced = combo->SetOptions(options.View());
    }

    if (synced) {
        synced = combo->Select(IndexOfLodGroup(options.View(), current.View()));
    }

    if (!synced) {
        Warn("refresh the LOD group", synced.Error());
    }
}

// ---- 고르기 ----

void MeshDetailsLayout::ChooseLodGroup(StringView name) noexcept {
    if (!started_) {
        return;
    }

    constexpr StringView Action = "change the LOD group";
    NamePool* pool = document_->History().Registry().Names();
    auto interned = pool == nullptr  ? Result<Name>::Failure(ErrorCode::NotReady)
                    : name.IsEmpty() ? Result<Name>::Success(Name{})
                                     : pool->TryIntern(name);
    if (!interned) {
        Warn(Action, interned.Error());
        SyncLodGroup();
        return;
    }

    const Name chosen = interned.Value();
    if (chosen == shape_.lodGroup) {
        // 콤보를 메시에 맞출 때도 온다. 읽기 전용이어도 알릴 일이 아니다.
        return;
    }

    if (kind_ != MeshEditorKind::Static || !CanEdit()) {
        Warn(Action, ErrorCode::PermissionDenied);
        SyncLodGroup();
        return;
    }

    // None은 이름만 지우므로 묻지 않는다(UE).
    if (chosen.IsNone()) {
        (void)WriteLodGroup(chosen);
        SyncLodGroup();
        return;
    }

    if (FindLodGroup(chosen, Action) == nullptr) {
        SyncLodGroup();
        return;
    }

    Text message = ChangeGroupQuestionText.Format({{"Group", Text::FromValue(name)}});
    ConfirmReply reply = ConfirmReply::CreateLambda(
        [weak = WeakFromThis(), revision = document_->Revision()](bool accepted) noexcept {
            if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
                layout->AnswerLodGroup(revision, accepted);
            }
        });
    // 열려 있는 물음이 있으면 그 그룹을 지킨다.
    const Name asked = askedLodGroup_;
    askedLodGroup_ = chosen;
    if (!AskLodGroup(lodGroupCombo_.Lock(), ui::AppMessageType::YesNo, Move(message), Move(reply),
                     Action)) {
        askedLodGroup_ = asked;
        SyncLodGroup();
    }
}

const MeshLodGroup* MeshDetailsLayout::FindLodGroup(Name name, StringView action) noexcept {
    NamePool* pool = document_->History().Registry().Names();
    const TargetProfile* profile = HostProfile();
    if (pool == nullptr || profile == nullptr) {
        Warn(action, ErrorCode::NotReady);
        return nullptr;
    }

    auto found = FindStaticMeshLodGroup(*profile, *pool, name);
    if (!found || found.Value() == nullptr) {
        Warn(action, found ? ErrorCode::NotFound : found.Error());
        return nullptr;
    }

    return found.Value();
}

bool MeshDetailsLayout::AskLodGroup(const SharedPtr<ui::Element>& from, ui::AppMessageType type,
                                    Text&& message, ConfirmReply&& reply,
                                    StringView action) noexcept {
    // 이미 묻고 있으면 그 답을 기다린다.
    if (closeReply_.IsBound() || (dialog_ && dialog_->IsOpen())) {
        return false;
    }

    if (lodGroupHook_.IsBound()) {
        lodGroupHook_.Execute(message, Move(reply));
        return true;
    }

    if (!from) {
        Warn(action, ErrorCode::NotReady);
        return false;
    }

    auto dialog = OpenMeshDialog(allocator_,
                                 {.from = *from,
                                  .shaper = rowUi_.shaper,
                                  .platform = rowUi_.platform,
                                  .type = type,
                                  .message = Move(message)},
                                 Move(reply));
    if (!dialog) {
        Warn(action, dialog.Error());
        return false;
    }

    dialog_ = Move(dialog.Value());
    return true;
}

void MeshDetailsLayout::AnswerLodGroup(uint64 revision, bool accepted) noexcept {
    dialog_.Reset();
    if (!started_) {
        return;
    }

    // 묻는 동안 메시가 바뀌었으면 덮어쓸 값도 달라졌다.
    if (accepted && document_->Revision() != revision) {
        Log::Warning(LogEditorMesh,
                     "The mesh changed while the question was open; the LOD group was not changed");
        accepted = false;
    }

    if (accepted) {
        (void)WriteLodGroup(askedLodGroup_);
    }

    SyncLodGroup();
}

bool MeshDetailsLayout::WriteLodGroup(Name name) noexcept {
    const MeshLodGroup* defaults = nullptr;
    if (!name.IsNone()) {
        defaults = FindLodGroup(name, "change the LOD group");
        if (defaults == nullptr) {
            return false;
        }
    }

    // 그룹의 기본값이 LOD 설정을 모두 덮으므로 다 쓴 뒤 모은 값을 버린다(메시를 다시 읽기 전이라
    // Warning이 없다). 쓰지 못했거나 None이면(이름만 바꾼다) 모은 값이 남는다.
    constexpr StringView Fields[] = {"lodGroup", "sourceLods", "sectionInfo", "lightMapResolution",
                                     "autoComputeLodScreenSize"};
    const Span<const StringView> all(Fields);
    writing_ = true;
    const bool written =
        Edit(defaults != nullptr ? all : all.Slice(0, 1), SetGroupTitle,
             MeshVisitor::CreateLambda([&](const MeshView& view) noexcept {
                 auto set = SetStaticMeshLodGroup(*view.staticMesh, name, defaults);
                 return set ? Result<bool>::Success(true) : Result<bool>::Failure(set.Error());
             }));
    writing_ = false;
    if (written && defaults != nullptr) {
        ClearStagedLods();
    }

    ReadMesh(SlotEdit{});
    if (written && defaults != nullptr) {
        SyncLodSettings();
    }

    return written;
}

// ---- LOD Import ----

bool MeshDetailsLayout::AskImportOverLodGroup(uint32 generation, uint32 lod,
                                              MeshLodImportMode mode) noexcept {
    // 그룹이 만든 LOD를 파일로 바꾸면 그룹과 어긋난다. 그룹의 LOD 뒤에 더하는 것은 괜찮다(UE).
    if (kind_ != MeshEditorKind::Static || lod >= LodCount() || shape_.lodGroup.IsNone()) {
        return false;
    }

    String name(allocator_);
    if (auto read = ReadLodGroup(name); !read) {
        Warn("import the LOD", read.Error());
        return true;
    }

    const TargetProfile* profile = HostProfile();
    const MeshLodGroup* group =
        profile != nullptr ? FindMeshLodGroup(*profile, name.View()) : nullptr;
    if (group == nullptr || lod >= group->lodCount) {
        return false;
    }

    Text message =
        ImportOverGroupQuestionText.Format({{"Group", Text::FromValue(name.View())}, {"Lod", lod}});
    ConfirmReply reply =
        ConfirmReply::CreateLambda([weak = WeakFromThis(), generation, lod, mode,
                                    revision = document_->Revision()](bool accepted) noexcept {
            if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
                layout->AnswerImportOverLodGroup(generation, lod, mode, revision, accepted);
            }
        });
    (void)AskLodGroup(lodImportCombo_.Lock(), ui::AppMessageType::OkCancel, Move(message),
                      Move(reply), "import the LOD");
    return true;
}

void MeshDetailsLayout::AnswerImportOverLodGroup(uint32 generation, uint32 lod,
                                                 MeshLodImportMode mode, uint64 revision,
                                                 bool accepted) noexcept {
    dialog_.Reset();
    if (!accepted || !started_) {
        return;
    }

    if (document_->Revision() != revision || generation != rowGeneration_) {
        Log::Warning(LogEditorMesh,
                     "The mesh changed while the question was open; LOD {Lod} was not imported",
                     lod);
        return;
    }

    // 이름만 지우므로 행 구성은 그대로다.
    if (WriteLodGroup(Name{})) {
        SyncLodGroup();
        StartLodImport(lod, mode);
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
