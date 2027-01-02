#include "SoundThumbnail.h"

#include "SoundWaveSummary.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/DetachedBulk.h>
#include <AssetRuntime/FilePackageBulkStore.h>
#include <AudioAssets/SoundClip.generated.h>
#include <AudioAssets/SoundClip.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <EditorFramework/Thumbnails/AssetThumbnailPainting.h>
#include <Object/ObjectRegistry.h>
#include <Platform/File.h>
#include <RasterCodec/RasterDecode.h>
#include <Task/WorkerScheduler.h>

namespace rocks::editor {

namespace {

// 워커가 원본을 읽어 줄이고 그린다.
class SoundPainting final : public AssetThumbnailPainting {
public:
    SoundPainting(Allocator& allocator, uint32 size) noexcept
        : source(allocator), allocator_(allocator), size_(size) {
    }

    Result<void> Paint(const WorkerTaskContext& context,
                       raster::RasterImage& out) noexcept override {
        Array<uint8> scratch(allocator_);
        const auto samples = source.Read(platform::PhysicalFileSystem(), scratch);
        if (!samples) {
            return Result<void>::Failure(samples.Error());
        }

        SoundWaveSummary summary(allocator_);
        if (auto done = SummarizeSoundWave(desc, samples.Value(), size_, &context, summary);
            !done) {
            return done;
        }

        out.format = raster::PixelFormat::RGBA8;
        out.width = size_;
        out.height = size_;
        if (auto sized =
                out.pixels.TryResize(usize{size_} * size_ * raster::PixelBytes(out.format));
            !sized) {
            return sized;
        }

        PaintSoundWave(summary, out);
        return Result<void>::Success();
    }

    SoundSamplesDesc desc;
    DetachedBulk source;

private:
    Allocator& allocator_;
    uint32 size_ = 0;
};

Result<void> ReadSource(const SoundClip& clip, const EditorPackageInfo& info,
                        SoundPainting& out) noexcept {
    if (clip.source.format == SoundSourceStorage::None || clip.source.bulk.IsEmpty() ||
        clip.frameCount == 0) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (info.store == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    out.desc = {.format = clip.source.format,
                .channels = clip.channelCount,
                .sampleRate = clip.sampleRate,
                .frames = clip.frameCount};
    return out.source.Take(*info.store, clip.source.bulk);
}

Result<void> ReadClip(EditorPackageSet& packages, AssetId asset, SoundPainting& out) noexcept {
    auto opened = packages.Open(asset);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    const EditorPackageInfo* info = packages.Find(asset);
    if (info == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    ObjectRegistry& registry = packages.Registry();
    auto object = registry.FindChild(packages.Access(), opened.Value(), "");
    if (!object) {
        return Result<void>::Failure(object.Error());
    }

    auto borrowed = registry.Resolve<SoundClip>(packages.Access(), object.Value());
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto clip = borrowed.Value().Get();
    return clip ? ReadSource(*clip.Value(), *info, out) : Result<void>::Failure(clip.Error());
}

// 열려 있지 않던 패키지는 다시 닫는다.
Result<void> FindSource(EditorPackageSet& packages, AssetId asset, Allocator& allocator,
                        SoundPainting& out) noexcept {
    Array<AssetId> before(allocator);
    if (auto listed = packages.CollectOpen(before); !listed) {
        return listed;
    }

    auto read = ReadClip(packages, asset, out);
    auto closed = packages.CloseTemporary(before.View());
    if (!read) {
        return read;
    }

    return closed;
}

} // namespace

Result<UniquePtr<AssetThumbnailJob>> MakeSoundThumbnail(const AssetThumbnailArgs& args) noexcept {
    using Made = Result<UniquePtr<AssetThumbnailJob>>;
    if (args.packages == nullptr || !args.work.IsBound()) {
        return Made::Failure(ErrorCode::NotReady);
    }

    auto painting = SharedPtr<SoundPainting>::TryMake(args.allocator, args.allocator,
                                                      static_cast<uint32>(args.maxSize));
    if (!painting) {
        return Made::Failure(painting.Error());
    }

    if (auto found = FindSource(*args.packages, args.asset, args.allocator, *painting.Value());
        !found) {
        return Made::Failure(found.Error());
    }

    return StartThumbnailPainting(args, SharedPtr<AssetThumbnailPainting>(Move(painting.Value())));
}

} // namespace rocks::editor
