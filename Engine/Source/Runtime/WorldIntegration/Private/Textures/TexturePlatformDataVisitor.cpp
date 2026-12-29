#include <WorldIntegration/Textures/TexturePlatformDataVisitor.h>

#include "LeasedTexture.h"

#include <AssetRuntime/StreamedBulk.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>

namespace rocks {

namespace {

// visit 전에 읽어 둔 sidecar mip 하나다.
struct LoadedMip {
    explicit LoadedMip(Allocator& allocator) noexcept : bytes(allocator) {
    }

    BulkDataRef ref;
    Array<uint8> bytes;
    ErrorCode error = ErrorCode::None;
};

struct LoadedMipReader {
    const Package* package = nullptr;
    Span<const LoadedMip> mips;
};

Result<Span<const uint8>> ReadLoadedMip(void* context, const BulkDataRef& ref) noexcept {
    const auto& reader = *static_cast<const LoadedMipReader*>(context);
    for (const LoadedMip& mip : reader.mips) {
        if (mip.ref.bulkId == ref.bulkId) {
            return mip.error == ErrorCode::None
                       ? Result<Span<const uint8>>::Success(mip.bytes.View())
                       : Result<Span<const uint8>>::Failure(mip.error);
        }
    }

    return reader.package->BulkBytes(ref);
}

Result<void> ReadSidecarMip(AssetManager& manager, const AssetLease& lease,
                            LoadedMip& mip) noexcept {
    auto bulk = manager.OpenStreamedBulk(lease, mip.ref);
    if (!bulk) {
        return Result<void>::Failure(bulk.Error());
    }

    if (auto sized = mip.bytes.TryResize(static_cast<usize>(bulk.Value().Bytes())); !sized) {
        return sized;
    }

    return bulk.Value().ReadBlocking(0, mip.bytes.View());
}

} // namespace

Result<void> VisitTexturePlatformData(Allocator& allocator, AssetManager& manager,
                                      const AssetLease& lease, TexturePlatformDataVisitor visit,
                                      void* context) noexcept {
    if (!lease.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<LoadedMip> loaded(allocator);
    Result<void> listed = Result<void>::Success();
    auto opened = WithLeasedTexture(
        manager, lease,
        [&](const Texture& asset, const Package& package, const TextureLightProfile*) noexcept {
            for (const TextureMipData& mip : asset.platformData.mips) {
                if (listed && IsStreamingSidecar(package, mip.bulk)) {
                    auto added = loaded.TryEmplaceBack(allocator);
                    listed = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
                    if (added) {
                        added.Value()->ref = mip.bulk;
                    }
                }
            }
        });
    if (!opened || !listed) {
        return opened ? Move(listed) : Move(opened);
    }

    // 막는 읽기는 패키지를 열어 둔 채로 하지 않는다.
    for (LoadedMip& mip : loaded) {
        if (auto read = ReadSidecarMip(manager, lease, mip); !read) {
            // 메모리가 모자란 것은 그 mip의 문제가 아니다.
            if (read.Error() == ErrorCode::OutOfMemory) {
                return read;
            }

            mip.error = read.Error();
        }
    }

    return WithLeasedTexture(
        manager, lease,
        [&](const Texture& asset, const Package& package, const TextureLightProfile*) noexcept {
            LoadedMipReader reader{&package, loaded.View()};
            visit(context, asset.platformData, &ReadLoadedMip, &reader);
        });
}

} // namespace rocks
