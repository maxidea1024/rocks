#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundGraphEditorChecker.h"

#include "EditorAudioLog.h"
#include "SoundGraphPatchGathering.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphSessionModel.h>
#include <Localization/Loc.h>
#include <NodeGraph/GraphCommand.h>
#include <Object/ObjectRegistry.h>
#include <SoundGraph/SoundGraphAssetHooks.h>
#include <SoundGraphTools/SoundGraphCheck.h>
#include <SoundGraphTools/SoundGraphDiagnosticCode.h>
#include <SoundGraphTools/SoundGraphEditTools.h>
#include <SoundGraphTools/SoundGraphNodeRegistry.h>
#include <SoundGraphTools/SoundGraphPatchTools.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral RefreshPatchesText =
    Loc("SoundGraphEditor.RefreshPatchNodes", "Refresh Patch Nodes");

bool SameDiagnostic(const nodegraph::GraphDiagnostic& left,
                    const nodegraph::GraphDiagnostic& right) noexcept {
    return left.graph == right.graph && left.node == right.node && left.pin == right.pin &&
           left.severity == right.severity && left.code == right.code &&
           left.message.View() == right.message.View();
}

bool SameDiagnostics(const nodegraph::GraphDiagnosticList& left,
                     const nodegraph::GraphDiagnosticList& right) noexcept {
    if (left.items.Size() != right.items.Size()) {
        return false;
    }

    for (usize at = 0; at < left.items.Size(); ++at) {
        if (!SameDiagnostic(left.items[at], right.items[at])) {
            return false;
        }
    }

    return true;
}

bool SameIds(const Array<Guid>& left, const Array<Guid>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize at = 0; at < left.Size(); ++at) {
        if (!(left[at] == right[at])) {
            return false;
        }
    }

    return true;
}

// 저장하지 않은 편집이 있는 Patch를 뺀 공급자다. 빠진 Patch를 부르는 노드의 사본은 그대로 남는다.
class SavedPatches final : public soundgraph::SoundGraphPatchProvider {
public:
    SavedPatches(const EditorPackageSet& packages,
                 const soundgraph::SoundGraphPatchSources& patches) noexcept
        : packages_(packages), patches_(patches) {
    }

    const soundgraph::SoundGraphPatchSource* Find(Guid asset) const noexcept override {
        const EditorPackageInfo* info = packages_.Find(AssetId{asset});
        return info != nullptr && info->dirty ? nullptr : patches_.Find(asset);
    }

private:
    const EditorPackageSet& packages_;
    const soundgraph::SoundGraphPatchSources& patches_;
};

} // namespace

SoundGraphEditorChecker::SoundGraphEditorChecker(Allocator& allocator) noexcept
    : allocator_(allocator), shown_(allocator), roots_(allocator), stamps_(allocator),
      message_(allocator) {
}

SoundGraphEditorChecker::~SoundGraphEditorChecker() noexcept {
    Stop();
}

Result<void> SoundGraphEditorChecker::Start(const SoundGraphEditorCheckerArgs& args) noexcept {
    if (args.packages == nullptr || args.nodes == nullptr || !args.model || !args.canvas ||
        args.asset.IsNull() || args.object.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (started_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto listening = args.model->AddListener(*this); !listening) {
        return listening;
    }

    args_ = args;
    started_ = true;
    checkPending_ = true;
    refreshPending_ = true;
    return Result<void>::Success();
}

void SoundGraphEditorChecker::Stop() noexcept {
    if (!started_) {
        return;
    }

    args_.model->RemoveListener(*this);
    args_ = {};
    patches_.Reset();
    roots_.Clear();
    stamps_.Clear();
    started_ = false;
    checkPending_ = false;
    refreshPending_ = false;
    gatherPending_ = false;
}

void SoundGraphEditorChecker::OnModelChanged(const nodegraph::GraphChangeBatch&, bool) noexcept {
    checkPending_ = true;
}

void SoundGraphEditorChecker::OnModelClosed() noexcept {
    // 문서가 사라졌다. 모델은 Stop까지 쥔다(통지 안에서 구독을 떼지 않는다).
    checkPending_ = false;
    refreshPending_ = false;
}

bool SoundGraphEditorChecker::NeedsUpdate() const noexcept {
    // 끌기 중에는 그 끝이 프레임을 부른다.
    return started_ && !args_.model->IsClosed() &&
           (checkPending_ || refreshPending_ || HasChanges()) &&
           args_.model->InteractionOwner() == nullptr;
}

void SoundGraphEditorChecker::Update() noexcept {
    if (!started_ || args_.model->IsClosed()) {
        return;
    }

    NoticeChanges();
    if (NeedsUpdate()) {
        Run();
    }
}

SoundGraphCheckState SoundGraphEditorChecker::CheckNow() noexcept {
    Update();
    return state_;
}

void SoundGraphEditorChecker::RequestPatchRefresh() noexcept {
    refreshPending_ = CanRefreshPatches();
}

bool SoundGraphEditorChecker::CanRefreshPatches() const noexcept {
    return started_ && !args_.model->IsClosed() && !args_.model->IsReadOnly();
}

SoundGraphEditorChecker::PatchStamp SoundGraphEditorChecker::StampOf(AssetId patch) const noexcept {
    PatchStamp stamp{.id = patch};
    if (const EditorPackageInfo* info = args_.packages->Find(patch)) {
        stamp.generation = info->generation;
        stamp.edited = info->dirty;
    }

    if (const AssetIndex* index = args_.packages->Index()) {
        if (auto entry = index->FindById(patch)) {
            stamp.saved = entry.Value()->fingerprint;
        }
    }

    return stamp;
}

bool SoundGraphEditorChecker::HasChanges() const noexcept {
    const AssetIndex* index = args_.packages->Index();
    if (index != nullptr && index->Revision() != indexRevision_) {
        return true;
    }

    for (const PatchStamp& seen : stamps_) {
        const PatchStamp now = StampOf(seen.id);
        if (now.generation != seen.generation || !(now.saved == seen.saved) ||
            now.edited != seen.edited) {
            return true;
        }
    }

    return false;
}

void SoundGraphEditorChecker::NoticeChanges() noexcept {
    const AssetIndex* index = args_.packages->Index();
    if (index != nullptr && index->Revision() != indexRevision_) {
        // 에셋이 생기거나 사라지거나 이름이 바뀌었을 수 있다.
        indexRevision_ = index->Revision();
        checkPending_ = true;
        gatherPending_ = true;
    }

    for (PatchStamp& seen : stamps_) {
        const PatchStamp now = StampOf(seen.id);
        if (now.generation != seen.generation) {
            checkPending_ = true;
            gatherPending_ = true;
        }

        // 저장하지 않은 Patch 편집은 핀을 바꾸지 않는다(편집 기록을 문서들이 함께 쓴다). 저장하거나
        // 되돌려 편집이 없어지면 맞춘다.
        if (!(now.saved == seen.saved) || (seen.edited && !now.edited)) {
            checkPending_ = true;
            refreshPending_ = true;
            gatherPending_ = true;
        }

        // 모으기가 실패해도 같은 변경을 되풀이해 보지 않는다.
        seen = now;
    }
}

void SoundGraphEditorChecker::Run() noexcept {
    // 실패도 요청을 지운다. 다음 변경이 다시 건다(프레임마다 같은 실패를 되풀이하지 않는다).
    const bool check = checkPending_;
    checkPending_ = false;
    AssetId failed = args_.asset;
    if (auto run = RunChecked(check, failed); !run) {
        Log::Warning(LogEditorAudio,
                     "The sound graph {Asset} could not be checked: {Failed} failed ({Error})",
                     args_.asset, failed, ErrorCodeName(run.Error()));
        refreshPending_ = false;
        // 마커는 그대로 두지만 앞 결과로 재생을 막지는 않는다.
        state_ = SoundGraphCheckState::Unknown;
        message_.Clear();
    }

    // 핀 갱신의 통지가 건 요청은 방금 한 검사가 이미 보았다.
    checkPending_ = false;
}

Result<void> SoundGraphEditorChecker::RunChecked(bool check, AssetId& failed) noexcept {
    if (auto gathered = GatherPatches(failed); !gathered) {
        return gathered;
    }

    if (refreshPending_) {
        refreshPending_ = false;
        if (auto refreshed = RefreshPatches(); !refreshed) {
            return refreshed;
        }
    }

    // 갱신만 다시 하는 길이다(기록부가 바빴다). 갱신이 문서를 바꾸면 통지가 검사를 건다.
    if (!check && !checkPending_) {
        return Result<void>::Success();
    }

    EditorPackageSet& packages = *args_.packages;
    nodegraph::GraphDiagnosticList diagnostics(allocator_);
    if (auto checked =
            soundgraph::CheckSoundGraphDocument({.registry = &packages.Registry(),
                                                 .access = packages.Access(),
                                                 .index = packages.Index()},
                                                *args_.nodes, args_.object, *patches_, diagnostics);
        !checked) {
        return checked;
    }

    ++checks_;
    return Show(diagnostics);
}

Result<void> SoundGraphEditorChecker::GatherPatches(AssetId& failed) noexcept {
    Array<Guid> roots(allocator_);
    {
        auto read = args_.model->Read();
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        if (auto listed = CollectSoundGraphPatchIds(read.Value().Document(), allocator_, roots);
            !listed) {
            return listed;
        }
    }

    if (patches_ && !gatherPending_ && SameIds(roots, roots_)) {
        return Result<void>::Success();
    }

    // 실패하면 다음 검사가 처음부터 다시 모은다.
    patches_.Reset();
    gatherPending_ = false;
    auto patches = UniquePtr<soundgraph::SoundGraphPatchSources>::TryMake(allocator_, allocator_);
    if (!patches) {
        return Result<void>::Failure(patches.Error());
    }

    AssetDiagnostic failure;
    auto gathered = GatherSoundGraphPatches(*args_.packages, roots.View(), allocator_,
                                            *patches.Value(), failure);

    // 닫은 뒤의 상태를 적는다. 실패해도 읽은 데까지는 적어 그 Patch가 고쳐지면 다시 모은다.
    stamps_.Clear();
    for (usize at = 0; at < patches.Value()->Size(); ++at) {
        if (auto stamped = stamps_.TryPushBack(StampOf(AssetId{patches.Value()->AssetAt(at)}));
            !stamped) {
            return stamped;
        }
    }

    if (!gathered) {
        if (!failure.asset.IsNull()) {
            failed = failure.asset;
            (void)stamps_.TryPushBack(StampOf(failed));
        }

        return gathered;
    }

    patches_ = Move(patches.Value());
    roots_ = Move(roots);
    return Result<void>::Success();
}

Result<void> SoundGraphEditorChecker::RefreshPatches() noexcept {
    if (!CanRefreshPatches() || patches_->Size() == 0) {
        return Result<void>::Success();
    }

    nodegraph::GraphCommandList list(allocator_);
    const SavedPatches saved(*args_.packages, *patches_);
    soundgraph::SoundPatchRefreshResult counts;
    {
        auto read = args_.model->Read();
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        if (auto listed = soundgraph::RefreshSoundGraphPatchNodes(
                read.Value().View(), saved, args_.nodes->Catalog(), args_.nodes->Names(),
                args_.packages->Registry(), args_.packages->Access(), allocator_, list, counts);
            !listed) {
            return listed;
        }
    }

    if (counts.updated == 0) {
        return Result<void>::Success();
    }

    const GraphEditResult edited = args_.model->Execute(list, Text(RefreshPatchesText));
    if (edited.issue == CommandIssue::Busy) {
        // 다른 편집이 열려 있다. 끝난 뒤 다시 한다.
        refreshPending_ = true;
        return Result<void>::Success();
    }

    if (!edited.IsSuccess()) {
        return Result<void>::Failure(edited.error != ErrorCode::None ? edited.error
                                                                     : ErrorCode::InvalidArgument);
    }

    Log::Info(LogEditorAudio, "Refreshed the pins of {Count} patch nodes in {Asset}",
              counts.updated, args_.asset);
    return Result<void>::Success();
}

Result<void> SoundGraphEditorChecker::Show(nodegraph::GraphDiagnosticList& diagnostics) noexcept {
    using Severity = nodegraph::GraphDiagnosticSeverity;
    nodegraph::GraphDiagnosticList shown(allocator_);
    Severity highest = Severity::Info;
    String message(allocator_);
    for (nodegraph::GraphDiagnostic& diagnostic : diagnostics.items) {
        // Patch 안쪽 진단은 부르는 노드에도 있다. 연결하지 않은 노드는 UE도 알리지 않는다.
        if (diagnostic.asset != args_.asset.value || diagnostic.severity == Severity::Info ||
            diagnostic.code ==
                static_cast<uint32>(soundgraph::SoundGraphDiagnosticCode::NodePruned)) {
            continue;
        }

        if (diagnostic.severity > highest) {
            highest = diagnostic.severity;
            if (auto kept = message.TryAssign(diagnostic.message.View()); !kept) {
                return kept;
            }
        }

        if (auto pushed = shown.items.TryPushBack(Move(diagnostic)); !pushed) {
            return pushed;
        }
    }

    state_ = highest == Severity::Error     ? SoundGraphCheckState::Errors
             : highest == Severity::Warning ? SoundGraphCheckState::Warnings
                                            : SoundGraphCheckState::Valid;
    message_ = Move(message);
    if (SameDiagnostics(shown, shown_)) {
        return Result<void>::Success();
    }

    shown_ = Move(shown);
    return args_.canvas->SetDiagnostics(shown_.items.View());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
