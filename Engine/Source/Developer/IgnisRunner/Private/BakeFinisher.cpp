#include "BakeFinisher.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <IgnisCore/Backend/BakeResultFile.h>
#include <IgnisCore/Backend/BakeShadowChannelWidth.h>
#include <IgnisCore/Backend/BakeShadowUnitFile.h>
#include <IgnisCore/Backend/BakeUnitFile.h>
#include <IgnisCore/Lightmap/BakePostProcessVersion.h>
#include <IgnisCore/Lightmap/BakedAllocationFile.h>
#include <IgnisCore/Lightmap/LightmapEncode.h>
#include <IgnisCore/Lightmap/LightmapQuantizer.h>
#include <IgnisCore/Lightmap/LightmapTexelMarkFile.h>
#include <IgnisCore/Lightmap/ListRelevantStaticLights.h>
#include <IgnisCore/Lightmap/PadLightmapBorder.h>
#include <IgnisCore/Lightmap/ResolveLightmapTexel.h>
#include <ContentHashing/ContentHasher.h>

#include "SerialWorkSplitter.h"

namespace rocks::ignis {

namespace BakeFinisher_cpp {

// 이보다 큰 할당은 하나씩 처리하고 안쪽을 나눈다.
constexpr uint64 LargeTexels = 65536;
constexpr uint64 MaxBatchTexels = 4194304;
constexpr usize MinBatchAllocations = 16;
constexpr usize BatchAllocationsPerThread = 2;
constexpr usize ColorBytes = 4;
// 한 변이 이 이하인 할당은 테두리가 없다(PadLightmapBorder).
constexpr usize MaxSizeWithoutBorder = 2;
// denoise하는 동안 할당의 texel 값 말고 texel마다 더 드는 메모리의 어림값이다(단위 파일·인코딩한
// 층).
constexpr uint64 ExtraBytesPerTexel = 64;
// 진행률에서 누적 값 읽기에 세는 몫이다. 나머지는 할당을 끝내고 센다.
constexpr uint64 ResolveWorkPerTexel = BakeFinishWorkPerTexel / 2;

// 색을 텍스처 원본 형식인 RGBA8 byte로 적는다.
void StoreColor(Array<uint8>& layer, usize texel, const Color& color) noexcept {
    uint8* out = &layer[texel * ColorBytes];
    out[0] = color.r;
    out[1] = color.g;
    out[2] = color.b;
    out[3] = color.a;
}

bool HasLight(const LightmapTexelValue& texel) noexcept {
    return texel.mapped && (texel.coefficients[LightmapHqCoefficientIndex] != Vec3() ||
                            texel.coefficients[LightmapLqCoefficientIndex] != Vec3());
}

LightmapTexelMark MarkOf(LightmapTexelState state) noexcept {
    switch (state) {
    case LightmapTexelState::Empty:
        break;
    case LightmapTexelState::Invalid:
        return LightmapTexelMark::Invalid;
    case LightmapTexelState::Valid:
        return LightmapTexelMark::Valid;
    }

    return LightmapTexelMark::Empty;
}

// PadLightmapBorder가 채우는 바깥 한 줄을 표시한다.
void MarkBorder(Span<uint8> marks, usize width, usize height) noexcept {
    if (width <= MaxSizeWithoutBorder || height <= MaxSizeWithoutBorder) {
        return;
    }

    constexpr auto Border = static_cast<uint8>(LightmapTexelMark::Border);
    for (usize x = 0; x < width; ++x) {
        marks[x] = Border;
        marks[(height - 1) * width + x] = Border;
    }

    for (usize y = 0; y < height; ++y) {
        marks[y * width] = Border;
        marks[y * width + width - 1] = Border;
    }
}

void SetChannel(Vec4& value, uint32 channel, float channelValue) noexcept {
    float* const channels[StaticShadowChannelCount] = {&value.x, &value.y, &value.z, &value.w};
    *channels[channel] = channelValue;
}

} // namespace BakeFinisher_cpp

BakeFinisher::BakeFinisher(const Input& input, BakeWorkSplitter& pool,
                           Allocator& allocator) noexcept
    : input_(input), pool_(pool), allocator_(allocator), sources_(allocator), finished_(allocator),
      pending_(allocator) {
    const StringView identity = input.denoiser.Identity();
    denoiserHash_ = ContentHasher::Hash(
        Span<const uint8>(reinterpret_cast<const uint8*>(identity.Data()), identity.ByteCount()));
}

ErrorCode BakeFinisher::Prepare() noexcept {
    const usize count = input_.scene.allocations.Size();
    if (!sources_.TryResize(count) || !finished_.TryResize(count)) {
        return ErrorCode::OutOfMemory;
    }

    ConnectUnits();
    return FindReusable();
}

void BakeFinisher::ConnectUnits() noexcept {
    // 라이트맵 단위는 할당 순서라 한 할당의 것이 이어져 있다.
    for (const BakeWorkUnit& unit : input_.units) {
        if (unit.kind == BakeWorkUnitKind::Lightmap) {
            Sources& sources = sources_[unit.allocation];
            sources.firstLightmap = sources.lightmapCount == 0 ? unit.index : sources.firstLightmap;
            ++sources.lightmapCount;
        } else if (unit.kind == BakeWorkUnitKind::StaticShadow) {
            sources_[unit.allocation].shadow = unit.index;
        }
    }
}

ErrorCode BakeFinisher::FindReusable() noexcept {
    const usize count = sources_.Size();
    Array<uint8> reusable(allocator_);
    if (!reusable.TryResize(count) || !pending_.TryReserve(count)) {
        return ErrorCode::OutOfMemory;
    }

    const auto lightCount = static_cast<uint32>(input_.scene.lights.Size());
    const ErrorCode error = pool_.ForEach(count, [&](usize index) noexcept {
        const auto allocation = static_cast<uint32>(index);
        BakedAllocationKey key;
        ErrorCode found = MakeKey(allocation, key);
        bool isReusable = false;
        if (found == ErrorCode::None) {
            found = input_.store.LoadAllocation(key, lightCount, finished_[index], isReusable,
                                                allocator_);
        }

        reusable[index] = isReusable ? 1 : 0;
        if (isReusable) {
            pool_.AddProgress(TexelCountOf(allocation) * BakeFinishWorkPerTexel);
        }

        return found;
    });
    for (usize index = 0; index < count; ++index) {
        if (reusable[index] == 0) {
            (void)pending_.TryPushBack(static_cast<uint32>(index));
        }
    }

    return error;
}

uint64 BakeFinisher::TexelCountOf(uint32 allocation) const noexcept {
    return WholeBakeAllocation(input_.scene.allocations[allocation]).TexelCount();
}

ErrorCode BakeFinisher::FinishBatch() noexcept {
    using namespace BakeFinisher_cpp;
    if (TexelCountOf(pending_[next_]) > LargeTexels) {
        const auto ready = PrepareDenoiser(1, true);
        const ErrorCode error = ready ? Finish(pending_[next_], pool_) : ready.Error();
        next_ += error == ErrorCode::None ? 1 : 0;
        return error;
    }

    const usize maxCount = math::Max(MinBatchAllocations, static_cast<usize>(input_.threads) *
                                                              BatchAllocationsPerThread);
    uint32 count = 0;
    uint64 texels = 0;
    while (next_ + count < pending_.Size() && count < maxCount) {
        const uint64 next = TexelCountOf(pending_[next_ + count]);
        if (next > LargeTexels || (count > 0 && texels + next > MaxBatchTexels)) {
            break;
        }

        texels += next;
        ++count;
    }

    const auto ready = PrepareDenoiser(count, false);
    if (!ready) {
        return ready.Error();
    }

    // 함께 거를 수가 스레드보다 적으면 묶음을 그만큼으로 줄인다. 필터를 기다리는 할당이 메모리를
    // 잡고 있지 않게 한다.
    count = ready.Value() < math::Min(count, input_.threads) ? ready.Value() : count;
    const ErrorCode error = pool_.ForEach(count, [&](usize index) noexcept {
        SerialWorkSplitter splitter(pool_, input_.cancel);
        return Finish(pending_[next_ + index], splitter);
    });
    next_ += error == ErrorCode::None ? count : 0;
    return error;
}

Result<uint32> BakeFinisher::PrepareDenoiser(uint32 count, bool isSplit) noexcept {
    constexpr uint64 WorkBytesPerTexel =
        sizeof(LightmapTexelValue) + BakeFinisher_cpp::ExtraBytesPerTexel;
    constexpr uint64 TileBytes = uint64{BakeTileSize} * BakeTileSize * sizeof(LightmapTexelValue);
    const bool isTiled =
        input_.scene.settings.denoise == LightBakeDenoiseMode::DuringInteractivePreview;
    Array<BakeImageSize> images(allocator_);
    if (!images.TryReserve(count)) {
        return Result<uint32>::Failure(ErrorCode::OutOfMemory);
    }

    uint64 largest = 0;
    for (uint32 index = next_; index < next_ + count; ++index) {
        const BakeTexelRect whole = WholeBakeAllocation(input_.scene.allocations[pending_[index]]);
        largest = math::Max(largest, uint64{whole.TexelCount()});
        (void)images.TryPushBack(isTiled ? BakeImageSize{BakeTileSize, BakeTileSize}
                                         : BakeImageSize{whole.width, whole.height});
    }

    const uint32 threads = math::Max(input_.threads, 1u);
    const uint32 tiles = sources_[pending_[next_]].lightmapCount;
    BakeDenoiseBatch batch;
    batch.images = images.View();
    batch.parallel = math::Clamp(isSplit && isTiled ? tiles : count, 1u, threads);
    // 안쪽을 나누면 할당은 하나이고, 함께 도는 tile은 필터를 기다리는 동안에도 자기 값을 가진다.
    const uint64 allocationBytes = largest * WorkBytesPerTexel;
    batch.callerBytes = isSplit ? allocationBytes + (isTiled ? TileBytes * batch.parallel : 0) : 0;
    batch.callerBytesPerImage = isSplit ? 0 : allocationBytes + (isTiled ? TileBytes : 0);
    return input_.denoiser.PrepareBatch(batch);
}

ErrorCode BakeFinisher::MakeKey(uint32 allocation, BakedAllocationKey& out) const noexcept {
    const Sources& sources = sources_[allocation];
    Array<ContentHash> hashes(allocator_);
    if (!hashes.TryReserve(static_cast<usize>(sources.lightmapCount) + 1)) {
        return ErrorCode::OutOfMemory;
    }

    for (uint32 index = 0; index < sources.lightmapCount; ++index) {
        (void)hashes.TryPushBack(input_.stored[sources.firstLightmap + index].hash);
    }

    if (sources.shadow != BakeNoIndex) {
        (void)hashes.TryPushBack(input_.stored[sources.shadow].hash);
    }

    const BakeTexelRect rect = WholeBakeAllocation(input_.scene.allocations[allocation]);
    out.sceneRevision = input_.sceneRevision;
    out.postProcessVersion = BakePostProcessVersion;
    out.denoiser = denoiserHash_;
    out.allocation = allocation;
    out.width = rect.width;
    out.height = rect.height;
    out.units = HashBakeUnits(hashes.View());
    return ErrorCode::None;
}

LightmapLayers BakeFinisher::LayersOf() const noexcept {
    const Optional<BakeSky>& sky = input_.scene.sky;
    const bool isStationary =
        sky.HasValue() && sky.Value().mobility == BakeLightMobility::Stationary;
    LightmapLayers out;
    out.skyOcclusion = isStationary && sky.Value().castShadow;
    if (input_.scene.settings.supportLowQualityLightmaps) {
        out.lowQuality =
            isStationary ? LightmapLowQuality::Separate : LightmapLowQuality::SameAsHigh;
    }

    return out;
}

ErrorCode BakeFinisher::Finish(uint32 allocation, BakeWorkSplitter& splitter) noexcept {
    Work work{allocation, splitter, Array<LightmapTexelValue>(allocator_), Array<uint8>(allocator_),
              BakedAllocation(allocator_)};
    if (const ErrorCode error = MakeKey(allocation, work.baked.key); error != ErrorCode::None) {
        return error;
    }

    if (const ErrorCode error = Build(work); error != ErrorCode::None) {
        return error;
    }

    Array<uint8> bytes(allocator_);
    auto hash = WriteBakedAllocationFile(work.baked, bytes);
    if (!hash) {
        return hash.Error();
    }

    FinishedAllocation& finished = finished_[allocation];
    finished.hash = hash.Value();
    finished.coveredTexels = work.baked.coveredTexels;
    finished.invalidTexels = work.baked.invalidTexels;
    finished.layers = work.baked.layers;
    // 할당 파일보다 먼저 쓴다. 할당 파일이 있으면 다시 만들지 않으므로, 사이에 멈추면 상태만 영영
    // 없게 된다.
    if (const ErrorCode error = WriteMarks(work, finished.hash); error != ErrorCode::None) {
        return error;
    }

    if (const ErrorCode error = input_.store.WriteAllocation(allocation, bytes.View(), allocator_);
        error != ErrorCode::None) {
        hasWriteFailed_.Store<platform::MemoryOrder::Relaxed>(true);
        return error;
    }

    (void)writtenCount_.FetchAdd<platform::MemoryOrder::Relaxed>(1);
    splitter.AddProgress(TexelCountOf(allocation) *
                         (BakeFinishWorkPerTexel - BakeFinisher_cpp::ResolveWorkPerTexel));
    return ErrorCode::None;
}

ErrorCode BakeFinisher::WriteMarks(Work& work, const ContentHash& allocation) noexcept {
    const BakedAllocationKey& key = work.baked.key;
    BakeFinisher_cpp::MarkBorder(work.marks.View(), key.width, key.height);
    Array<uint8> bytes(allocator_);
    if (auto packed = WriteLightmapTexelMarkFile({allocation, key.width, key.height},
                                                 work.marks.View(), bytes);
        !packed) {
        return packed.Error();
    }

    const ErrorCode error = input_.store.WriteTexelMarks(work.allocation, bytes.View(), allocator_);
    if (error != ErrorCode::None) {
        hasWriteFailed_.Store<platform::MemoryOrder::Relaxed>(true);
    }

    return error;
}

ErrorCode BakeFinisher::Build(Work& work) noexcept {
    if (const ErrorCode error = Resolve(work); error != ErrorCode::None) {
        return error;
    }

    BakeShadowUnitData shadows(allocator_);
    if (const ErrorCode error = ReadShadows(work, shadows); error != ErrorCode::None) {
        return error;
    }

    if (auto listed = ListRelevantStaticLights(input_.scene, work.allocation,
                                               work.baked.relevantStaticLights);
        !listed) {
        return listed.Error();
    }

    // 값이 모두 0이면 denoise한 값도 0이라 먼저 판정해도 된다.
    if (!NeedsLightmap(work, shadows)) {
        return ErrorCode::None;
    }

    const LightmapLayers layers = LayersOf();
    work.baked.layers = BakedHighQualityLayer;
    work.baked.layers |= layers.lowQuality != LightmapLowQuality::None ? BakedLowQualityLayer : 0;
    work.baked.layers |= layers.skyOcclusion ? BakedSkyOcclusionLayer : 0;
    if (!work.baked.coverage.TryResize(work.baked.TexelCount())) {
        return ErrorCode::OutOfMemory;
    }

    if (const ErrorCode error = Denoise(work); error != ErrorCode::None) {
        return error;
    }

    if (auto padded =
            PadLightmapBorder(work.texels.View(), work.baked.key.width, work.baked.key.height);
        !padded) {
        return padded.Error();
    }

    if (const ErrorCode error = Encode(work); error != ErrorCode::None) {
        return error;
    }

    work.texels = Array<LightmapTexelValue>(allocator_);
    return EncodeShadows(work, shadows);
}

ErrorCode BakeFinisher::ReadUnitBytes(uint32 unit, Array<uint8>& bytes) noexcept {
    const BakeWorkUnit& source = input_.units[unit];
    BakeUnitFileHeader header;
    header.unit = source;
    header.hemispheres =
        source.kind == BakeWorkUnitKind::Lightmap
            ? BakeHemispheresOf(
                  input_.scene.instances[input_.scene.allocations[source.allocation].instance])
            : 1;
    const uint64 maxBytes =
        MaxBakeUnitFileBytes(header, static_cast<uint32>(input_.scene.lights.Size()));
    return input_.store.ReadUnit(unit, maxBytes, bytes, allocator_);
}

ErrorCode BakeFinisher::Resolve(Work& work) noexcept {
    const Sources& sources = sources_[work.allocation];
    Array<uint32> covered(allocator_);
    Array<uint32> invalid(allocator_);
    if (!work.texels.TryResize(work.baked.TexelCount()) ||
        !work.marks.TryResize(work.baked.TexelCount()) ||
        !covered.TryResize(sources.lightmapCount) || !invalid.TryResize(sources.lightmapCount)) {
        return ErrorCode::OutOfMemory;
    }

    const ErrorCode error = work.splitter.ForEach(sources.lightmapCount, [&](usize index) noexcept {
        return ResolveUnit(work, sources.firstLightmap + static_cast<uint32>(index), covered[index],
                           invalid[index]);
    });
    for (usize index = 0; index < covered.Size(); ++index) {
        work.baked.coveredTexels += covered[index];
        work.baked.invalidTexels += invalid[index];
    }

    return error;
}

ErrorCode BakeFinisher::ResolveUnit(Work& work, uint32 unit, uint32& covered,
                                    uint32& invalid) noexcept {
    Array<uint8> bytes(allocator_);
    if (const ErrorCode error = ReadUnitBytes(unit, bytes); error != ErrorCode::None) {
        return error;
    }

    auto file = ReadBakeUnitFile(bytes.View(), allocator_);
    if (!file) {
        return file.Error() == ErrorCode::OutOfMemory ? ErrorCode::OutOfMemory
                                                      : ErrorCode::CorruptData;
    }

    // 해시가 헤더까지 덮으므로 다른 단위나 다른 조건의 파일이 아니다.
    if (file.Value().hash != input_.stored[unit].hash) {
        return ErrorCode::CorruptData;
    }

    const BakeTexelRect& rect = input_.units[unit].rect;
    const uint32 hemispheres = file.Value().header.hemispheres;
    const Span<const BakeTexelAccumulator> texels = file.Value().texels.View();
    for (uint32 y = 0; y < rect.height; ++y) {
        for (uint32 x = 0; x < rect.width; ++x) {
            const usize source = (static_cast<usize>(y) * rect.width + x) * hemispheres;
            const Span<const BakeTexelAccumulator> values = texels.Slice(source, hemispheres);
            const LightmapTexelState state = GetLightmapTexelState(values);
            covered += state != LightmapTexelState::Empty ? 1 : 0;
            invalid += state == LightmapTexelState::Invalid ? 1 : 0;
            const usize target = static_cast<usize>(rect.y + y) * work.baked.key.width + rect.x + x;
            work.marks[target] = static_cast<uint8>(BakeFinisher_cpp::MarkOf(state));
            work.texels[target] = ConvertLightmapTexel(ResolveLightmapTexel(values));
        }
    }

    work.splitter.AddProgress(rect.TexelCount() * BakeFinisher_cpp::ResolveWorkPerTexel);
    return ErrorCode::None;
}

ErrorCode BakeFinisher::ReadShadows(Work& work, BakeShadowUnitData& out) noexcept {
    const uint32 unit = sources_[work.allocation].shadow;
    if (unit == BakeNoIndex) {
        return ErrorCode::None;
    }

    Array<uint8> bytes(allocator_);
    if (const ErrorCode error = ReadUnitBytes(unit, bytes); error != ErrorCode::None) {
        return error;
    }

    auto file = ReadBakeShadowUnitFile(bytes.View(),
                                       static_cast<uint32>(input_.scene.lights.Size()), allocator_);
    if (!file) {
        return file.Error() == ErrorCode::OutOfMemory ? ErrorCode::OutOfMemory
                                                      : ErrorCode::CorruptData;
    }

    if (file.Value().hash != input_.stored[unit].hash) {
        return ErrorCode::CorruptData;
    }

    out = static_cast<BakeShadowUnitData&&>(file.Value().data);
    for (const BakeShadowLight& light : out.lights) {
        if (light.state == BakeShadowState::Irrelevant &&
            !work.baked.irrelevantLights.TryPushBack(uint32{light.light})) {
            return ErrorCode::OutOfMemory;
        }
    }

    return ErrorCode::None;
}

bool BakeFinisher::NeedsLightmap(const Work& work,
                                 const BakeShadowUnitData& shadows) const noexcept {
    if (work.baked.coveredTexels == 0) {
        return false;
    }

    for (const Array<float>& channel : shadows.channels) {
        if (!channel.IsEmpty()) {
            return true;
        }
    }

    if (LayersOf().skyOcclusion || !work.baked.relevantStaticLights.IsEmpty()) {
        return true;
    }

    for (const LightmapTexelValue& texel : work.texels) {
        if (BakeFinisher_cpp::HasLight(texel)) {
            return true;
        }
    }

    return false;
}

ErrorCode BakeFinisher::Denoise(Work& work) noexcept {
    if (input_.scene.settings.denoise == LightBakeDenoiseMode::DuringInteractivePreview) {
        return DenoiseTiles(work);
    }

    return input_.denoiser.Denoise(
        BakeDenoiseImage{work.texels, work.baked.key.width, work.baked.key.height, LayersOf()},
        work.splitter, allocator_);
}

// 미리보기와 같은 값이 되게 tile마다 그 tile의 값만으로 한다(Docs/Design/Ignis 10.3절).
ErrorCode BakeFinisher::DenoiseTiles(Work& work) noexcept {
    const Sources& sources = sources_[work.allocation];
    const usize width = work.baked.key.width;
    return work.splitter.ForEach(sources.lightmapCount, [&](usize index) noexcept {
        const BakeTexelRect& rect =
            input_.units[sources.firstLightmap + static_cast<uint32>(index)].rect;
        Array<LightmapTexelValue> tile(allocator_);
        if (!tile.TryResize(static_cast<usize>(rect.TexelCount()))) {
            return ErrorCode::OutOfMemory;
        }

        const auto texelAt = [&](uint32 x, uint32 y) noexcept -> LightmapTexelValue& {
            return work.texels[(rect.y + y) * width + rect.x + x];
        };
        for (uint32 y = 0; y < rect.height; ++y) {
            for (uint32 x = 0; x < rect.width; ++x) {
                tile[static_cast<usize>(y) * rect.width + x] = texelAt(x, y);
            }
        }

        SerialWorkSplitter splitter(work.splitter, input_.cancel);
        const ErrorCode error = input_.denoiser.Denoise(
            BakeDenoiseImage{tile, rect.width, rect.height, LayersOf()}, splitter, allocator_);
        if (error != ErrorCode::None) {
            return error;
        }

        for (uint32 y = 0; y < rect.height; ++y) {
            for (uint32 x = 0; x < rect.width; ++x) {
                texelAt(x, y) = tile[static_cast<usize>(y) * rect.width + x];
            }
        }

        return ErrorCode::None;
    });
}

ErrorCode BakeFinisher::Encode(Work& work) noexcept {
    using namespace BakeFinisher_cpp;
    BakedAllocation& baked = work.baked;
    const usize width = baked.key.width;
    const usize colorBytes = baked.TexelCount() * ColorBytes;
    const uint32 lastCoefficient = (baked.layers & BakedLowQualityLayer) != 0
                                       ? LightmapCoefficientCount
                                       : LightmapLqCoefficientIndex;
    const bool hasSky = (baked.layers & BakedSkyOcclusionLayer) != 0;
    for (uint32 index = 0; index < lastCoefficient; ++index) {
        if (!baked.coefficients[index].TryResize(colorBytes)) {
            return ErrorCode::OutOfMemory;
        }
    }

    Array<LightmapTexelRange> ranges(allocator_);
    if ((hasSky && !baked.skyOcclusion.TryResize(colorBytes)) ||
        !ranges.TryResize(baked.key.height)) {
        return ErrorCode::OutOfMemory;
    }

    const ErrorCode measured = work.splitter.ForEach(ranges.Size(), [&](usize row) noexcept {
        for (usize x = 0; x < width; ++x) {
            ranges[row].Include(work.texels[row * width + x]);
        }

        return ErrorCode::None;
    });
    if (measured != ErrorCode::None) {
        return measured;
    }

    LightmapTexelRange range;
    for (const LightmapTexelRange& row : ranges) {
        range.Merge(row);
    }

    const LightmapQuantizer quantizer(range);
    baked.quantization = quantizer.Restore();
    return work.splitter.ForEach(ranges.Size(), [&](usize row) noexcept {
        for (usize texel = row * width; texel < (row + 1) * width; ++texel) {
            const QuantizedLightmapTexel quantized = quantizer.Quantize(work.texels[texel]);
            baked.coverage[texel] |= quantized.coverage != 0 ? BakedLightmapCoverage : 0;
            for (uint32 index = 0; index < lastCoefficient; ++index) {
                StoreColor(baked.coefficients[index], texel, quantized.coefficients[index]);
            }

            if (hasSky) {
                StoreColor(baked.skyOcclusion, texel, quantized.skyOcclusion);
            }
        }

        return ErrorCode::None;
    });
}

ErrorCode BakeFinisher::EncodeShadows(Work& work, BakeShadowUnitData& shadows) noexcept {
    using namespace BakeFinisher_cpp;
    BakedAllocation& baked = work.baked;
    const usize width = baked.key.width;
    for (uint32 channel = 0; channel < StaticShadowChannelCount; ++channel) {
        Array<float>& values = shadows.channels[channel];
        if (values.IsEmpty()) {
            continue;
        }

        if (!baked.shadows[channel].TryResize(values.Size())) {
            return ErrorCode::OutOfMemory;
        }

        if (auto padded = PadLightmapBorder(values.View(), baked.key.width, baked.key.height);
            !padded) {
            return padded.Error();
        }

        baked.layers |= BakedShadowLayer(channel);
        SetChannel(baked.invUniformPenumbraSize, channel,
                   1.0f / BakeShadowChannelWidth(input_.scene.lights.View(), shadows.lights.View(),
                                                 channel));
        const ErrorCode error = work.splitter.ForEach(baked.key.height, [&](usize row) noexcept {
            for (usize texel = row * width; texel < (row + 1) * width; ++texel) {
                if (values[texel] == BakeShadowNotCovered) {
                    continue;
                }

                baked.coverage[texel] |= static_cast<uint8>(BakedShadowLayer(channel));
                baked.shadows[channel][texel] = QuantizeStaticShadow(values[texel]);
            }

            return ErrorCode::None;
        });
        if (error != ErrorCode::None) {
            return error;
        }
    }

    return ErrorCode::None;
}

} // namespace rocks::ignis
