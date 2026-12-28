#include <StaticLightingWorld/VolumeLightmapLoad.h>

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <StaticLighting/Volume/VolumeLightmapEntry.h>

namespace rocks {

namespace volume_lightmap_load_cpp {

// layers_의 차례다.
inline constexpr usize IndirectionLayer = 0;
inline constexpr usize AmbientLayer = 1;
inline constexpr usize SkyLayer = 2;
inline constexpr usize ShadowingLayer = 3;
inline constexpr usize FirstShLayer = 4;

} // namespace volume_lightmap_load_cpp

VolumeLightmapLoad::VolumeLightmapLoad(Allocator& allocator) noexcept
    : positions_(allocator), buffer_(allocator) {
}

Result<SharedPtr<VolumeLightmapLoad>>
VolumeLightmapLoad::Start(Allocator& allocator, AssetManager& manager,
                          const VolumeLightmapFound& found) noexcept {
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

    if (auto read = load->Read(manager, load); !read) {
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
    const auto setLayer = [this](usize index, const VolumeLightmapLayer& layer) noexcept {
        layers_[index].view.format = layer.Format();
        layers_[index].source = layer.data;
    };
    setLayer(IndirectionLayer, data.indirection);
    setLayer(AmbientLayer, data.ambientVector);
    setLayer(SkyLayer, data.skyBentNormal);
    setLayer(ShadowingLayer, data.directionalLightShadowing);
    for (uint32 index = 0; index < VolumeLightmapShLayerCount; ++index) {
        setLayer(FirstShLayer + index, data.shCoefficients[index]);
    }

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

        for (Layer& layer : layers_) {
            if (layer.source.IsEmpty()) {
                continue;
            }

            auto bytes = borrowed.Value()->BulkBytes(layer.source);
            if (bytes) {
                layer.view.texels = bytes.Value();
                continue;
            }

            // sidecar bulk는 메모리에 없다.
            if (bytes.Error() != ErrorCode::Unsupported) {
                resolved = Result<void>::Failure(bytes.Error());
                return;
            }

            layer.isStreamed = true;
            layer.offset = streamedBytes;
            streamedBytes += static_cast<usize>(layer.source.rawBytes);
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

    for (Layer& layer : layers_) {
        if (layer.isStreamed) {
            layer.view.texels = Span<const uint8>(buffer_.Data() + layer.offset,
                                                  static_cast<usize>(layer.source.rawBytes));
        }
    }

    return Result<void>::Success();
}

Result<void> VolumeLightmapLoad::Read(AssetManager& manager,
                                      const SharedPtr<VolumeLightmapLoad>& self) noexcept {
    uint32 count = 0;
    for (const Layer& layer : layers_) {
        count += layer.isStreamed ? 1u : 0u;
    }

    remaining_.Store<platform::MemoryOrder::Relaxed>(count);
    for (Layer& layer : layers_) {
        if (!layer.isStreamed) {
            continue;
        }

        auto bulk = manager.OpenStreamedBulk(lease_, layer.source);
        if (!bulk) {
            return Result<void>::Failure(bulk.Error());
        }

        layer.owner = self;
        const Span<uint8> destination(buffer_.Data() + layer.offset,
                                      static_cast<usize>(layer.source.rawBytes));
        // 손잡이가 파일을 쥐므로 StreamedBulk는 읽기를 시작한 뒤 놓아도 된다.
        auto handle = bulk.Value().Read(0, destination, BulkReadPriority::Normal, &OnRead, &layer);
        if (!handle) {
            layer.owner.Reset();
            return Result<void>::Failure(handle.Error());
        }

        layer.handle = Move(handle.Value());
    }

    return Result<void>::Success();
}

void VolumeLightmapLoad::OnRead(void* context, const BulkReadResult& result) noexcept {
    Layer& layer = *static_cast<Layer*>(context);
    // 이 함수가 끝날 때까지 객체를 쥔다. 쓰는 쪽이 이미 놓았으면 여기서 사라진다.
    const SharedPtr<VolumeLightmapLoad> self = Move(layer.owner);
    ErrorCode error = result.error;
    if (error == ErrorCode::None && result.bytes != layer.source.rawBytes) {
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

    for (Layer& layer : layers_) {
        layer.handle = BulkReadHandle();
    }

    return Error() == ErrorCode::None ? State::Ready : State::Failed;
}

ErrorCode VolumeLightmapLoad::Error() const noexcept {
    return static_cast<ErrorCode>(error_.Load<platform::MemoryOrder::Acquire>());
}

void VolumeLightmapLoad::Cancel() noexcept {
    for (Layer& layer : layers_) {
        layer.handle.Cancel();
    }
}

VolumeLightmapView VolumeLightmapLoad::View() const noexcept {
    using namespace volume_lightmap_load_cpp;
    VolumeLightmapView view = header_;
    view.indirection = layers_[IndirectionLayer].view.texels;
    view.ambientVector = layers_[AmbientLayer].view;
    view.skyBentNormal = layers_[SkyLayer].view;
    view.directionalLightShadowing = layers_[ShadowingLayer].view;
    for (uint32 index = 0; index < VolumeLightmapShLayerCount; ++index) {
        view.shCoefficients[index] = layers_[FirstShLayer + index].view;
    }

    return view;
}

} // namespace rocks
