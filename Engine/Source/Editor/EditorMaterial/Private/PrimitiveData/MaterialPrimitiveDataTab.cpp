#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialPrimitiveDataTab.h"

#include "../EditorMaterialLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <GraphView/GraphSessionModel.h>
#include <NodeGraph/GraphReadView.h>

namespace rocks::editor {

MaterialPrimitiveDataTab::MaterialPrimitiveDataTab(Allocator& allocator) noexcept
    : allocator_(allocator) {
}

MaterialPrimitiveDataTab::~MaterialPrimitiveDataTab() noexcept {
    Stop();
}

Result<void> MaterialPrimitiveDataTab::Start(MaterialPrimitiveDataTabArgs&& args) noexcept {
    if (panel_ || args.document == nullptr || !args.model || !args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto listing =
        UniquePtr<MaterialPrimitiveDataListing>::TryMake(allocator_, allocator_, args.sources);
    auto panel =
        SharedPtr<MaterialPrimitiveDataPanel>::TryMake(allocator_, allocator_, args.shaper);
    if (!listing || !panel) {
        return Result<void>::Failure(!listing ? listing.Error() : panel.Error());
    }

    if (auto ready = panel.Value()->Initialize(); !ready) {
        return ready;
    }

    panel.Value()->SetOnChanged(Move(args.showValues));
    listing_ = Move(listing.Value());
    panel_ = Move(panel.Value());
    document_ = args.document;
    model_ = Move(args.model);
    listedRevision_ = 0;
    return Result<void>::Success();
}

void MaterialPrimitiveDataTab::Stop() noexcept {
    if (panel_) {
        panel_->SetOnChanged({});
    }

    listing_ = nullptr;
    model_.Reset();
    document_ = nullptr;
}

bool MaterialPrimitiveDataTab::NeedsFrames(bool canRead, bool isShown) const noexcept {
    return listing_ && canRead && (isShown || panel_->UsesPreviewValues()) &&
           (document_->Revision() != listedRevision_ || listing_->HasChanges());
}

void MaterialPrimitiveDataTab::Update(bool canRead, bool isShown) noexcept {
    if (!NeedsFrames(canRead, isShown)) {
        return;
    }

    const uint64 revision = document_->Revision();
    const Result<void> refreshed = Refresh();
    if (!refreshed && refreshed.Error() == ErrorCode::Busy) {
        // 다음 프레임에 다시 한다.
        return;
    }

    listedRevision_ = revision;
    if (!refreshed) {
        // 문서나 에셋이 바뀔 때까지 다시 하지 않는다(프레임마다 같은 오류를 내지 않는다).
        listing_->NoteFailed();
        Log::Error(LogEditorMaterial,
                   "The custom primitive data of the material could not be listed ({Error})",
                   ErrorCodeName(refreshed.Error()));
    }
}

Result<void> MaterialPrimitiveDataTab::Refresh() noexcept {
    Array<MaterialPrimitiveDataSlot> slots(allocator_);
    {
        auto read = model_->Read();
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        if (auto collected = listing_->Collect(read.Value().View(), slots); !collected) {
            return collected;
        }
    }

    panel_->SetSlots(Move(slots));
    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
