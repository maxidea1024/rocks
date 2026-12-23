#include "OidnDenoiser.h"

#include <Core/Math/MathUtility.h>
#include <IgnisCore/Backend/BakeWorkUnit.h>
#include <IgnisCore/Lightmap/FindLightmapHoleSources.h>
#include <Platform/Cpu.h>
#include <Platform/PlatformMath.h>

namespace rocks::ignis {

namespace OidnDenoiser_cpp {

// 필터를 만드는 크기의 단위다. 비슷한 크기의 할당이 필터를 함께 쓴다.
constexpr uint32 SizeStep = 64;

uint32 RoundUpToStep(uint32 size) noexcept {
    return (size + SizeStep - 1) / SizeStep * SizeStep;
}

using PixelMap = Vec3 (*)(const Vec3&) noexcept;

Vec3 Keep(const Vec3& value) noexcept {
    return value;
}

Vec3 ColorToRoot(const Vec3& value) noexcept {
    const auto root = [](float x) noexcept {
        return platform::PlatformMath::Sqrt(math::Max(x, 0.0f));
    };
    return Vec3(root(value.x), root(value.y), root(value.z));
}

Vec3 RootToColor(const Vec3& value) noexcept {
    const auto square = [](float x) noexcept { return math::Square(math::Max(x, 0.0f)); };
    return Vec3(square(value.x), square(value.y), square(value.z));
}

Vec3 SignedRoot(const Vec3& value) noexcept {
    const auto root = [](float x) noexcept {
        const float size = platform::PlatformMath::Sqrt(math::Abs(x));
        return x < 0.0f ? -size : size;
    };
    return Vec3(root(value.x), root(value.y), root(value.z));
}

Vec3 SignedSquare(const Vec3& value) noexcept {
    const auto square = [](float x) noexcept { return x * math::Abs(x); };
    return Vec3(square(value.x), square(value.y), square(value.z));
}

bool IsFinite(const Vec3& value) noexcept {
    return math::IsFinite(value.x) && math::IsFinite(value.y) && math::IsFinite(value.z);
}

// 텍셀의 값 하나를 거르는 방법이다.
struct Layer {
    PixelMap encode;
    PixelMap decode;
    bool directional;
};

constexpr Layer ColorLayer{&ColorToRoot, &RootToColor, false};
constexpr Layer DirectionLayer{&Keep, &Keep, true};
constexpr Layer SkyLayer{&SignedRoot, &SignedSquare, true};

// 빌린 필터를 돌려준다.
class FilterLease {
public:
    explicit FilterLease(OidnFilterPool& pool) noexcept : pool_(pool), set_(pool.Lend()) {
    }

    ~FilterLease() {
        pool_.Return(set_);
    }

    FilterLease(const FilterLease&) = delete;
    FilterLease& operator=(const FilterLease&) = delete;

    OidnFilterSet& Get() const noexcept {
        return set_;
    }

private:
    OidnFilterPool& pool_;
    OidnFilterSet& set_;
};

class ImageFilter {
public:
    ImageFilter(const BakeDenoiseImage& image, BakeWorkSplitter& splitter, OidnFilterSet& filters,
                Allocator& scratch) noexcept
        : image_(image), splitter_(splitter), filters_(filters), sources_(scratch),
          pixels_(scratch), width_(RoundUpToStep(image.width)),
          height_(RoundUpToStep(image.height)) {
    }

    ErrorCode Prepare() noexcept {
        if (!pixels_.TryResize(static_cast<usize>(width_) * height_)) {
            return ErrorCode::OutOfMemory;
        }

        return FindLightmapHoleSources(image_.texels.View(), image_.width, image_.height, splitter_,
                                       sources_);
    }

    // valueOf(texel)이 가리키는 값을 거른다.
    template <class ValueOf>
    ErrorCode Run(const Layer& layer, const ValueOf& valueOf) noexcept {
        ErrorCode error = Fill(layer, valueOf);
        if (error == ErrorCode::None) {
            error = filters_.Run(OidnImage{pixels_.Data(), width_, height_, layer.directional},
                                 splitter_);
        }

        return error == ErrorCode::None ? Store(layer, valueOf) : error;
    }

    // 색과 방향 한 쌍을 거른다.
    ErrorCode RunPair(uint32 color) noexcept {
        const auto coefficientAt = [](uint32 index) noexcept {
            return [index](LightmapTexelValue& texel) noexcept -> Vec3& {
                return texel.coefficients[index];
            };
        };
        const ErrorCode error = Run(ColorLayer, coefficientAt(color));
        return error == ErrorCode::None ? Run(DirectionLayer, coefficientAt(color + 1)) : error;
    }

private:
    template <class ValueOf>
    ErrorCode Fill(const Layer& layer, const ValueOf& valueOf) noexcept {
        return splitter_.ForEach(height_, [&](usize row) noexcept {
            const usize y = math::Min(row, static_cast<usize>(image_.height) - 1);
            for (uint32 column = 0; column < width_; ++column) {
                const uint32 x = math::Min(column, image_.width - 1);
                const uint32 source = sources_[y * image_.width + x];
                pixels_[row * width_ + column] =
                    source != BakeNoIndex ? layer.encode(valueOf(image_.texels[source])) : Vec3();
            }

            return ErrorCode::None;
        });
    }

    template <class ValueOf>
    ErrorCode Store(const Layer& layer, const ValueOf& valueOf) noexcept {
        return splitter_.ForEach(image_.height, [&](usize y) noexcept {
            for (uint32 x = 0; x < image_.width; ++x) {
                LightmapTexelValue& texel = image_.texels[y * image_.width + x];
                const Vec3 value = layer.decode(pixels_[y * width_ + x]);
                if (!IsFinite(value)) {
                    return ErrorCode::DependencyFailed;
                }

                if (texel.mapped) {
                    valueOf(texel) = value;
                }
            }

            return ErrorCode::None;
        });
    }

    const BakeDenoiseImage& image_;
    BakeWorkSplitter& splitter_;
    OidnFilterSet& filters_;
    Array<uint32> sources_;
    Array<Vec3> pixels_;
    uint32 width_;
    uint32 height_;
};

} // namespace OidnDenoiser_cpp

bool OidnDenoiser::IsSupported() noexcept {
    const platform::CpuFeatures& cpu = platform::QueryCpuFeatures();
    // 커널은 x64에서 SSE4.2, Arm64에서 NEON으로 만든다.
    return cpu.sse42 || cpu.neon;
}

StringView OidnDenoiser::Identity() const noexcept {
    // 원본·가중치·패치의 해시와 커널을 만든 컴파일러다. 어느 것이 바뀌어도 값이 달라질 수 있다.
    return "oidn " OIDN_VERSION_STRING " " OIDN_SOURCE_HASH " " ROCKS_ISPC_IDENTITY;
}

Result<uint32> OidnDenoiser::PrepareBatch(const BakeDenoiseBatch& batch) noexcept {
    using namespace OidnDenoiser_cpp;
    // 필터에 넣는 그림과, 채울 자리를 찾는 앞뒤 테이블이다.
    constexpr uint64 OwnBytesPerTexel = sizeof(Vec3) + 2 * sizeof(uint32);
    OidnFilterPool::Demand demand;
    demand.parallel = batch.parallel;
    for (const BakeImageSize& image : batch.images) {
        const BakeImageSize padded{RoundUpToStep(image.width), RoundUpToStep(image.height)};
        demand.image = padded.TexelCount() > demand.image.TexelCount() ? padded : demand.image;
    }

    if (demand.image.TexelCount() == 0 || batch.parallel == 0) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    demand.fixedBytes = batch.callerBytes;
    demand.bytesPerImage = demand.image.TexelCount() * OwnBytesPerTexel + batch.callerBytesPerImage;
    const ErrorCode error = pool_.PrepareBatch(demand);
    return error == ErrorCode::None ? Result<uint32>::Success(pool_.SetCount())
                                    : Result<uint32>::Failure(error);
}

ErrorCode OidnDenoiser::Denoise(const BakeDenoiseImage& image, BakeWorkSplitter& splitter,
                                Allocator& scratch) noexcept {
    using namespace OidnDenoiser_cpp;
    if (image.width == 0 || image.height == 0 || pool_.SetCount() == 0) {
        return ErrorCode::InvalidArgument;
    }

    const FilterLease lease(pool_);
    ImageFilter filter(image, splitter, lease.Get(), scratch);
    if (const ErrorCode error = filter.Prepare(); error != ErrorCode::None) {
        return error;
    }

    constexpr uint32 Hq = LightmapHqCoefficientIndex;
    constexpr uint32 Lq = LightmapLqCoefficientIndex;
    if (const ErrorCode error = filter.RunPair(Hq); error != ErrorCode::None) {
        return error;
    }

    if (image.layers.lowQuality == LightmapLowQuality::Separate) {
        if (const ErrorCode error = filter.RunPair(Lq); error != ErrorCode::None) {
            return error;
        }
    } else if (image.layers.lowQuality == LightmapLowQuality::SameAsHigh) {
        for (LightmapTexelValue& texel : image.texels) {
            texel.coefficients[Lq] = texel.coefficients[Hq];
            texel.coefficients[Lq + 1] = texel.coefficients[Hq + 1];
        }
    }

    if (!image.layers.skyOcclusion) {
        return ErrorCode::None;
    }

    return filter.Run(
        SkyLayer, [](LightmapTexelValue& texel) noexcept -> Vec3& { return texel.skyOcclusion; });
}

} // namespace rocks::ignis
