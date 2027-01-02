// 나무껍질 시트의 그림을 그린다(Docs/Design/Foliage 20.6절).
#include "../Body/PlantBodyWork.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <PlantGraphTools/Surface/PlantBarkPainter.h>
#include <Texture/TextureSource.h>

#include <string.h>

namespace rocks::plant {

namespace {

constexpr usize RowsPerBarkBatch = 64;
// sRGB로 적으면 0.5다.
constexpr float MiddleGray = 0.21404114f;

// 한 축에서 출력 픽셀마다 읽을 texel과 그 몫이다(tent 필터). 그림은 감긴다.
class BarkTaps {
public:
    explicit BarkTaps(Allocator& allocator) noexcept : taps_(allocator), weights_(allocator) {
    }

    // count개의 픽셀을 first부터 적는다. 픽셀 0의 왼쪽 끝이 그림의 처음이고, 픽셀 하나가 step
    // texel이다.
    Result<void> Fill(int64 first, usize count, double step, uint32 texels) noexcept {
        size_ = texels;
        if (auto sized = taps_.TryResize(count); !sized) {
            return sized;
        }

        const double radius = math::Max(step, 1.0);
        for (usize at = 0; at < count; ++at) {
            const double center =
                (static_cast<double>(first + static_cast<int64>(at)) + 0.5) * step - 0.5;
            const auto low = static_cast<int64>(math::Floor(center - radius)) + 1;
            const auto high = static_cast<int64>(math::Ceil(center + radius)) - 1;
            Tap& tap = taps_[at];
            tap.weight = weights_.Size();
            tap.count = static_cast<uint32>(high - low + 1);
            const auto size = static_cast<int64>(texels);
            tap.texel = static_cast<uint32>((low % size + size) % size);
            double sum = 0.0;
            for (int64 texel = low; texel <= high; ++texel) {
                sum += WeightOf(texel, center, radius);
            }

            for (int64 texel = low; texel <= high; ++texel) {
                const auto weight = static_cast<float>(WeightOf(texel, center, radius) / sum);
                if (auto added = weights_.TryPushBack(weight); !added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    }

    // at번째 픽셀이 읽는 texel마다 use(texel, 몫)를 부른다.
    template <class Use>
    void ForEach(usize at, const Use& use) const noexcept {
        const Tap& tap = taps_[at];
        uint32 texel = tap.texel;
        for (uint32 index = 0; index < tap.count; ++index) {
            use(texel, weights_[tap.weight + index]);
            texel = texel + 1 == size_ ? 0 : texel + 1;
        }
    }

private:
    struct Tap {
        usize weight = 0;
        uint32 count = 0;
        uint32 texel = 0;
    };

    static double WeightOf(int64 texel, double center, double radius) noexcept {
        return math::Max(0.0, 1.0 - math::Abs(static_cast<double>(texel) - center) / radius);
    }

    Array<Tap> taps_;
    Array<float> weights_;
    uint32 size_ = 1;
};

LinearColor NothingOf(const LinearColor&) noexcept {
    return LinearColor(0.0f, 0.0f, 0.0f, 0.0f);
}

float NothingOf(float) noexcept {
    return 0.0f;
}

// NaN은 0이다.
uint16 WordOf(float value) noexcept {
    const float held = value > 0.0f ? (value < 1.0f ? value : 1.0f) : 0.0f;
    return static_cast<uint16>(held * 65535.0f + 0.5f);
}

LinearColor WholeNormal(const LinearColor& folded) noexcept {
    const Vec3 normal(folded.r * 2.0f - 1.0f, folded.g * 2.0f - 1.0f, folded.b * 2.0f - 1.0f);
    const float length = normal.Length();
    // 서로 지워진 곳은 곧게 선다.
    const Vec3 whole = length > 1.0e-4f ? normal * (1.0f / length) : Vec3(0.0f, 0.0f, 1.0f);
    return LinearColor(whole.x * 0.5f + 0.5f, whole.y * 0.5f + 0.5f, whole.z * 0.5f + 0.5f, 1.0f);
}

void StoreBark(const PlantBarkFormat& format, const LinearColor& value, uint8* out) noexcept {
    if (format.format == TextureSourceFormat::RGBA16) {
        const uint16 words[] = {WordOf(value.r), WordOf(value.g), WordOf(value.b), WordOf(value.a)};
        memcpy(out, words, sizeof(words));
        return;
    }

    const LinearColor held = format.isNormal ? WholeNormal(value) : value;
    const Color color = format.isSrgb ? held.ToSRGB() : held.QuantizeRound();
    const uint8 bytes[] = {color.r, color.g, color.b, color.a};
    memcpy(out, bytes, sizeof(bytes));
}

void StoreBark(const PlantBarkFormat& format, float value, uint8* out) noexcept {
    if (format.format == TextureSourceFormat::G16) {
        const uint16 word = WordOf(value);
        memcpy(out, &word, sizeof(word));
        return;
    }

    *out = LinearColor(value, 0.0f, 0.0f, 0.0f).QuantizeRound().r;
}

} // namespace

PlantBarkFormat ChoosePlantBarkFormat(PlantBarkChannel channel, bool isDeep, bool isSrgb,
                                      TextureCompressionSettings compression) noexcept {
    const TextureSourceFormat color =
        isDeep ? TextureSourceFormat::RGBA16 : TextureSourceFormat::RGBA8;
    switch (channel) {
    case PlantBarkChannel::BaseColor:
        return {.format = color,
                .isSrgb = true,
                .empty = LinearColor(MiddleGray, MiddleGray, MiddleGray, 1.0f)};
    case PlantBarkChannel::Normal:
        return {.compression = TextureCompressionSettings::Normalmap,
                .isNormal = true,
                .empty = LinearColor(0.5f, 0.5f, 1.0f, 1.0f)};
    case PlantBarkChannel::Displacement:
        return {.format = TextureSourceFormat::G16,
                .compression = TextureCompressionSettings::Displacementmap,
                .empty = LinearColor(0.5f, 0.5f, 0.5f, 1.0f)};
    case PlantBarkChannel::AmbientOcclusion:
    case PlantBarkChannel::Cavity:
        return {.format = TextureSourceFormat::G8,
                .compression = TextureCompressionSettings::Masks,
                .empty = LinearColor(1.0f, 1.0f, 1.0f, 1.0f)};
    case PlantBarkChannel::Bump:
    case PlantBarkChannel::Gloss:
    case PlantBarkChannel::Roughness:
    case PlantBarkChannel::Specular:
        return {.format = TextureSourceFormat::G8,
                .compression = TextureCompressionSettings::Masks,
                .empty = LinearColor(0.5f, 0.5f, 0.5f, 1.0f)};
    case PlantBarkChannel::Custom:
        break;
    }

    return compression == TextureCompressionSettings::Normalmap
               ? ChoosePlantBarkFormat(PlantBarkChannel::Normal, isDeep, isSrgb)
               : PlantBarkFormat{.format = color, .compression = compression, .isSrgb = isSrgb};
}

Result<void> PlantBarkPainter::Begin(uint32 resolution, const PlantBarkFormat& format) noexcept {
    format_ = format;
    resolution_ = resolution;
    texelBytes_ = TextureSourceTexelBytes(format.format);
    const usize size = static_cast<usize>(resolution) * resolution * texelBytes_;
    texels_.Clear();
    if (auto sized = texels_.TryResize(size); !sized) {
        return sized;
    }

    uint8 texel[16] = {};
    if (format.IsSingle()) {
        StoreBark(format, format.empty.r, texel);
    } else {
        StoreBark(format, format.empty, texel);
    }

    for (usize at = 0; at < size; at += texelBytes_) {
        memcpy(texels_.Data() + at, texel, texelBytes_);
    }

    return Result<void>::Success();
}

template <class Texel>
Result<void> PlantBarkPainter::PaintImage(const PlantBarkArea& area, const PlantBarkStrip& strip,
                                          const PlantImageSize& size, Span<const Texel> image,
                                          WorkerScheduler* scheduler,
                                          const CancelToken& cancel) noexcept {
    const bool fits = area.left <= area.innerLeft && area.innerLeft < area.innerRight &&
                      area.innerRight <= area.right && area.right <= resolution_ &&
                      size.width > 0 && size.height > 0 &&
                      image.Size() == static_cast<usize>(size.width) * size.height;
    if (!fits) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize width = area.right - area.left;
    const double inner = area.innerRight - area.innerLeft;
    BarkTaps across(allocator_);
    BarkTaps along(allocator_);
    auto step =
        across.Fill(static_cast<int64>(area.left) - area.innerLeft, width,
                    static_cast<double>(size.width) * strip.tilesAround / inner, size.width);
    if (step) {
        step = along.Fill(0, resolution_,
                          static_cast<double>(size.height) * strip.tilesAlong / resolution_,
                          size.height);
    }

    if (!step) {
        return step;
    }

    // 세로로 먼저 줄인 한 줄을 가로로 읽는다.
    const auto paint = [&](usize begin, usize end) noexcept -> ErrorCode {
        Array<Texel> line(allocator_);
        if (auto sized = line.TryResize(size.width); !sized) {
            return sized.Error();
        }

        for (usize row = begin; row < end; ++row) {
            for (Texel& texel : line) {
                texel = NothingOf(texel);
            }

            along.ForEach(row, [&](uint32 from, float weight) noexcept {
                const Texel* const texels = image.Data() + static_cast<usize>(from) * size.width;
                Texel* const sums = line.Data();
                for (usize at = 0; at < size.width; ++at) {
                    sums[at] = sums[at] + texels[at] * weight;
                }
            });
            uint8* out = texels_.Data() + (row * resolution_ + area.left) * texelBytes_;
            for (usize at = 0; at < width; ++at, out += texelBytes_) {
                Texel sum = NothingOf(line[0]);
                across.ForEach(at, [&](uint32 from, float weight) noexcept {
                    sum = sum + line[from] * weight;
                });
                StoreBark(format_, sum, out);
            }
        }

        return ErrorCode::None;
    };
    return PlantBodyWork{allocator_, scheduler, cancel}.ForEach(resolution_, RowsPerBarkBatch,
                                                                paint);
}

Result<void> PlantBarkPainter::Paint(const PlantBarkArea& area, const PlantBarkStrip& strip,
                                     const PlantImageSize& size, Span<const LinearColor> image,
                                     WorkerScheduler* scheduler,
                                     const CancelToken& cancel) noexcept {
    return format_.IsSingle() ? Result<void>::Failure(ErrorCode::InvalidArgument)
                              : PaintImage(area, strip, size, image, scheduler, cancel);
}

Result<void> PlantBarkPainter::Paint(const PlantBarkArea& area, const PlantBarkStrip& strip,
                                     const PlantImageSize& size, Span<const float> image,
                                     WorkerScheduler* scheduler,
                                     const CancelToken& cancel) noexcept {
    return format_.IsSingle() ? PaintImage(area, strip, size, image, scheduler, cancel)
                              : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Array<uint8> PlantBarkPainter::Take() noexcept {
    Array<uint8> taken = Move(texels_);
    resolution_ = 0;
    return taken;
}

} // namespace rocks::plant
