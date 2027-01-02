// 월드 글자를 장면에 넣는 몫이다(Docs/Design/Font 18.5절).
#include "TextFontShared.h"
#include "TextRenderContent.h"
#include "TextRenderDrawnMesh.h"

#include <Core/Move.h>
#include <Font/Font.generated.h>
#include <Material/EngineMaterialIds.h>
#include <World/World.h>
#include <WorldText/TextRenderComponent.generated.h>
#include <WorldText/TextRenderComponent.h>
#include <WorldText/TextRenderSubsystem.h>

namespace rocks {

SharedPtr<SceneMesh> TextRenderComponent::RuntimeMesh() const noexcept {
    return drawn_ ? drawn_->mesh : nullptr;
}

SceneMaterialRef TextRenderComponent::SectionMaterial(uint32 section) const noexcept {
    if (drawn_ && section < drawn_->runs.Size()) {
        for (const detail::TextRenderPageUse& use : drawn_->pages) {
            if (use.page == drawn_->runs[section].page) {
                return use.material;
            }
        }
    }

    // TextRenderSubsystem이 없는 World이거나 그린 것이 없다.
    return RenderMaterial(0);
}

AssetId TextRenderComponent::MeshSlotMaterial(uint32 slot) const noexcept {
    return slot == 0 ? EngineTextMaterialId : AssetId{};
}

bool TextRenderComponent::WantsSystemState(SystemStateKind kind) const noexcept {
    return kind == SystemStateKind::Render || MeshComponent::WantsSystemState(kind);
}

Result<void> TextRenderComponent::CreateSystemState(SystemStateKind kind) noexcept {
    return kind == SystemStateKind::Render ? CreateRenderState()
                                           : MeshComponent::CreateSystemState(kind);
}

void TextRenderComponent::DestroySystemState(SystemStateKind kind) noexcept {
    if (kind == SystemStateKind::Render) {
        DestroyRenderPrimitive();
        ReleasePages();
    } else {
        MeshComponent::DestroySystemState(kind);
    }
}

Result<void> TextRenderComponent::CreateRenderState() noexcept {
    ReleasePages();
    if (!WantsRenderPrimitive()) {
        // 장면이 없거나 숨었다. 다시 그릴 때 지금 값으로 만든다.
        drawn_.Reset();
    } else if (contentStale_ || !drawn_ || drawn_->contentRevision != contentRevision_) {
        BuildMesh();
    }

    // 페이지 머티리얼이 없으면 그리지 않는다. 슬롯 0으로 그리면 다른 텍스처의 네모가 보인다.
    const Result<void> acquired = AcquirePages();
    if (acquired) {
        pageProblemReported_ = false;
    } else {
        ReleasePages();
        ReportProblem(pageProblemReported_, "its page materials could not be made",
                      acquired.Error());
        RetryIfOutOfMemory(acquired.Error());
    }

    // render state는 남겨 두어 머티리얼을 바꾸면 다시 만들게 한다.
    auto created = CreateRenderPrimitive(acquired && drawn_ && drawn_->mesh);
    if (!created) {
        ReleasePages();
    }

    return created;
}

void TextRenderComponent::RetryIfOutOfMemory(ErrorCode error) noexcept {
    if (error == ErrorCode::OutOfMemory) {
        (void)RequestRefresh();
    }
}

Result<void> TextRenderComponent::AcquirePages() noexcept {
    auto* const texts = GetWorld().GetSubsystem<TextRenderSubsystem>();
    const SceneMaterialRef parent = RenderMaterial(0);
    if (texts == nullptr || parent.IsNull() || !drawn_ || !drawn_->mesh) {
        return Result<void>::Success();
    }

    const Array<AssetId>& textures = drawn_->font->pages;
    Array<detail::TextRenderPageUse>& pages = drawn_->pages;
    for (const detail::TextRenderRun& run : drawn_->runs) {
        bool isHeld = false;
        for (const detail::TextRenderPageUse& use : pages) {
            isHeld = isHeld || use.page == run.page;
        }

        if (isHeld || run.page >= textures.Size()) {
            continue;
        }

        if (auto reserved = pages.TryEnsureCapacity(pages.Size() + 1); !reserved) {
            return reserved;
        }

        auto material = texts->AcquirePageMaterial(parent, textures[run.page]);
        if (!material) {
            return Result<void>::Failure(material.Error());
        }

        (void)pages.TryPushBack(detail::TextRenderPageUse{.page = run.page,
                                                          .parent = parent,
                                                          .texture = textures[run.page],
                                                          .material = material.Value()});
    }

    return Result<void>::Success();
}

void TextRenderComponent::ReleasePages() noexcept {
    if (!drawn_) {
        return;
    }

    auto* const texts = HasWorld() ? GetWorld().GetSubsystem<TextRenderSubsystem>() : nullptr;
    for (const detail::TextRenderPageUse& use : drawn_->pages) {
        if (texts != nullptr) {
            texts->ReleasePageMaterial(use.parent, use.texture);
        }
    }

    drawn_->pages.Clear();
}

void TextRenderComponent::BuildMesh() noexcept {
    // 장면이 쥔 앞 메시는 새 것과 한 번에 바뀐다.
    drawn_.Reset();
    const detail::TextRenderContent* const content = Content();
    if (contentStale_) {
        // 메모리가 모자라 글을 놓지 못했다.
        RetryIfOutOfMemory(ErrorCode::OutOfMemory);
    }

    if (content == nullptr) {
        return;
    }

    if (auto filled = FillDrawnMesh(*content); !filled) {
        drawn_.Reset();
        ReportProblem(meshProblemReported_, "its mesh could not be built", filled.Error());
        RetryIfOutOfMemory(filled.Error());
        return;
    }

    meshProblemReported_ = false;
}

Result<void> TextRenderComponent::FillDrawnMesh(const detail::TextRenderContent& content) noexcept {
    auto made = UniquePtr<detail::TextRenderDrawnMesh>::TryMake(*allocator_, *allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    drawn_ = Move(made.Value());
    if (auto copied = drawn_->runs.TryAppend(content.runs.View()); !copied) {
        return copied;
    }

    const detail::TextRenderPlacement placement = Placement();
    auto mesh = detail::BuildTextRenderMesh(content.layout, content.runs.View(), placement);
    if (!mesh) {
        return Result<void>::Failure(mesh.Error());
    }

    drawn_->mesh = Move(mesh.Value());
    drawn_->font = loadedFont_;
    drawn_->contentRevision = contentRevision_;
    drawn_->isMirrored = placement.IsMirrored();
    return Result<void>::Success();
}

void TextRenderComponent::RefreshDrawing() noexcept {
    refreshRequested_ = false;
    // 장면이 없거나 숨었으면 다시 그릴 때 지금 값을 읽는다.
    if (!IsRegistered() || (!HasRenderPrimitive() && !WantsRenderPrimitive())) {
        return;
    }

    if (IsSystemStateDirty(SystemStateKind::Render) || !TryUpdateMesh()) {
        // 실패는 World가 알린다.
        (void)RecreateSystemStateNow(SystemStateKind::Render);
    }
}

bool TextRenderComponent::TryUpdateMesh() noexcept {
    const detail::TextRenderContent* const content = Content();
    if (content == nullptr || !drawn_ || HasRenderPrimitive() != static_cast<bool>(drawn_->mesh)) {
        return false;
    }

    if (drawn_->contentRevision == contentRevision_) {
        return true;
    }

    const detail::TextRenderPlacement placement = Placement();
    if (drawn_->font != loadedFont_ || drawn_->isMirrored != placement.IsMirrored() ||
        drawn_->runs != content->runs) {
        return false;
    }

    if (drawn_->mesh) {
        Array<SceneMeshVertex> vertices(*allocator_);
        if (!detail::BuildTextRenderVertices(content->layout, placement, vertices) ||
            !drawn_->mesh->UpdateVertices(0, vertices.View())) {
            return false;
        }
    }

    drawn_->contentRevision = contentRevision_;
    return true;
}

} // namespace rocks
