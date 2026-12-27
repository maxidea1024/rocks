// Smooth의 두 식(Docs/Design/Terrain 8.9.2절 — UE LandscapeEdModePaintTools.cpp:880–1030,
// LandscapeEdModeTools.h:168–275).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainSculptMath.h"

#include <Core/Assert.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Math/Fft.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Sculpt/TerrainSculpt.h>

namespace rocks {

using namespace terrain_sculpt_math;

namespace {

// 저역 통과 필터가 비워 두는 둘레다.
constexpr int32 SmoothDetailMargin = 1;
constexpr float SmoothMaxDetailScale = 0.99f;

// 붓 사각형의 누적 합이다. 한 줄과 한 칸 더 크고 첫 줄과 첫 칸은 0이다. 상자의 합을 네 번 읽어
// 구한다.
class SmoothSums {
public:
    Result<void> Build(const TerrainBrushValues& brush, const TerrainHeightGrid& grid) noexcept {
        origin_ = brush.bounds.min;
        const usize width = static_cast<usize>(brush.bounds.max.x - brush.bounds.min.x);
        const usize height = static_cast<usize>(brush.bounds.max.y - brush.bounds.min.y);
        stride_ = width + 1;
        if (auto resized = heights_.TryResize(stride_ * (height + 1)); !resized) {
            return resized;
        }

        if (auto resized = covered_.TryResize(stride_ * (height + 1)); !resized) {
            return resized;
        }

        for (usize row = 0; row < height; ++row) {
            uint64 heightSum = 0;
            uint32 coveredSum = 0;
            const int32 y = origin_.y + static_cast<int32>(row);
            for (usize column = 0; column < width; ++column) {
                const int32 x = origin_.x + static_cast<int32>(column);
                heightSum += grid.At(x, y);
                coveredSum += brush.At(x, y) > 0.0f ? 1u : 0u;
                const usize above = row * stride_ + column + 1;
                heights_[above + stride_] = heights_[above] + heightSum;
                covered_[above + stride_] = covered_[above] + coveredSum;
            }
        }

        return Result<void>::Success();
    }

    // 양 끝을 모두 넣는 상자다.
    uint64 Heights(int32 minX, int32 minY, int32 maxX, int32 maxY) const noexcept {
        return Box(heights_, minX, minY, maxX, maxY);
    }

    uint32 Covered(int32 minX, int32 minY, int32 maxX, int32 maxY) const noexcept {
        return Box(covered_, minX, minY, maxX, maxY);
    }

private:
    template <typename T>
    T Box(const Array<T>& sums, int32 minX, int32 minY, int32 maxX, int32 maxY) const noexcept {
        const usize left = static_cast<usize>(minX - origin_.x);
        const usize right = static_cast<usize>(maxX - origin_.x) + 1;
        const usize top = static_cast<usize>(minY - origin_.y) * stride_;
        const usize bottom = (static_cast<usize>(maxY - origin_.y) + 1) * stride_;
        return sums[bottom + right] + sums[top + left] - sums[bottom + left] - sums[top + right];
    }

    IntVec2 origin_;
    usize stride_ = 0;
    Array<uint64> heights_{TerrainAllocator()};
    Array<uint32> covered_{TerrainAllocator()};
};

// 네 방향으로 뒤집은 자리가 모두 붓 안인 샘플만 더해 평균한다. 붓 가장자리에서 한쪽 샘플만 쓰면
// 경사가 평평해진다.
uint16 SmoothSymmetricAverage(const TerrainBrushValues& brush, const TerrainHeightGrid& source,
                              int32 x, int32 y, int32 radiusX, int32 radiusY) noexcept {
    uint64 sum = 0;
    uint64 count = 0;
    for (int32 offsetY = -radiusY; offsetY <= radiusY; ++offsetY) {
        for (int32 offsetX = -radiusX; offsetX <= radiusX; ++offsetX) {
            const bool isInside = brush.At(x + offsetX, y + offsetY) > 0.0f &&
                                  brush.At(x - offsetX, y + offsetY) > 0.0f &&
                                  brush.At(x + offsetX, y - offsetY) > 0.0f &&
                                  brush.At(x - offsetX, y - offsetY) > 0.0f;
            if (isInside) {
                sum += source.At(x + offsetX, y + offsetY);
                ++count;
            }
        }
    }

    // 가운데는 늘 붓 안이라 count는 1 이상이다.
    return static_cast<uint16>(sum / count);
}

// 2차원 복소 FFT다. 값은 행 우선이고 줄마다, 칸마다 1차원으로 바꾼다.
class SmoothSpectrum {
public:
    Result<void> Create(int32 width, int32 height) noexcept {
        width_ = static_cast<usize>(width);
        height_ = static_cast<usize>(height);
        const usize count = width_ * height_;
        if (auto resized = real_.TryResize(count); !resized) {
            return resized;
        }

        if (auto resized = imaginary_.TryResize(count); !resized) {
            return resized;
        }

        if (auto resized = columnReal_.TryResize(height_); !resized) {
            return resized;
        }

        return columnImaginary_.TryResize(height_);
    }

    double& Real(usize x, usize y) noexcept {
        return real_[y * width_ + x];
    }

    void Scale(usize x, usize y, double factor) noexcept {
        real_[y * width_ + x] *= factor;
        imaginary_[y * width_ + x] *= factor;
    }

    void Transform(math::Fft& rows, math::Fft& columns, bool isInverse) noexcept {
        const auto run = [isInverse](math::Fft& fft, Span<double> real,
                                     Span<double> imaginary) noexcept {
            if (isInverse) {
                fft.Inverse(real, imaginary);
            } else {
                fft.Forward(real, imaginary);
            }
        };
        for (usize y = 0; y < height_; ++y) {
            run(rows, real_.View().Mid(y * width_, width_),
                imaginary_.View().Mid(y * width_, width_));
        }

        for (usize x = 0; x < width_; ++x) {
            for (usize y = 0; y < height_; ++y) {
                columnReal_[y] = real_[y * width_ + x];
                columnImaginary_[y] = imaginary_[y * width_ + x];
            }

            run(columns, columnReal_.View(), columnImaginary_.View());
            for (usize y = 0; y < height_; ++y) {
                real_[y * width_ + x] = columnReal_[y];
                imaginary_[y * width_ + x] = columnImaginary_[y];
            }
        }
    }

private:
    usize width_ = 0;
    usize height_ = 0;
    Array<double> real_{TerrainAllocator()};
    Array<double> imaginary_{TerrainAllocator()};
    Array<double> columnReal_{TerrainAllocator()};
    Array<double> columnImaginary_{TerrainAllocator()};
};

// 주파수 번호가 뜻하는 크기의 제곱이다(뒤 절반은 음의 주파수다). 0번은 길이와 상관없이 평균이라
// 줄지 않는다.
double SmoothFrequencySquared(usize index, usize count) noexcept {
    const double frequency = index == 0 || index < count / 2
                                 ? static_cast<double>(index)
                                 : static_cast<double>(index) - static_cast<double>(count);
    return frequency * frequency;
}

} // namespace

Result<void> TerrainSculpt::Smooth(const TerrainBrushValues& brush, float strength,
                                   int32 kernelRadius, TerrainHeightGrid& grid) noexcept {
    const float amount = math::Clamp(strength, 0.0f, 1.0f);
    if (brush.IsEmpty() || !(amount > 0.0f)) {
        return Result<void>::Success();
    }

    ROCKS_ASSERT(grid.Covers(brush.bounds, 0));
    // 바꾸기 전의 높이로 평균한다.
    TerrainHeightGrid source;
    source.bounds = grid.bounds;
    if (auto copied = source.heights.TryAppend(grid.heights.View()); !copied) {
        return copied;
    }

    SmoothSums sums;
    if (auto built = sums.Build(brush, source); !built) {
        return built;
    }

    const IntRect& bounds = brush.bounds;
    const int32 radius = math::Max(kernelRadius, 0);
    SculptForEach(brush, grid, [&](int32 x, int32 y, float value, uint16& height) noexcept {
        const int32 radiusX = math::Min(radius, math::Min(x - bounds.min.x, bounds.max.x - x - 1));
        const int32 radiusY = math::Min(radius, math::Min(y - bounds.min.y, bounds.max.y - y - 1));
        const uint32 area =
            static_cast<uint32>(2 * radiusX + 1) * static_cast<uint32>(2 * radiusY + 1);
        const int32 minX = x - radiusX;
        const int32 minY = y - radiusY;
        const int32 maxX = x + radiusX;
        const int32 maxY = y + radiusY;
        // 상자가 모두 붓 안이면 모든 샘플을 쓰므로 누적 합으로 바로 구한다.
        const uint16 average =
            sums.Covered(minX, minY, maxX, maxY) == area
                ? static_cast<uint16>(sums.Heights(minX, minY, maxX, maxY) / area)
                : SmoothSymmetricAverage(brush, source, x, y, radiusX, radiusY);
        height = static_cast<uint16>(
            SculptLerp(static_cast<float>(height), static_cast<float>(average), value * amount));
    });
    return Result<void>::Success();
}

Result<void> TerrainSculpt::SmoothDetail(const TerrainBrushValues& brush, float strength,
                                         float detailScale, TerrainHeightGrid& grid) noexcept {
    const float amount = math::Clamp(strength, 0.0f, 1.0f);
    if (brush.IsEmpty() || !(amount > 0.0f)) {
        return Result<void>::Success();
    }

    ROCKS_ASSERT(grid.Covers(brush.bounds, SmoothDetailMargin));
    const int32 width = grid.Width() - 2 * SmoothDetailMargin;
    const int32 height = grid.Height() - 2 * SmoothDetailMargin;
    if (width <= 1 && height <= 1) {
        return Result<void>::Success();
    }

    auto rows = math::Fft::TryCreate(static_cast<uint32>(width), TerrainAllocator());
    if (!rows) {
        return Result<void>::Failure(rows.Error());
    }

    auto columns = math::Fft::TryCreate(static_cast<uint32>(height), TerrainAllocator());
    if (!columns) {
        return Result<void>::Failure(columns.Error());
    }

    SmoothSpectrum spectrum;
    if (auto created = spectrum.Create(width, height); !created) {
        return created;
    }

    const IntVec2 origin(grid.bounds.min.x + SmoothDetailMargin,
                         grid.bounds.min.y + SmoothDetailMargin);
    const usize countX = static_cast<usize>(width);
    const usize countY = static_cast<usize>(height);
    for (usize y = 0; y < countY; ++y) {
        for (usize x = 0; x < countX; ++x) {
            spectrum.Real(x, y) = static_cast<double>(
                grid.At(origin.x + static_cast<int32>(x), origin.y + static_cast<int32>(y)));
        }
    }

    spectrum.Transform(rows.Value(), columns.Value(), false);
    const double kept =
        1.0 - static_cast<double>(math::Clamp(detailScale, 0.0f, SmoothMaxDetailScale));
    const double reach = static_cast<double>(math::Min(width, height)) * kept;
    for (usize y = 0; y < countY; ++y) {
        const double distanceY = SmoothFrequencySquared(y, countY);
        for (usize x = 0; x < countX; ++x) {
            const double distance = distanceY + SmoothFrequencySquared(x, countX);
            spectrum.Scale(x, y, 1.0 / (1.0 + distance / (reach * reach)));
        }
    }

    spectrum.Transform(rows.Value(), columns.Value(), true);
    const double scale = 1.0 / (static_cast<double>(countX) * static_cast<double>(countY));
    SculptForEach(brush, grid, [&](int32 x, int32 y, float value, uint16& output) noexcept {
        const double filtered =
            spectrum.Real(static_cast<usize>(x - origin.x), static_cast<usize>(y - origin.y)) *
            scale;
        output = static_cast<uint16>(SculptClampHeight(
            SculptLerp(static_cast<float>(output), static_cast<float>(filtered), value * amount)));
    });
    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
