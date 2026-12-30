// 크기를 바꾼 지형의 component 채우기(Docs/Design/Terrain 8.9.8절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainResizeMap.h"
#include "TerrainResizeSampler.h"
#include "TerrainVertexPlace.h"
#include "TerrainVertexSource.h"

#include <Core/Error.h>
#include <Object/AssetId.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Edit/TerrainEditLayerData.h>
#include <Terrain/Edit/TerrainEditLayerWeights.h>
#include <TerrainTools/Merge/TerrainAlphaCodec.h>
#include <TerrainTools/World/TerrainWorldEdit.h>

namespace rocks {

namespace {

constexpr int32 ResizeNoSlot = -1;
// bilinear 하나가 읽는 샘플 수다.
constexpr usize ResizeBilinearTaps = 4;
// 섞기 alpha의 하위 마커 bit 수다(TerrainAlphaCodec).
constexpr uint32 ResizeAlphaShift = 2;

// 샘플의 몫으로 섞은 값이다. read(tap)은 옛 값이다.
template <typename Read>
uint32 ResizeMix(Span<const TerrainResizeTap> taps, Read&& read) noexcept {
    uint64 sum = 0;
    uint64 total = 0;
    for (const TerrainResizeTap& tap : taps) {
        sum += static_cast<uint64>(tap.weight) * read(tap);
        total += tap.weight;
    }

    return static_cast<uint32>((sum + total / 2) / total);
}

// 섞기 alpha(TerrainAlphaCodec)를 섞는다. 마커는 더할 수 없으므로 alpha에 가장 크게 기여한 샘플의
// 것이다.
template <typename Read>
uint16 ResizeMixAlpha(Span<const TerrainResizeTap> taps, Read&& read) noexcept {
    uint64 strongest = 0;
    uint16 flags = 0;
    bool isFirst = true;
    for (const TerrainResizeTap& tap : taps) {
        const uint16 packed = read(tap);
        const uint64 share =
            static_cast<uint64>(tap.weight) * static_cast<uint32>(packed >> ResizeAlphaShift);
        if (tap.weight != 0 && (isFirst || share > strongest)) {
            strongest = share;
            flags = static_cast<uint16>(packed & TerrainAlphaCodec::FlagMask);
            isFirst = false;
        }
    }

    const uint32 alpha = ResizeMix(taps, [&](const TerrainResizeTap& tap) noexcept {
        return static_cast<uint32>(read(tap) >> ResizeAlphaShift);
    });
    return static_cast<uint16>((alpha << ResizeAlphaShift) | flags);
}

} // namespace

Result<int32> TerrainResizeSampler::SlotOf(int32 component) noexcept {
    int32& slot = slots_[static_cast<usize>(component)];
    if (slot == ResizeNoSlot) {
        if (auto added = components_.TryPushBack(component); !added) {
            return Result<int32>::Failure(added.Error());
        }

        slot = static_cast<int32>(components_.Size()) - 1;
    }

    return Result<int32>::Success(slot);
}

Result<void> TerrainResizeSampler::Build(const TerrainResizeMap& map,
                                         const TerrainVertexSource& source, IntVec2 key,
                                         usize componentCount) noexcept {
    for (const int32 component : components_) {
        slots_[static_cast<usize>(component)] = ResizeNoSlot;
    }

    components_.Clear();
    if (slots_.Size() != componentCount) {
        if (auto sized = slots_.TryResize(componentCount); !sized) {
            return sized;
        }

        for (int32& slot : slots_) {
            slot = ResizeNoSlot;
        }
    }

    const int32 quads = map.next.ComponentSizeQuads();
    const usize vertexCount = static_cast<usize>(quads + 1) * static_cast<usize>(quads + 1);
    tapCount_ = map.resamples ? ResizeBilinearTaps : 1;
    taps_.Clear();
    if (auto reserved = taps_.TryReserve(vertexCount * tapCount_); !reserved) {
        return reserved;
    }

    const auto add = [&](IntVec2 vertex, uint32 weight) noexcept -> Result<void> {
        const TerrainVertexPlace place = source.Find(vertex);
        auto slot = SlotOf(place.component);
        if (!slot) {
            return Result<void>::Failure(slot.Error());
        }

        return taps_.TryPushBack(TerrainResizeTap{slot.Value(), place.index, weight});
    };

    for (int32 y = 0; y <= quads; ++y) {
        for (int32 x = 0; x <= quads; ++x) {
            const IntVec2 vertex(key.x * quads + x, key.y * quads + y);
            const IntVec2 old = map.OldVertex(vertex);
            if (!map.resamples) {
                if (auto added = add(old, 1); !added) {
                    return added;
                }

                continue;
            }

            const IntVec2 rest = map.Remainder(vertex);
            for (usize tap = 0; tap < ResizeBilinearTaps; ++tap) {
                const int32 right = static_cast<int32>(tap % 2);
                const int32 below = static_cast<int32>(tap / 2);
                const int32 shareX = right != 0 ? rest.x : quads - rest.x;
                const int32 shareY = below != 0 ? rest.y : quads - rest.y;
                // 몫이 0인 옆 정점은 칸 밖일 수 있어 읽지 않는다.
                const IntVec2 taken(shareX != 0 ? old.x + right : old.x,
                                    shareY != 0 ? old.y + below : old.y);
                if (auto added =
                        add(taken, static_cast<uint32>(shareX) * static_cast<uint32>(shareY));
                    !added) {
                    return added;
                }
            }
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainResizeSampler::CopyLayer(const TerrainWorldEdit& edit, const Guid& oldLayer,
                                             const Guid& newLayer,
                                             TerrainComponentEditData& out) noexcept {
    layers_.Clear();
    bool hasAlpha = false;
    for (const int32 component : components_) {
        const TerrainEditLayerData* layer =
            edit.EditData(static_cast<usize>(component)).FindLayer(oldLayer);
        if (layer == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        hasAlpha = hasAlpha || !layer->heightAlpha.IsEmpty();
        if (auto added = layers_.TryPushBack(layer); !added) {
            return added;
        }
    }

    auto made = out.TryAddLayer(newLayer);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    TerrainEditLayerData& target = *made.Value();
    const usize vertexCount = target.heights.Size();
    const auto tapsOf = [&](usize vertex) noexcept {
        return Span<const TerrainResizeTap>(taps_.Data() + vertex * tapCount_, tapCount_);
    };
    for (usize vertex = 0; vertex < vertexCount; ++vertex) {
        target.heights[vertex] = static_cast<uint16>(
            ResizeMix(tapsOf(vertex), [&](const TerrainResizeTap& tap) noexcept {
                return static_cast<uint32>(
                    layers_[static_cast<usize>(tap.slot)]->heights[static_cast<usize>(tap.index)]);
            }));
    }

    if (hasAlpha) {
        if (auto sized = target.heightAlpha.TryResize(vertexCount); !sized) {
            return sized;
        }

        for (usize vertex = 0; vertex < vertexCount; ++vertex) {
            // 평면이 없는 component는 alpha 0이다(병합과 같다).
            target.heightAlpha[vertex] =
                ResizeMixAlpha(tapsOf(vertex), [&](const TerrainResizeTap& tap) noexcept -> uint16 {
                    const Array<uint16>& plane = layers_[static_cast<usize>(tap.slot)]->heightAlpha;
                    return plane.IsEmpty() ? uint16{0} : plane[static_cast<usize>(tap.index)];
                });
        }
    }

    for (const TerrainEditLayerData* layer : layers_) {
        for (const TerrainEditLayerWeights& weights : layer->weights) {
            if (target.FindWeights(weights.layerInfo) != nullptr) {
                continue;
            }

            if (auto copied = CopyWeights(weights.layerInfo, target, vertexCount); !copied) {
                return copied;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainResizeSampler::CopyWeights(const AssetId& layerInfo, TerrainEditLayerData& out,
                                               usize vertexCount) noexcept {
    const auto planeOf = [&](const TerrainResizeTap& tap) noexcept {
        return layers_[static_cast<usize>(tap.slot)]->FindWeights(layerInfo);
    };
    const auto weightAt = [&](const TerrainResizeTap& tap) noexcept -> uint32 {
        const TerrainEditLayerWeights* plane = planeOf(tap);
        return plane != nullptr ? plane->weights[static_cast<usize>(tap.index)] : 0u;
    };
    const auto tapsOf = [&](usize vertex) noexcept {
        return Span<const TerrainResizeTap>(taps_.Data() + vertex * tapCount_, tapCount_);
    };

    bool hasAlpha = false;
    for (const TerrainEditLayerData* layer : layers_) {
        const TerrainEditLayerWeights* plane = layer->FindWeights(layerInfo);
        hasAlpha = hasAlpha || (plane != nullptr && !plane->alpha.IsEmpty());
    }

    auto added = out.TryAddWeights(layerInfo, vertexCount);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    TerrainEditLayerWeights& target = *added.Value();
    bool isPainted = false;
    for (usize vertex = 0; vertex < vertexCount; ++vertex) {
        const uint32 value = ResizeMix(tapsOf(vertex), weightAt);
        target.weights[vertex] = static_cast<uint8>(value);
        isPainted = isPainted || value != 0;
    }

    if (hasAlpha) {
        if (auto sized = target.alpha.TryResize(vertexCount); !sized) {
            return sized;
        }

        for (usize vertex = 0; vertex < vertexCount; ++vertex) {
            // 평면이 없으면 alpha 1의 더하기다.
            target.alpha[vertex] =
                ResizeMixAlpha(tapsOf(vertex), [&](const TerrainResizeTap& tap) noexcept -> uint16 {
                    const TerrainEditLayerWeights* plane = planeOf(tap);
                    return plane != nullptr && !plane->alpha.IsEmpty()
                               ? plane->alpha[static_cast<usize>(tap.index)]
                               : TerrainAlphaCodec::PackedOpaqueAdditive;
                });
        }
    } else if (!isPainted) {
        (void)out.weights.TryPopBack();
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
