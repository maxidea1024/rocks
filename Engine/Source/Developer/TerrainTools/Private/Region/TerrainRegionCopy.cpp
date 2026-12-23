// 지형의 한 부분 복사(Docs/Design/Terrain 8.9.7절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../World/TerrainLayerWeights.h"
#include "../World/TerrainSculptAccess.h"
#include "TerrainRegionTaps.h"

#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/TerrainHeightCodec.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/Region/TerrainRegionCopy.h>
#include <TerrainTools/Region/TerrainRegionFrame.h>
#include <TerrainTools/Sculpt/TerrainLayerHeights.h>
#include <TerrainTools/World/TerrainBrushSpace.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <World/World.h>

namespace rocks {

namespace {

// 지형의 칠 layer 목록과 구멍이다. 겹치지 않는다.
Result<void> RegionCopyLayers(const TerrainInfo& info,
                              Array<TerrainRegionClipLayer>& out) noexcept {
    const auto add = [&out](const AssetId& layerInfo) noexcept -> Result<void> {
        for (const TerrainRegionClipLayer& known : out) {
            if (known.layerInfo == layerInfo) {
                return Result<void>::Success();
            }
        }

        TerrainRegionClipLayer layer;
        layer.layerInfo = layerInfo;
        return out.TryPushBack(Move(layer));
    };

    for (usize index = 0; index < info.LayerCount(); ++index) {
        const AssetId& layerInfo = info.LayerAt(index).layerInfo;
        if (layerInfo.IsNull()) {
            continue;
        }

        if (auto added = add(layerInfo); !added) {
            return added;
        }
    }

    return add(EngineTerrainHoleLayerId);
}

// 상자를 복사하는 동안의 값이다.
class RegionCopyJob {
public:
    RegionCopyJob(const TerrainWorldEdit& edit, const Guid& layerGuid,
                  const TerrainRegionFrame& frame, const IntRect& read, Span<const float> mask,
                  TerrainRegionClip& clip) noexcept
        : edit_(edit), layerGuid_(layerGuid), frame_(frame), read_(read), mask_(mask), clip_(clip) {
    }

    // 결과는 비율이 0보다 큰 샘플이 있는지다.
    Result<bool> Heights() noexcept {
        auto heights = TerrainLayerHeights::Read(edit_, layerGuid_, read_, false);
        if (!heights) {
            return Result<bool>::Failure(heights.Error());
        }

        if (auto found = FindVertices(heights.Value().HasGaps()); !found) {
            return Result<bool>::Failure(found.Error());
        }

        const usize count =
            static_cast<usize>(clip_.samples.x) * static_cast<usize>(clip_.samples.y);
        if (auto resized = clip_.heights.TryResize(count); !resized) {
            return Result<bool>::Failure(resized.Error());
        }

        if (auto resized = clip_.ratios.TryResize(count); !resized) {
            return Result<bool>::Failure(resized.Error());
        }

        bool hasAny = false;
        bool isWhole = true;
        const TerrainLayerHeights& values = heights.Value();
        Each([&](usize sample, const TerrainRegionTaps& taps) noexcept {
            double ratio = 0.0;
            const double local = Mix(
                taps,
                [&](IntVec2 vertex) noexcept {
                    return static_cast<double>(
                        TerrainHeightCodec::ToLocalHeight(values.Before(vertex.x, vertex.y)));
                },
                ratio);
            clip_.ratios[sample] = static_cast<float>(math::Clamp(ratio, 0.0, 1.0));
            isWhole = isWhole && clip_.ratios[sample] == 1.0f;
            if (clip_.ratios[sample] > 0.0f) {
                hasAny = true;
                clip_.heights[sample] =
                    static_cast<float>(math::Clamp(frame_.ToBoxHeight(local), 0.0, 1.0));
            }
        });

        if (isWhole) {
            clip_.ratios.Empty();
        }

        return Result<bool>::Success(hasAny);
    }

    Result<void> Weights(TerrainRegionClipLayer& layer) noexcept {
        auto weights = TerrainLayerWeights::Read(edit_, layerGuid_, layer.layerInfo, read_);
        if (!weights) {
            return Result<void>::Failure(weights.Error());
        }

        if (auto resized = layer.weights.TryResize(clip_.SampleCount()); !resized) {
            return resized;
        }

        bool isPainted = false;
        const TerrainLayerWeights& values = weights.Value();
        Each([&](usize sample, const TerrainRegionTaps& taps) noexcept {
            if (!(clip_.RatioAt(sample) > 0.0f)) {
                return;
            }

            double ratio = 0.0;
            const double mixed = Mix(
                taps,
                [&](IntVec2 vertex) noexcept {
                    return static_cast<double>(values.Before(vertex.x, vertex.y));
                },
                ratio);
            layer.weights[sample] = static_cast<uint8>(math::Floor(mixed + 0.5));
            isPainted = isPainted || layer.weights[sample] > 0;
        });

        if (!isPainted) {
            layer.weights.Empty();
        }

        return Result<void>::Success();
    }

private:
    // component가 없는 정점을 적어 둔다. 모두 있으면 비워 둔다.
    Result<void> FindVertices(bool hasGaps) noexcept {
        if (!hasGaps) {
            return Result<void>::Success();
        }

        if (auto reserved = covered_.TryReserve(static_cast<usize>(read_.Area())); !reserved) {
            return reserved;
        }

        for (int32 y = read_.min.y; y < read_.max.y; ++y) {
            for (int32 x = read_.min.x; x < read_.max.x; ++x) {
                // 자리를 확보했다.
                (void)covered_.TryPushBack(TerrainLayerWeights::HasVertex(edit_, IntVec2(x, y)));
            }
        }

        return Result<void>::Success();
    }

    template <typename Visit>
    void Each(Visit&& visit) const noexcept {
        usize sample = 0;
        for (int32 y = 0; y < clip_.samples.y; ++y) {
            for (int32 x = 0; x < clip_.samples.x; ++x, ++sample) {
                visit(sample, TerrainRegionTaps::At(
                                  frame_.SampleVertex(IntVec2(x, y), clip_.samples), read_));
            }
        }
    }

    // 있는 정점만 섞은 값이다. ratio는 정점이 있고 mask가 덮는 몫이다.
    template <typename Read>
    double Mix(const TerrainRegionTaps& taps, Read&& read, double& ratio) const noexcept {
        double sum = 0.0;
        double share = 0.0;
        for (usize index = 0; index < taps.count; ++index) {
            const IntVec2 vertex = taps.cells[index];
            const usize place = static_cast<usize>(vertex.y - read_.min.y) *
                                    static_cast<usize>(read_.max.x - read_.min.x) +
                                static_cast<usize>(vertex.x - read_.min.x);
            if (!covered_.IsEmpty() && !covered_[place]) {
                continue;
            }

            const double weight = taps.weights[index];
            sum += weight * read(vertex);
            share += weight;
            ratio += mask_.IsEmpty() ? weight : weight * static_cast<double>(mask_[place]);
        }

        return share > 0.0 ? sum / share : 0.0;
    }

    const TerrainWorldEdit& edit_;
    const Guid& layerGuid_;
    const TerrainRegionFrame& frame_;
    const IntRect read_;
    Span<const float> mask_;
    TerrainRegionClip& clip_;
    Array<bool> covered_{TerrainAllocator()};
};

} // namespace

Result<SharedPtr<const TerrainRegionClip>>
CopyTerrainRegion(World& world, const Guid& terrainGuid, const Guid& layerGuid,
                  const TerrainRegionBox& box, const TerrainRegionCopyOptions& options) noexcept {
    using CopyResult = Result<SharedPtr<const TerrainRegionClip>>;
    if (auto entered = world.Objects().CheckEditEntry(world.Access()); !entered) {
        return CopyResult::Failure(entered.Error());
    }

    auto* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    const Optional<TerrainBrushSpace> space = subsystem != nullptr
                                                  ? TerrainBrushSpace::Of(*subsystem, terrainGuid)
                                                  : Optional<TerrainBrushSpace>();
    if (!space) {
        return CopyResult::Failure(ErrorCode::NotFound);
    }

    auto framed = TerrainRegionFrame::Of(box, *space);
    if (!framed) {
        return CopyResult::Failure(framed.Error());
    }

    const TerrainRegionFrame& frame = framed.Value();
    const IntVec2 samples = frame.SampleCount();
    if (samples.x > TerrainRegionClip::MaxSide || samples.y > TerrainRegionClip::MaxSide ||
        static_cast<int64>(samples.x) * static_cast<int64>(samples.y) >
            TerrainRegionClip::MaxSamples) {
        return CopyResult::Failure(ErrorCode::CapacityExceeded);
    }

    // 샘플은 상자의 안쪽에 있으므로 섞는 정점은 상자에서 1 안이다.
    TerrainRegionFrame wide = frame;
    wide.size = Vec2d(frame.size.x + 2.0, frame.size.y + 2.0);
    const IntRect read = wide.Vertices(space->extent);
    if (read.IsEmpty()) {
        return CopyResult::Success(SharedPtr<const TerrainRegionClip>());
    }

    auto made = SharedPtr<TerrainRegionClip>::TryMake(TerrainAllocator());
    if (!made) {
        return CopyResult::Failure(made.Error());
    }

    TerrainRegionClip& clip = *made.Value();
    auto id = TryNewGuid();
    if (!id) {
        return CopyResult::Failure(id.Error());
    }

    clip.id = id.Value();
    clip.samples = samples;
    clip.spacing = Vec2d(frame.size.x * space->VertexSpacing() / samples.x,
                         frame.size.y * space->VertexSpacing() / samples.y);
    if (options.copiesAllLayers) {
        if (auto listed = RegionCopyLayers(*space->info, clip.layers); !listed) {
            return CopyResult::Failure(listed.Error());
        }
    }

    const TerrainVertexRect vertices = TerrainSculptAccess::Inclusive(read);
    Array<float> mask(TerrainAllocator());
    if (const TerrainSelection& selection = space->info->Selection();
        options.usesRegion && selection.HasAnyRegion()) {
        if (auto resized = mask.TryResize(static_cast<usize>(read.Area())); !resized) {
            return CopyResult::Failure(resized.Error());
        }

        if (auto masked = selection.ReadRegion(vertices.min, vertices.max,
                                               Span<float>(mask.Data(), mask.Size()));
            !masked) {
            return CopyResult::Failure(masked.Error());
        }
    }

    TerrainDiscardChangeSink discard;
    auto opened = TerrainWorldEdit::Open(world, terrainGuid, vertices, discard);
    if (!opened) {
        return CopyResult::Failure(opened.Error());
    }

    RegionCopyJob job(opened.Value(), layerGuid, frame, read, mask.View(), clip);
    auto copied = job.Heights();
    if (!copied) {
        return CopyResult::Failure(copied.Error());
    }

    if (!copied.Value()) {
        return CopyResult::Success(SharedPtr<const TerrainRegionClip>());
    }

    for (TerrainRegionClipLayer& layer : clip.layers) {
        if (auto weighed = job.Weights(layer); !weighed) {
            return CopyResult::Failure(weighed.Error());
        }
    }

    return CopyResult::Success(SharedPtr<const TerrainRegionClip>(Move(made.Value())));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
