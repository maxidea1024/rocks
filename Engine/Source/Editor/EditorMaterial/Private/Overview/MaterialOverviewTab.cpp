#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialOverviewTab.h"

#include "../EditorMaterialLog.h"
#include "MaterialTextureList.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <GraphView/GraphSessionModel.h>
#include <NodeGraph/GraphReadView.h>

namespace rocks::editor {

MaterialOverviewTab::MaterialOverviewTab(Allocator& allocator) noexcept : allocator_(allocator) {
}

MaterialOverviewTab::~MaterialOverviewTab() noexcept {
    Stop();
}

Result<void> MaterialOverviewTab::Start(MaterialOverviewTabArgs&& args) noexcept {
    if (list_ || args.document == nullptr || !args.model || !args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto usage = UniquePtr<MaterialTextureUsage>::TryMake(allocator_, allocator_, args.sources);
    auto list = SharedPtr<MaterialTextureList>::TryMake(allocator_, allocator_, args.shaper);
    if (!usage || !list) {
        return Result<void>::Failure(!usage ? usage.Error() : list.Error());
    }

    if (auto ready = list.Value()->Initialize(); !ready) {
        return ready;
    }

    list.Value()->SetOnClicked(MaterialTextureList::ClickedHandler::CreateLambda(
        [this](const MaterialTextureUse& use) noexcept {
            // 함수 안에서만 쓰는 텍스처는 여기서 고칠 수 없다.
            if (use.node) {
                showNode_.ExecuteIfBound(*use.node);
            }
        }));
    usage_ = Move(usage.Value());
    list_ = Move(list.Value());
    document_ = args.document;
    model_ = Move(args.model);
    showNode_ = Move(args.showNode);
    countedRevision_ = 0;
    return Result<void>::Success();
}

void MaterialOverviewTab::Stop() noexcept {
    if (list_) {
        list_->SetOnClicked({});
    }

    showNode_ = {};
    usage_ = nullptr;
    model_.Reset();
    document_ = nullptr;
}

bool MaterialOverviewTab::NeedsFrames(bool canRead, bool isShown) const noexcept {
    return usage_ && canRead && isShown &&
           (document_->Revision() != countedRevision_ || usage_->HasChanges());
}

void MaterialOverviewTab::Update(bool canRead, bool isShown) noexcept {
    if (!NeedsFrames(canRead, isShown)) {
        return;
    }

    const uint64 revision = document_->Revision();
    const Result<void> refreshed = Refresh();
    if (!refreshed && refreshed.Error() == ErrorCode::Busy) {
        // 다음 프레임에 다시 한다.
        return;
    }

    countedRevision_ = revision;
    if (!refreshed) {
        // 문서나 에셋이 바뀔 때까지 다시 하지 않는다(프레임마다 같은 오류를 내지 않는다).
        usage_->NoteFailed();
        Log::Error(LogEditorMaterial, "The textures of the material could not be counted ({Error})",
                   ErrorCodeName(refreshed.Error()));
    }
}

Result<void> MaterialOverviewTab::Refresh() noexcept {
    Array<MaterialTextureUse> uses(allocator_);
    auto read = model_->Read();
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    if (auto counted = usage_->Count(read.Value().View(), uses); !counted) {
        return counted;
    }

    list_->SetUses(Move(uses));
    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
