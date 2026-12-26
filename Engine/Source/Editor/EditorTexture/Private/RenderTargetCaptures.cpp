#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "RenderTargetCaptures.h"

#include "EditorTextureLog.h"
#include "RenderTargetPixels.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <GraphicsTypes/TextureDimension.h>
#include <TextureTools/TextureBuild.h>
#include <WorldIntegration/Textures/RenderTargetSource.h>
#include <WorldIntegration/Textures/TextureRenderCache.h>

// Docs/Design/RenderTargetTexture.ko.md 8.1절.
namespace rocks::editor {

namespace {

// 텍스처 빌드가 작업하는 texel(RGBA32F)의 크기다.
constexpr uint64 BuildTexelBytes = 16;

// 장치 차원을 에셋의 차원으로 바꾼다. render target에 없는 차원이면 거짓이다.
bool AssetDimensionOf(graphics::TextureDimension dimension, TextureDimension& out) noexcept {
    switch (dimension) {
    case graphics::TextureDimension::Texture2D:
        out = TextureDimension::Texture2D;
        return true;
    case graphics::TextureDimension::Texture2DArray:
        out = TextureDimension::Texture2DArray;
        return true;
    case graphics::TextureDimension::TextureCube:
        out = TextureDimension::TextureCube;
        return true;
    case graphics::TextureDimension::Texture3D:
        out = TextureDimension::Volume;
        return true;
    default:
        return false;
    }
}

} // namespace

RenderTargetCaptures::RenderTargetCaptures(Allocator& allocator, FindCache&& findCache) noexcept
    : allocator_(allocator), findCache_(Move(findCache)), jobs_(allocator) {
}

RenderTargetCaptures::~RenderTargetCaptures() noexcept {
    Stop();
}

TextureRenderCache* RenderTargetCaptures::Cache() const noexcept {
    TextureRenderCache* cache = findCache_.IsBound() ? findCache_.Execute() : nullptr;
    return cache != nullptr && !cache->IsShutDown() ? cache : nullptr;
}

Result<void> RenderTargetCaptures::Start(const AssetId& asset, Done&& done) noexcept {
    TextureRenderCache* cache = Cache();
    if (cache == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto added = jobs_.TryEmplaceBack(allocator_);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    Job& job = *added.Value();
    if (auto acquired = cache->Acquire(asset); !acquired) {
        (void)jobs_.TryPopBack();
        return acquired;
    }

    job.asset = asset;
    job.isAcquired = true;
    job.done = Move(done);
    return Result<void>::Success();
}

void RenderTargetCaptures::Tick() noexcept {
    usize index = 0;
    // done이 더한 요청은 다음 틱에 본다.
    usize count = jobs_.Size();
    while (index < count) {
        TextureRenderCache* cache = Cache();
        auto advanced = cache != nullptr ? Advance(*cache, jobs_[index])
                                         : Result<bool>::Failure(ErrorCode::ShuttingDown);
        if (advanced && !advanced.Value()) {
            ++index;
            continue;
        }

        // done이 Start를 부를 수 있으므로 먼저 줄에서 뺀다.
        Close(cache, jobs_[index]);
        Job job = Move(jobs_[index]);
        (void)jobs_.TryRemoveAt(index);
        --count;
        auto result = advanced ? Result<RenderTargetImages>::Success(Move(job.result))
                               : Result<RenderTargetImages>::Failure(advanced.Error());
        job.done.ExecuteIfBound(result);
    }
}

void RenderTargetCaptures::Stop() noexcept {
    TextureRenderCache* cache = Cache();
    for (Job& job : jobs_) {
        Close(cache, job);
    }

    jobs_.Clear();
}

Result<bool> RenderTargetCaptures::Advance(TextureRenderCache& cache, Job& job) noexcept {
    if (job.reads.IsEmpty()) {
        auto requested = RequestAll(cache, job);
        if (!requested) {
            // 에셋을 읽는 중이면 다음 틱에 다시 묻는다.
            return requested.Error() == ErrorCode::NotReady && job.reads.IsEmpty()
                       ? Result<bool>::Success(false)
                       : Result<bool>::Failure(requested.Error());
        }
    }

    return TakeAll(cache, job);
}

Result<void> RenderTargetCaptures::RequestAll(TextureRenderCache& cache, Job& job) noexcept {
    auto target = cache.WriteTarget(job.asset);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    const RenderTargetWriteTarget& shape = target.Value();
    if (!AssetDimensionOf(shape.dimension, job.result.dimension)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (auto format = RenderTargetSourceFormatOf(shape.format); !format) {
        return Result<void>::Failure(format.Error());
    }

    // 이미지를 모두 메모리에 올리므로, 텍스처로 빌드할 수 없는 크기는 읽지 않는다.
    const uint64 texels = uint64{shape.width} * shape.height * (uint64{shape.slices} * shape.depth);
    if (texels > TextureBuildMaxWorkingBytes / BuildTexelBytes) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    job.result.width = shape.width;
    job.result.height = shape.height;
    job.result.format = shape.format;
    const uint32 count = shape.slices * shape.depth;
    if (auto reserved = job.reads.TryReserve(count); !reserved) {
        return reserved;
    }

    if (auto reserved = job.result.images.TryReserve(count); !reserved) {
        return reserved;
    }

    for (uint32 layer = 0; layer < count; ++layer) {
        auto number = cache.ReadRenderTarget(job.asset, layer);
        if (!number) {
            return Result<void>::Failure(number.Error());
        }

        (void)job.reads.TryPushBack(number.Value());
    }

    return Result<void>::Success();
}

Result<bool> RenderTargetCaptures::TakeAll(TextureRenderCache& cache, Job& job) noexcept {
    while (job.taken < job.reads.Size()) {
        auto read = cache.TakeRenderTargetRead(job.reads[job.taken]);
        if (!read) {
            return read.Error() == ErrorCode::NotReady ? Result<bool>::Success(false)
                                                       : Result<bool>::Failure(read.Error());
        }

        (void)job.result.images.TryPushBack(Move(read.Value()));
        ++job.taken;
    }

    return Result<bool>::Success(true);
}

void RenderTargetCaptures::Close(TextureRenderCache* cache, Job& job) noexcept {
    if (cache != nullptr) {
        for (usize index = job.taken; index < job.reads.Size(); ++index) {
            cache->CancelRenderTargetRead(job.reads[index]);
        }

        if (job.isAcquired) {
            if (auto released = cache->Release(job.asset); !released) {
                Log::Warning(LogEditorTexture,
                             "The render target {Asset} could not be released ({Error})", job.asset,
                             ErrorCodeName(released.Error()));
            }
        }
    }

    job.isAcquired = false;
    job.reads.Clear();
    job.taken = 0;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
