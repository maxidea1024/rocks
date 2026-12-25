#include "TextureThumbnail.h"

#include "TextureViewLayout.h"
#include "TextureViewState.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorTexture/TextureEditorSettings.h>
#include <Texture/TextureEnums.h>
#include <WorldIntegration/Textures/TextureRenderInfo.h>

// 텍스처 종류의 썸네일이다(Docs/Design/RocksStrata 52.4절 4·7).
namespace rocks::editor {

namespace {

class TextureThumbnailJob final : public AssetThumbnailJob {
public:
    TextureThumbnailJob(ShellTexturePreview& textures, AssetId texture, int32 maxSize) noexcept
        : textures_(textures), texture_(texture), maxSize_(maxSize) {
    }

    ~TextureThumbnailJob() noexcept override {
        if (target_ != ui::NoUiTexture) {
            textures_.Cancel(target_);
        }

        if (isAcquired_) {
            textures_.Release(texture_);
        }
    }

    Result<void> Acquire() noexcept {
        auto acquired = textures_.Acquire(texture_);
        isAcquired_ = acquired.IsOk();
        return acquired;
    }

    Result<bool> Prepare(IntVec2& size) noexcept override {
        TextureRenderInfo info;
        auto ready = FindReady(info);
        if (!ready || !ready.Value()) {
            return ready;
        }

        size_ = TextureThumbnailSize(info, maxSize_);
        size = size_;
        return Result<bool>::Success(true);
    }

    Result<void> Draw(ui::UiTextureId target) noexcept override {
        TextureRenderInfo info;
        auto ready = FindReady(info);
        if (!ready || !ready.Value()) {
            return Result<void>::Failure(ready ? ErrorCode::NotReady : ready.Error());
        }

        target_ = target;
        return textures_.Draw(target, MakeTextureThumbnailView(texture_, info, size_));
    }

    Result<bool> IsDrawn() noexcept override {
        if (textures_.IsPending(target_)) {
            return Result<bool>::Success(false);
        }

        // 서비스는 그릴 수 없게 된 텍스처의 그리기를 조용히 버린다. 그때 타깃에는 그림이 없다.
        TextureRenderInfo info;
        return FindReady(info);
    }

private:
    // 그릴 판이 GPU에 다 올라왔는가다. 새 판을 준비하는 중이면 그것을 기다린다.
    Result<bool> FindReady(TextureRenderInfo& info) const noexcept {
        if (!textures_.Find(texture_, info)) {
            return Result<bool>::Failure(ErrorCode::NotFound);
        }

        switch (info.state) {
        case TextureRenderState::Ready:
            return Result<bool>::Success(!info.refreshing);
        case TextureRenderState::Failed:
            return Result<bool>::Failure(info.error);
        case TextureRenderState::CpuPlaceholder:
            return Result<bool>::Failure(ErrorCode::Unsupported);
        case TextureRenderState::Loading:
        case TextureRenderState::Uploading:
            return Result<bool>::Success(false);
        }

        return Result<bool>::Success(false);
    }

    ShellTexturePreview& textures_;
    AssetId texture_;
    ui::UiTextureId target_ = ui::NoUiTexture;
    IntVec2 size_{};
    int32 maxSize_ = 0;
    bool isAcquired_ = false;
};

} // namespace

IntVec2 TextureThumbnailSize(const TextureRenderInfo& info, int32 maxSize) noexcept {
    const IntVec2 content = TextureViewContentSize(info, TextureViewState{});
    const int32 longSide = math::Max(content.x, content.y);
    if (content.x < 1 || content.y < 1) {
        return IntVec2{};
    }

    const double scale = static_cast<double>(maxSize) / longSide;
    return IntVec2{math::Clamp(math::RoundToInt32(content.x * scale), 1, maxSize),
                   math::Clamp(math::RoundToInt32(content.y * scale), 1, maxSize)};
}

TexturePreviewView MakeTextureThumbnailView(AssetId texture, const TextureRenderInfo& info,
                                            IntVec2 size) noexcept {
    const bool showsAlpha = info.group == TextureGroup::UI;
    TextureViewState state;
    TextureEditorSettings settings;
    if (showsAlpha) {
        state.channels = TextureViewAllChannels;
        settings.background = TextureViewBackground::Checkered;
    }

    // 배치는 배율에 맞는 mip을 고르는 데만 쓴다. 그림은 타깃을 꽉 채운다(크기를 정수로 맞추며 생긴
    // 끝 픽셀의 배경 줄이 없게).
    TextureViewLayout layout;
    layout.SetContentSize(TextureViewContentSize(info, state));
    layout.SetViewportSize(size);
    layout.SetFit(TextureViewFit::ScaleToFill);
    TexturePreviewView view = MakeTextureEditorView(texture, info, state, settings, layout, 1.0f);
    view.uvScale = Vec2d(1.0, 1.0);
    view.uvOffset = Vec2d(0.0, 0.0);
    return view;
}

Result<UniquePtr<AssetThumbnailJob>> MakeTextureThumbnail(const AssetThumbnailArgs& args) noexcept {
    using Made = Result<UniquePtr<AssetThumbnailJob>>;
    if (args.preview.textures == nullptr) {
        return Made::Failure(ErrorCode::NotReady);
    }

    auto job = UniquePtr<TextureThumbnailJob>::TryMake(args.allocator, *args.preview.textures,
                                                       args.asset, args.maxSize);
    if (!job) {
        return Made::Failure(job.Error());
    }

    if (auto acquired = job.Value()->Acquire(); !acquired) {
        return Made::Failure(acquired.Error());
    }

    return Made::Success(UniquePtr<AssetThumbnailJob>(Move(job.Value())));
}

} // namespace rocks::editor
