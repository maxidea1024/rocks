// 월드 글자를 장면에 넣는 몫이다(Docs/Design/Font 18.5절).
#include "TextFontShared.h"
#include "TextRenderContent.h"
#include "TextRenderDrawnMesh.h"

#include <Core/Move.h>
#include <Font/Font.generated.h>
#include <World/World.h>
#include <WorldText/TextRenderComponent.generated.h>
#include <WorldText/TextRenderComponent.h>

namespace rocks {

SharedPtr<SceneMesh> TextRenderComponent::RuntimeMesh() const noexcept {
    return drawn_ ? drawn_->mesh : nullptr;
}

SceneMaterialRef TextRenderComponent::SectionMaterial(uint32) const noexcept {
    // 구간은 글꼴의 페이지이고 머티리얼은 모두 슬롯 0이다.
    return RenderMaterial(0);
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
    } else {
        MeshComponent::DestroySystemState(kind);
    }
}

Result<void> TextRenderComponent::CreateRenderState() noexcept {
    if (!WantsRenderPrimitive()) {
        // 장면이 없거나 숨었다. 다시 그릴 때 지금 값으로 만든다.
        drawn_.Reset();
    } else if (contentStale_ || !drawn_ || drawn_->contentRevision != contentRevision_) {
        BuildMesh();
    }

    return CreateRenderPrimitive(drawn_ && drawn_->mesh);
}

void TextRenderComponent::BuildMesh() noexcept {
    // 장면이 쥔 앞 메시는 새 것과 한 번에 바뀐다.
    drawn_.Reset();
    const detail::TextRenderContent* const content = Content();
    if (content == nullptr) {
        return;
    }

    if (auto filled = FillDrawnMesh(*content); !filled) {
        drawn_.Reset();
        ReportProblem(meshProblemReported_, "its mesh could not be built", filled.Error());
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
