#include <PolyteBuild/PolyteHeightMap.h>

#include <Core/Math/MathUtility.h>

namespace rocks {

namespace {

namespace polyte_height_map {

// 이어진 texel 번호 [first, last]다.
struct Interval {
    uint32 first = 0;
    uint32 last = 0;
};

// 한 축의 범위를 그림 안의 구간으로 접은 것이다.
struct Folded {
    Interval intervals[2];
    uint32 count = 0;
    // 그림 밖(Border의 값)도 읽는다.
    bool border = false;
};

double WrapIndex(double index, double period) noexcept {
    const double wrapped = index - math::Floor(index / period) * period;
    // 큰 값에서 나눗셈이 반올림되면 [0, period)를 조금 벗어난다.
    return math::Clamp(wrapped, 0.0, period - 1.0);
}

Interval MakeInterval(double first, double last) noexcept {
    return Interval{static_cast<uint32>(first), static_cast<uint32>(last)};
}

// texel 번호 하나를 접는다. 그림 밖의 Border면 거짓이다.
bool FoldIndex(PolyteHeightAddress address, uint32 size, double index, uint32& out) noexcept {
    const double count = static_cast<double>(size);
    switch (address) {
    case PolyteHeightAddress::Wrap:
        out = static_cast<uint32>(WrapIndex(index, count));
        return true;
    case PolyteHeightAddress::Mirror: {
        const double place = WrapIndex(index, count * 2.0);
        out = static_cast<uint32>(place < count ? place : count * 2.0 - 1.0 - place);
        return true;
    }

    case PolyteHeightAddress::Clamp:
        out = static_cast<uint32>(math::Clamp(index, 0.0, count - 1.0));
        return true;
    case PolyteHeightAddress::Border:
        break;
    }

    if (index < 0.0 || index >= count) {
        return false;
    }

    out = static_cast<uint32>(index);
    return true;
}

// 번호 [first, last]를 접는다.
Folded FoldRange(PolyteHeightAddress address, uint32 size, double first, double last) noexcept {
    const double count = static_cast<double>(size);
    const double end = count - 1.0;
    const double length = last - first;
    Folded folded;
    folded.count = 1;
    switch (address) {
    case PolyteHeightAddress::Wrap: {
        if (length >= end) {
            folded.intervals[0] = MakeInterval(0.0, end);
            break;
        }

        const double start = WrapIndex(first, count);
        if (start + length <= end) {
            folded.intervals[0] = MakeInterval(start, start + length);
            break;
        }

        folded.intervals[0] = MakeInterval(start, end);
        folded.intervals[1] = MakeInterval(0.0, start + length - count);
        folded.count = 2;
        break;
    }

    case PolyteHeightAddress::Mirror: {
        if (length >= end) {
            folded.intervals[0] = MakeInterval(0.0, end);
            break;
        }

        // 길이가 그림보다 짧으므로 접히는 자리를 많아야 한 번 지난다.
        const double start = WrapIndex(first, count * 2.0);
        const double stop = start + length;
        const double turned = count * 2.0 - 1.0;
        if (stop <= end) {
            folded.intervals[0] = MakeInterval(start, stop);
        } else if (start <= end) {
            folded.intervals[0] = MakeInterval(math::Min(start, turned - stop), end);
        } else if (stop <= turned) {
            folded.intervals[0] = MakeInterval(turned - stop, turned - start);
        } else {
            folded.intervals[0] = MakeInterval(0.0, math::Max(turned - start, stop - count * 2.0));
        }

        break;
    }

    case PolyteHeightAddress::Border:
        folded.border = first < 0.0 || last > end;
        if (last < 0.0 || first > end) {
            folded.count = 0;
            break;
        }

        [[fallthrough]];
    case PolyteHeightAddress::Clamp:
        folded.intervals[0] =
            MakeInterval(math::Clamp(first, 0.0, end), math::Clamp(last, 0.0, end));
        break;
    }

    return folded;
}

uint32 LevelSize(uint32 size, uint32 level) noexcept {
    return ((size - 1) >> level) + 1;
}

double TexelPlace(float coordinate, uint32 size) noexcept {
    return static_cast<double>(coordinate) * static_cast<double>(size) - 0.5;
}

} // namespace polyte_height_map

} // namespace

Result<void> PolyteHeightMap::Build(const PolyteHeightMapSettings& settings,
                                    Array<float>&& texels) noexcept {
    using namespace polyte_height_map;
    if (settings.width == 0 || settings.height == 0 ||
        texels.Size() != usize{settings.width} * settings.height ||
        !math::IsFinite(settings.border) || !math::IsFinite(settings.center) ||
        !math::IsFinite(settings.magnitude)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const float texel : texels) {
        if (!math::IsFinite(texel)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    usize starts[MaxLevels] = {};
    usize total = 0;
    uint32 levels = 1;
    for (; LevelSize(settings.width, levels - 1) > 1 || LevelSize(settings.height, levels - 1) > 1;
         ++levels) {
        starts[levels] = total;
        total += usize{LevelSize(settings.width, levels)} * LevelSize(settings.height, levels);
    }

    Array<Vec2> ranges(ranges_.GetAllocator());
    if (auto sized = ranges.TryResize(total); !sized) {
        return sized;
    }

    const auto read = [&](uint32 level, uint32 x, uint32 y) noexcept {
        const usize at = usize{y} * LevelSize(settings.width, level) + x;
        return level == 0 ? Vec2(texels[at], texels[at]) : ranges[starts[level] + at];
    };
    for (uint32 level = 1; level < levels; ++level) {
        const uint32 width = LevelSize(settings.width, level);
        const uint32 height = LevelSize(settings.height, level);
        const uint32 lastX = LevelSize(settings.width, level - 1) - 1;
        const uint32 lastY = LevelSize(settings.height, level - 1) - 1;
        for (uint32 y = 0; y < height; ++y) {
            const uint32 nextY = math::Min(y * 2 + 1, lastY);
            for (uint32 x = 0; x < width; ++x) {
                const uint32 nextX = math::Min(x * 2 + 1, lastX);
                const Vec2 cells[4] = {read(level - 1, x * 2, y * 2), read(level - 1, nextX, y * 2),
                                       read(level - 1, x * 2, nextY),
                                       read(level - 1, nextX, nextY)};
                Vec2 range = cells[0];
                for (const Vec2& cell : cells) {
                    range.x = math::Min(range.x, cell.x);
                    range.y = math::Max(range.y, cell.y);
                }

                ranges[starts[level] + usize{y} * width + x] = range;
            }
        }
    }

    settings_ = settings;
    texels_ = Move(texels);
    ranges_ = Move(ranges);
    for (uint32 level = 0; level < MaxLevels; ++level) {
        levelStarts_[level] = starts[level];
    }

    return Result<void>::Success();
}

float PolyteHeightMap::Texel(double x, double y) const noexcept {
    using namespace polyte_height_map;
    uint32 column = 0;
    uint32 row = 0;
    if (!FoldIndex(settings_.addressX, settings_.width, x, column) ||
        !FoldIndex(settings_.addressY, settings_.height, y, row)) {
        return settings_.border;
    }

    return texels_[usize{row} * settings_.width + column];
}

Vec2 PolyteHeightMap::LevelRange(uint32 level, uint32 x, uint32 y) const noexcept {
    const usize at = usize{y} * polyte_height_map::LevelSize(settings_.width, level) + x;
    return level == 0 ? Vec2(texels_[at], texels_[at]) : ranges_[levelStarts_[level] + at];
}

float PolyteHeightMap::Displacement(const Vec2& uv) const noexcept {
    using namespace polyte_height_map;
    const double x = TexelPlace(uv.x, settings_.width);
    const double y = TexelPlace(uv.y, settings_.height);
    const double left = math::Floor(x);
    const double top = math::Floor(y);
    const float alongX = static_cast<float>(x - left);
    const float alongY = static_cast<float>(y - top);
    const float upper = math::Lerp(Texel(left, top), Texel(left + 1.0, top), alongX);
    const float lower = math::Lerp(Texel(left, top + 1.0), Texel(left + 1.0, top + 1.0), alongX);
    return (math::Lerp(upper, lower, alongY) - settings_.center) * settings_.magnitude;
}

PolyteHeightRange PolyteHeightMap::DisplacementRange(const Vec2& minimum,
                                                     const Vec2& maximum) const noexcept {
    using namespace polyte_height_map;
    const Folded columns = FoldRange(settings_.addressX, settings_.width,
                                     math::Floor(TexelPlace(minimum.x, settings_.width)),
                                     math::Floor(TexelPlace(maximum.x, settings_.width)) + 1.0);
    const Folded rows = FoldRange(settings_.addressY, settings_.height,
                                  math::Floor(TexelPlace(minimum.y, settings_.height)),
                                  math::Floor(TexelPlace(maximum.y, settings_.height)) + 1.0);
    Vec2 range(NumericLimits<float>::Max(), NumericLimits<float>::Lowest());
    if (columns.border || rows.border) {
        range = Vec2(settings_.border, settings_.border);
    }

    for (uint32 row = 0; row < rows.count; ++row) {
        const Interval& y = rows.intervals[row];
        for (uint32 column = 0; column < columns.count; ++column) {
            const Interval& x = columns.intervals[column];
            uint32 level = 0;
            while ((x.last >> level) - (x.first >> level) > 1 ||
                   (y.last >> level) - (y.first >> level) > 1) {
                ++level;
            }

            for (uint32 cellY = y.first >> level; cellY <= y.last >> level; ++cellY) {
                for (uint32 cellX = x.first >> level; cellX <= x.last >> level; ++cellX) {
                    const Vec2 cell = LevelRange(level, cellX, cellY);
                    range.x = math::Min(range.x, cell.x);
                    range.y = math::Max(range.y, cell.y);
                }
            }
        }
    }

    const float first = (range.x - settings_.center) * settings_.magnitude;
    const float second = (range.y - settings_.center) * settings_.magnitude;
    return PolyteHeightRange{math::Min(first, second), math::Max(first, second)};
}

} // namespace rocks
