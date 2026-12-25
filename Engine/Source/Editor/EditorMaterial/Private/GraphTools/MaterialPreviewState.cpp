#include "MaterialPreviewState.h"

#include "../EditorMaterialLog.h"
#include "MaterialUnusedNodes.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphViewModel.h>

namespace rocks::editor {

MaterialPreviewState::MaterialPreviewState(Allocator& allocator) noexcept : allocator_(allocator) {
}

MaterialPreviewState::~MaterialPreviewState() noexcept {
    Stop();
}

Result<void> MaterialPreviewState::Start(const SharedPtr<GraphCanvas>& canvas,
                                         const material::MaterialNodeCatalog& catalog) noexcept {
    if (model_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!canvas || !canvas->Model()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto listening = canvas->Model()->AddListener(*this); !listening) {
        return listening;
    }

    model_ = canvas->Model();
    canvas_ = WeakPtr<GraphCanvas>(canvas);
    catalog_ = &catalog;
    isStale_ = !(choice_ == MaterialGraphChoice{});
    return Result<void>::Success();
}

void MaterialPreviewState::Stop() noexcept {
    if (!model_) {
        return;
    }

    model_->RemoveListener(*this);
    model_.Reset();
    if (const SharedPtr<GraphCanvas> canvas = canvas_.Lock()) {
        (void)canvas->SetUnusedNodes({});
    }

    canvas_ = {};
    catalog_ = nullptr;
}

void MaterialPreviewState::Choose(const MaterialGraphChoice& choice) noexcept {
    isStale_ = isStale_ || !(choice == choice_);
    choice_ = choice;
}

void MaterialPreviewState::SetQuality(material::MaterialQualityLevel quality) noexcept {
    MaterialGraphChoice choice = choice_;
    choice.quality = quality;
    Choose(choice);
}

void MaterialPreviewState::SetTier(MaterialPreviewTier tier) noexcept {
    MaterialGraphChoice choice = choice_;
    choice.tier = tier;
    Choose(choice);
}

void MaterialPreviewState::SetHidesDisabled(bool isHiding) noexcept {
    MaterialGraphChoice choice = choice_;
    choice.followsStaticSwitches = isHiding;
    Choose(choice);
}

void MaterialPreviewState::OnModelChanged(const nodegraph::GraphChangeBatch& batch,
                                          bool own) noexcept {
    (void)batch;
    (void)own;
    isStale_ = isStale_ || !(choice_ == MaterialGraphChoice{});
}

void MaterialPreviewState::OnModelClosed() noexcept {
    // 닫힌 모델은 읽을 수 없다. 구독은 Stop이 끊는다.
    isStale_ = false;
}

Result<void> MaterialPreviewState::Refresh(GraphCanvas& canvas) const noexcept {
    Array<Guid> unused(allocator_);
    {
        auto read = model_->Read();
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        if (auto found = CollectUnusedMaterialNodes(read.Value().View(), *catalog_, choice_,
                                                    allocator_, unused);
            !found) {
            return found;
        }
    }

    return canvas.SetUnusedNodes(unused.View());
}

void MaterialPreviewState::Update() noexcept {
    const SharedPtr<GraphCanvas> canvas = canvas_.Lock();
    if (!isStale_ || !model_ || !canvas || canvas->EditBusy()) {
        return;
    }

    isStale_ = false;
    if (auto refreshed = Refresh(*canvas); !refreshed) {
        Log::Warning(LogEditorMaterial,
                     "The material nodes unused in the preview state could not be found ({Error})",
                     ErrorCodeName(refreshed.Error()));
        // 앞에 고른 조건의 그림을 남기지 않는다.
        (void)canvas->SetUnusedNodes({});
    }
}

} // namespace rocks::editor
