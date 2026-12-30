#include <StaticLightingWorld/VolumeLightmapLoad.h>

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <StaticLighting/Volume/VolumeLightmapEntry.h>

namespace rocks {

namespace volume_lightmap_load_cpp {

// layers_의 차례다. 벽돌 층은 PackedVolumeLayer의 차례 그대로 이어진다.
inline constexpr usize IndirectionLayer = 0;
inline constexpr usize FirstBrickLayer = 1;
inline constexpr usize FirstShLayer = FirstBrickLayer + 1;
inline constexpr usize SkyLayer = FirstShLayer + VolumeLightmapShLayerCount;
inline constexpr usize ShadowingLayer = SkyLayer + 1;

} // namespace volume_lightmap_load_cpp

VolumeLightmapLoad::VolumeLightmapLoad(Allocator& allocator) noexcept
    : positions_(allocator), buffer_(allocator) {
}

Result<SharedPtr<VolumeLightmapLoad>>
VolumeLightmapLoad::Start(Allocator& allocator, AssetManager& manager,
                          const VolumeLightmapFound& found, BulkReadPriority priority) noexcept {
    using Started = Result<SharedPtr<VolumeLightmapLoad>>;
    if (!found.IsFound() || found.lease == nullptr) {
        return Started::Failure(ErrorCode::InvalidArgument);
    }

    auto made = SharedPtr<VolumeLightmapLoad>::TryMake(allocator, allocator);
    if (!made) {
        return made;
    }

    const SharedPtr<VolumeLightmapLoad>& load = made.Value();
    if (auto opened = load->Open(manager, found); !opened) {
        return Started::Failure(opened.Error());
    }

    if (auto read = load->Read(manager, load, priority); !read) {
        load->Cancel();
        return Started::Failure(read.Error());
    }

    return made;
}

Result<void> VolumeLightmapLoad::Open(AssetManager& manager,
                                      const VolumeLightmapFound& found) noexcept {
    using namespace volume_lightmap_load_cpp;
    const VolumeLightmapData& data = found.entry->data;
    header_.bounds = data.bounds;
    header_.indirectionDimensions = data.indirectionDimensions;
    header_.brickSize = data.brickSize;
    header_.brickDataDimensions = data.brickDataDimensions;
    if (auto copied = positions_.TryAppend(data.subLevelBrickPositions.View()); !copied) {
        return copied;
    }

    auto lease = manager.DuplicateLease(*found.lease);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    lease_ = Move(lease.Value());
    const bool isPacked = found.packed != nullptr;
    layers_[IndirectionLayer].format = data.indirection.Format();
    sources_[0].data = isPacked ? *found.packed : data.indirection.data;
    for (usize index = 0; index < PackedVolumeLayerCount; ++index) {
        const VolumeLightmapLayer& layer = PackedVolumeLayer(data, index);
        layers_[FirstBrickLayer + index].format = layer.Format();
        if (!isPacked) {
            sources_[FirstBrickLayer + index].data = layer.data;
        }
    }

    if (auto resolved = Resolve(manager); !resolved) {
        return resolved;
    }

    if (!isPacked) {
        for (usize index = 0; index < LayerCount; ++index) {
            layers_[index].texels = sources_[index].bytes;
        }

        return Result<void>::Success();
    }

    // 층의 크기의 합이 bulk의 크기와 같은 것은 몫을 읽을 때 보았다(ReadLightingPart).
    Span<const uint8> rest = sources_[0].bytes;
    for (usize index = 0; index < PackedVolumeLayerCount; ++index) {
        const auto size = static_cast<usize>(PackedVolumeLayer(data, index).data.rawBytes);
        if (size > rest.Size()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        layers_[FirstBrickLayer + index].texels = rest.Left(size);
        rest = rest.Slice(size, rest.Size() - size);
    }

    return Result<void>::Success();
}

Result<void> VolumeLightmapLoad::Resolve(AssetManager& manager) noexcept {
    Result<void> resolved = Result<void>::Success();
    usize streamedBytes = 0;
    const auto opened = manager.With(lease_, [&](ObjectHandle) noexcept {
        ObjectRegistry& registry = manager.Registry();
        auto package = registry.Resolve<Package>(registry.OwnerAccess(), lease_.Package());
        if (!package) {
            resolved = Result<void>::Failure(package.Error());
            return;
        }

        auto borrowed = package.Value().Get();
        if (!borrowed) {
            resolved = Result<void>::Failure(borrowed.Error());
            return;
        }

        for (Source& source : sources_) {
            if (source.data.IsEmpty()) {
                continue;
            }

            auto bytes = borrowed.Value()->BulkBytes(source.data);
            if (bytes) {
                source.bytes = bytes.Value();
                continue;
            }

            // sidecar bulk는 메모리에 없다.
            if (bytes.Error() != ErrorCode::Unsupported) {
                resolved = Result<void>::Failure(bytes.Error());
                return;
            }

            source.isStreamed = true;
            source.offset = streamedBytes;
            streamedBytes += static_cast<usize>(source.data.rawBytes);
        }
    });
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    if (!resolved) {
        return resolved;
    }

    if (auto sized = buffer_.TryResize(streamedBytes); !sized) {
        return sized;
    }

    for (Source& source : sources_) {
        if (source.isStreamed) {
            source.bytes = Span<const uint8>(buffer_.Data() + source.offset,
                                             static_cast<usize>(source.data.rawBytes));
        }
    }

    return Result<void>::Success();
}

Result<void> VolumeLightmapLoad::Read(AssetManager& manager,
                                      const SharedPtr<VolumeLightmapLoad>& self,
                                      BulkReadPriority priority) noexcept {
    uint32 count = 0;
    for (const Source& source : sources_) {
        count += source.isStreamed ? 1u : 0u;
    }

    remaining_.Store<platform::MemoryOrder::Relaxed>(count);
    for (Source& source : sources_) {
        if (!source.isStreamed) {
            continue;
        }

        auto bulk = manager.OpenStreamedBulk(lease_, source.data);
        if (!bulk) {
            return Result<void>::Failure(bulk.Error());
        }

        source.owner = self;
        const Span<uint8> destination(buffer_.Data() + source.offset,
                                      static_cast<usize>(source.data.rawBytes));
        // 손잡이가 파일을 쥐므로 StreamedBulk는 읽기를 시작한 뒤 놓아도 된다.
        auto handle = bulk.Value().Read(0, destination, priority, &OnRead, &source);
        if (!handle) {
            source.owner.Reset();
            return Result<void>::Failure(handle.Error());
        }

        source.handle = Move(handle.Value());
    }

    return Result<void>::Success();
}

void VolumeLightmapLoad::OnRead(void* context, const BulkReadResult& result) noexcept {
    Source& source = *static_cast<Source*>(context);
    // 이 함수가 끝날 때까지 객체를 쥔다. 쓰는 쪽이 이미 놓았으면 여기서 사라진다.
    const SharedPtr<VolumeLightmapLoad> self = Move(source.owner);
    ErrorCode error = result.error;
    if (error == ErrorCode::None && result.bytes != source.data.rawBytes) {
        error = ErrorCode::CorruptData;
    }

    if (error != ErrorCode::None) {
        // 첫 오류만 남긴다.
        uint32 none = static_cast<uint32>(ErrorCode::None);
        (void)self->error_
            .CompareExchangeStrong<platform::MemoryOrder::Relaxed, platform::MemoryOrder::Relaxed>(
                none, static_cast<uint32>(error));
    }

    (void)self->remaining_.FetchSub<platform::MemoryOrder::Release>(1u);
}

VolumeLightmapLoad::State VolumeLightmapLoad::Poll() noexcept {
    if (remaining_.Load<platform::MemoryOrder::Acquire>() != 0) {
        return State::Loading;
    }

    for (Source& source : sources_) {
        source.handle = BulkReadHandle();
    }

    return Error() == ErrorCode::None ? State::Ready : State::Failed;
}

ErrorCode VolumeLightmapLoad::Error() const noexcept {
    return static_cast<ErrorCode>(error_.Load<platform::MemoryOrder::Acquire>());
}

void VolumeLightmapLoad::Cancel() noexcept {
    for (Source& source : sources_) {
        source.handle.Cancel();
    }
}

VolumeLightmapView VolumeLightmapLoad::View() const noexcept {
    using namespace volume_lightmap_load_cpp;
    VolumeLightmapView view = header_;
    view.indirection = layers_[IndirectionLayer].texels;
    view.ambientVector = layers_[FirstBrickLayer];
    view.skyBentNormal = layers_[SkyLayer];
    view.directionalLightShadowing = layers_[ShadowingLayer];
    for (uint32 index = 0; index < VolumeLightmapShLayerCount; ++index) {
        view.shCoefficients[index] = layers_[FirstShLayer + index];
    }

    return view;
}

} // namespace rocks
