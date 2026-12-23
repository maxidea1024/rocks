#include <IgnisCore/Atlas/GenerateLightmapMips.h>

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>

namespace rocks::ignis {

namespace GenerateLightmapMips_cpp {

using Level = LightmapMipChain::Level;

constexpr uint32 ColorBytes = 4;
constexpr uint32 MaxTexelBytes = 4;
// 덮인 texel의 덮음이다(UE — 색은 int8에 담는 127, 그림자는 255).
constexpr int16 ColorCoverage = 127;
constexpr int16 ShadowCoverage = 255;
// 이웃으로 채운 texel이다. 같은 단계의 다른 texel이 다시 읽지 않는다.
constexpr int16 FilledCoverage = -1;

// 가까운 정수로 반올림한 평균이다. 가운데는 올린다.
uint8 RoundedMean(uint64 sum, uint64 weight) noexcept {
    return static_cast<uint8>((2 * sum + weight) / (2 * weight));
}

// 거친 mip의 texel 하나가 덮는 고운 mip의 상자다.
struct Box {
    uint32 stepX;
    uint32 stepY;
};

Box BoxOf(const Level& fine, const Level& coarse) noexcept {
    return Box{fine.width / coarse.width, fine.height / coarse.height};
}

// 거친 texel의 byte 하나를 상자의 값에서 구한다. values와 coverage는 고운 mip의 상자 왼쪽 위
// 자리다. byte의 덮음이 texel마다 하나면 coverageStride가 1이다.
struct ByteGrid {
    const uint8* values;
    usize valueStride;
    const int16* coverage;
    usize coverageStride;
    usize width;
};

struct FilteredByte {
    uint8 value = 0;
    int16 coverage = 0;
};

FilteredByte Average(const ByteGrid& grid, const Box& box) noexcept {
    uint64 sum = 0;
    uint32 weight = 0;
    for (usize y = 0; y < box.stepY; ++y) {
        for (usize x = 0; x < box.stepX; ++x) {
            const usize texel = y * grid.width + x;
            const auto coverage = static_cast<uint32>(grid.coverage[texel * grid.coverageStride]);
            sum += static_cast<uint64>(grid.values[texel * grid.valueStride]) * coverage;
            weight += coverage;
        }
    }

    if (weight == 0) {
        return {};
    }

    return FilteredByte{RoundedMean(sum, weight),
                        static_cast<int16>(weight / (box.stepX * box.stepY))};
}

// 모든 mip을 바로 위 mip에서 만든다. coverageStride는 texel마다의 덮음 수다(1이면 byte들이 함께
// 쓴다).
void Downsample(const LightmapMipChain& chain, uint32 bytesPerTexel, uint32 coverageStride,
                Span<uint8> texels, Span<int16> coverage) noexcept {
    for (uint32 mip = 1; mip < chain.LevelCount(); ++mip) {
        const Level& fine = chain.LevelAt(mip - 1);
        const Level& coarse = chain.LevelAt(mip);
        const Box box = BoxOf(fine, coarse);
        for (uint32 y = 0; y < coarse.height; ++y) {
            for (uint32 x = 0; x < coarse.width; ++x) {
                const usize source = fine.offset + static_cast<usize>(y) * box.stepY * fine.width +
                                     static_cast<usize>(x) * box.stepX;
                const usize target = coarse.offset + static_cast<usize>(y) * coarse.width + x;
                for (uint32 channel = 0; channel < bytesPerTexel; ++channel) {
                    const uint32 coverageChannel = coverageStride == 1 ? 0 : channel;
                    const FilteredByte filtered =
                        Average(ByteGrid{&texels[source * bytesPerTexel + channel], bytesPerTexel,
                                         &coverage[source * coverageStride + coverageChannel],
                                         coverageStride, fine.width},
                                box);
                    texels[target * bytesPerTexel + channel] = filtered.value;
                    coverage[target * coverageStride + coverageChannel] = filtered.coverage;
                }
            }
        }
    }
}

// 빈 texel을 3 × 3 이웃의 가중 평균으로 채운다. 채운 texel은 다시 읽지 않는다.
class ColorDilation {
public:
    ColorDilation(const Level& level, Span<uint8> texels, Span<int16> coverage) noexcept
        : level_(level), texels_(texels), coverage_(coverage) {
    }

    void Run() noexcept {
        for (uint32 y = 0; y < level_.height; ++y) {
            for (uint32 x = 0; x < level_.width; ++x) {
                if (coverage_[IndexOf(x, y)] == 0) {
                    Fill(x, y);
                }
            }
        }
    }

private:
    // 변을 맞댄 이웃과 대각 이웃의 가중치다.
    static constexpr uint32 SideWeight = 255;
    static constexpr uint32 CornerWeight = 1;

    usize IndexOf(uint32 x, uint32 y) const noexcept {
        return level_.offset + static_cast<usize>(y) * level_.width + x;
    }

    void Fill(uint32 x, uint32 y) noexcept {
        uint64 sums[ColorBytes] = {};
        uint64 total = 0;
        const uint32 lastX = math::Min(x + 1, level_.width - 1);
        const uint32 lastY = math::Min(y + 1, level_.height - 1);
        for (uint32 row = y - math::Min(y, 1u); row <= lastY; ++row) {
            for (uint32 column = x - math::Min(x, 1u); column <= lastX; ++column) {
                const usize source = IndexOf(column, row);
                if (coverage_[source] <= 0) {
                    continue;
                }

                const bool isSide = row == y || column == x;
                const uint64 weight =
                    static_cast<uint64>(coverage_[source]) * (isSide ? SideWeight : CornerWeight);
                total += weight;
                for (uint32 channel = 0; channel < ColorBytes; ++channel) {
                    sums[channel] += weight * texels_[source * ColorBytes + channel];
                }
            }
        }

        if (total == 0) {
            return;
        }

        const usize target = IndexOf(x, y);
        coverage_[target] = FilledCoverage;
        for (uint32 channel = 0; channel < ColorBytes; ++channel) {
            texels_[target * ColorBytes + channel] = RoundedMean(sums[channel], total);
        }
    }

    const Level& level_;
    Span<uint8> texels_;
    Span<int16> coverage_;
};

// 아직 빈 texel에 한 단계 거친 mip의 값을 넣는다.
void FillFromCoarser(const Level& fine, const Level& coarse, Span<uint8> texels,
                     Span<int16> coverage) noexcept {
    const Box box = BoxOf(fine, coarse);
    for (uint32 y = 0; y < fine.height; ++y) {
        for (uint32 x = 0; x < fine.width; ++x) {
            const usize target = fine.offset + static_cast<usize>(y) * fine.width + x;
            const usize source =
                coarse.offset + static_cast<usize>(y / box.stepY) * coarse.width + x / box.stepX;
            if (coverage[target] != 0 || coverage[source] == 0) {
                continue;
            }

            coverage[target] = coverage[source];
            for (uint32 channel = 0; channel < ColorBytes; ++channel) {
                texels[target * ColorBytes + channel] = texels[source * ColorBytes + channel];
            }
        }
    }
}

struct NeighborOffset {
    int32 x;
    int32 y;
};

// 그림자의 빈 texel이 값을 가져올 이웃의 순서다. 먼저 만난 덮인 이웃을 쓴다.
constexpr NeighborOffset ShadowNeighbors[] = {{1, 0}, {0, 1},  {-1, 0},  {0, -1},
                                              {1, 1}, {-1, 1}, {-1, -1}, {1, -1}};

void FillShadows(const Level& level, uint32 bytesPerTexel, Span<uint8> texels,
                 Span<const int16> coverage) noexcept {
    const usize offset = level.offset * bytesPerTexel;
    for (uint32 y = 0; y < level.height; ++y) {
        for (uint32 index = 0; index < level.width * bytesPerTexel; ++index) {
            const usize target =
                offset + static_cast<usize>(y) * level.width * bytesPerTexel + index;
            if (coverage[target] != 0) {
                continue;
            }

            // 덮음이 버림으로 0이 된 texel에도 평균한 값이 있다. UE처럼 지운다.
            texels[target] = 0;
            const uint32 channel = index % bytesPerTexel;
            for (const NeighborOffset& neighbor : ShadowNeighbors) {
                // 왼쪽과 위로 나가면 큰 값이 되므로 한 번의 비교로 걸러진다.
                const uint32 column = index / bytesPerTexel + static_cast<uint32>(neighbor.x);
                const uint32 row = y + static_cast<uint32>(neighbor.y);
                if (column >= level.width || row >= level.height) {
                    continue;
                }

                const usize source =
                    offset + (static_cast<usize>(row) * level.width + column) * bytesPerTexel +
                    channel;
                if (coverage[source] != 0) {
                    texels[target] = texels[source];
                    break;
                }
            }
        }
    }
}

// mip 0의 덮음을 채운 사슬을 만든다.
bool MakeCoverage(Span<const uint8> mapped, usize count, int16 covered,
                  Array<int16>& out) noexcept {
    if (!out.TryResize(count)) {
        return false;
    }

    for (usize index = 0; index < mapped.Size(); ++index) {
        out[index] = mapped[index] != 0 ? covered : int16{0};
    }

    return true;
}

} // namespace GenerateLightmapMips_cpp

ErrorCode GenerateLightmapMips(const LightmapMipChain& chain, Span<uint8> texels,
                               Span<const uint8> mapped, Allocator& scratch) noexcept {
    using namespace GenerateLightmapMips_cpp;
    const usize count = chain.TexelCount();
    if (texels.Size() != count * ColorBytes || mapped.Size() != chain.LevelAt(0).TexelCount()) {
        return ErrorCode::InvalidArgument;
    }

    Array<int16> coverage(scratch);
    if (!MakeCoverage(mapped, count, ColorCoverage, coverage)) {
        return ErrorCode::OutOfMemory;
    }

    Downsample(chain, ColorBytes, 1, texels, coverage.View());
    for (uint32 mip = 0; mip < chain.LevelCount(); ++mip) {
        ColorDilation(chain.LevelAt(mip), texels, coverage.View()).Run();
    }

    for (uint32 mip = chain.LevelCount() - 1; mip > 0; --mip) {
        FillFromCoarser(chain.LevelAt(mip - 1), chain.LevelAt(mip), texels, coverage.View());
    }

    return ErrorCode::None;
}

ErrorCode GenerateShadowMips(const LightmapMipChain& chain, uint32 bytesPerTexel,
                             Span<uint8> texels, Span<const uint8> mapped,
                             Allocator& scratch) noexcept {
    using namespace GenerateLightmapMips_cpp;
    const usize count = chain.TexelCount() * bytesPerTexel;
    if ((bytesPerTexel != 1 && bytesPerTexel != MaxTexelBytes) || texels.Size() != count ||
        mapped.Size() != chain.LevelAt(0).TexelCount() * bytesPerTexel) {
        return ErrorCode::InvalidArgument;
    }

    Array<int16> coverage(scratch);
    if (!MakeCoverage(mapped, count, ShadowCoverage, coverage)) {
        return ErrorCode::OutOfMemory;
    }

    Downsample(chain, bytesPerTexel, bytesPerTexel, texels, coverage.View());
    for (uint32 mip = 0; mip < chain.LevelCount(); ++mip) {
        FillShadows(chain.LevelAt(mip), bytesPerTexel, texels, coverage.View());
    }

    return ErrorCode::None;
}

} // namespace rocks::ignis
