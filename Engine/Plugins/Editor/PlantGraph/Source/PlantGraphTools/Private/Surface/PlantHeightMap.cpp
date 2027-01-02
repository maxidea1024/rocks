// 줄기를 미는 높이 그림(Docs/Design/Foliage 20.3절).
#include "../Graph/PlantHashPart.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <PlantGraphTools/Surface/PlantHeightMap.h>

namespace rocks::plant {

namespace {

constexpr uint32 HalfSide(uint32 side) noexcept {
    return side > 1 ? side / 2 : 1;
}

// 줄인 단계의 at번째가 덮는 위 단계의 칸들이다. 홀수인 변은 마지막 칸이 셋을 덮는다.
struct CoveredTexels {
    uint32 begin = 0;
    uint32 end = 0;
};

constexpr CoveredTexels CoverHalf(uint32 at, uint32 side) noexcept {
    const uint32 half = HalfSide(side);
    return {at * side / half, (at + 1) * side / half};
}

// from을 반으로 줄여 to에 쓴다.
void HalveHeights(Span<const float> from, uint32 width, uint32 height, Span<float> to) noexcept {
    const uint32 halfWidth = HalfSide(width);
    for (uint32 y = 0; y < HalfSide(height); ++y) {
        const CoveredTexels rows = CoverHalf(y, height);
        for (uint32 x = 0; x < halfWidth; ++x) {
            const CoveredTexels columns = CoverHalf(x, width);
            double sum = 0.0;
            for (uint32 row = rows.begin; row < rows.end; ++row) {
                for (uint32 column = columns.begin; column < columns.end; ++column) {
                    sum += static_cast<double>(from[usize{row} * width + column]);
                }
            }

            const uint32 count = (rows.end - rows.begin) * (columns.end - columns.begin);
            to[usize{y} * halfWidth + x] = static_cast<float>(sum / count);
        }
    }
}

// 두 단계의 가운데다(2의 제곱근).
constexpr float HalfwayToNextLevel = 1.41421356f;

// uv의 한 성분이 걸친 두 칸과 뒤 칸의 몫이다.
struct SpannedTexels {
    uint32 before = 0;
    uint32 after = 0;
    float share = 0.0f;
};

SpannedTexels SpanTexels(float coordinate, uint32 side) noexcept {
    const double wrapped = static_cast<double>(coordinate) - math::Floor(double{coordinate});
    const double place = wrapped * side - 0.5;
    const double floored = math::Floor(place);
    const int64 before = static_cast<int64>(floored);
    return {static_cast<uint32>((before + side) % side), static_cast<uint32>((before + 1) % side),
            static_cast<float>(place - floored)};
}

} // namespace

Result<void> PlantHeightMap::Fill(uint32 width, uint32 height, Array<float>&& values,
                                  bool isSrgb) noexcept {
    bool isValid = width > 0 && height > 0 && values.Size() == uint64{width} * height;
    for (usize at = 0; isValid && at < values.Size(); ++at) {
        isValid = math::IsFinite(values[at]);
    }

    if (!isValid) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = levels_.GetAllocator();
    // 지문은 줄이기 전의 것이다.
    ContentHasher hasher;
    const uint32 size[] = {width, height, isSrgb ? 1u : 0u};
    HashPlantPart(hasher, AsBytes(Span<const uint32>(size)));
    HashPlantPart(hasher, Span<const uint8>(reinterpret_cast<const uint8*>(values.Data()),
                                            values.Size() * sizeof(float)));
    while (math::Max(width, height) > MaxSide) {
        Array<float> half(allocator);
        if (auto sized = half.TryResize(usize{HalfSide(width)} * HalfSide(height)); !sized) {
            return sized;
        }

        HalveHeights(values.View(), width, height, half.View());
        values = Move(half);
        width = HalfSide(width);
        height = HalfSide(height);
    }

    Array<Level> levels(allocator);
    usize total = 0;
    for (Level level{0, width, height};;
         level = {total, HalfSide(level.width), HalfSide(level.height)}) {
        if (auto added = levels.TryPushBack(level); !added) {
            return added;
        }

        total += usize{level.width} * level.height;
        if (level.width == 1 && level.height == 1) {
            break;
        }
    }

    if (auto sized = values.TryResize(total); !sized) {
        return sized;
    }

    const Span<float> all = values.View();
    for (usize at = 1; at < levels.Size(); ++at) {
        const Level& above = levels[at - 1];
        HalveHeights(all.Slice(above.first, usize{above.width} * above.height), above.width,
                     above.height,
                     all.Slice(levels[at].first, usize{levels[at].width} * levels[at].height));
    }

    levels_ = Move(levels);
    values_ = Move(values);
    hash_ = hasher.Finish();
    isSrgb_ = isSrgb;
    return Result<void>::Success();
}

uint32 PlantHeightMap::LevelFor(float span) const noexcept {
    if (levels_.IsEmpty()) {
        return 0;
    }

    float texels = math::Abs(span) * static_cast<float>(levels_[0].width);
    uint32 level = 0;
    for (; texels >= HalfwayToNextLevel && level + 1 < levels_.Size(); texels *= 0.5f) {
        ++level;
    }

    return level;
}

float PlantHeightMap::Sample(const Vec2& uv, uint32 level) const noexcept {
    if (level >= levels_.Size() || !math::IsFinite(uv.x) || !math::IsFinite(uv.y)) {
        return 0.0f;
    }

    const Level& image = levels_[level];
    const SpannedTexels columns = SpanTexels(uv.x, image.width);
    const SpannedTexels rows = SpanTexels(uv.y, image.height);
    const auto at = [&](uint32 row, uint32 column) noexcept {
        return values_[image.first + usize{row} * image.width + column];
    };
    const float top =
        math::Lerp(at(rows.before, columns.before), at(rows.before, columns.after), columns.share);
    const float bottom =
        math::Lerp(at(rows.after, columns.before), at(rows.after, columns.after), columns.share);
    return math::Lerp(top, bottom, rows.share);
}

} // namespace rocks::plant
