#include <Renderer/VoxelPageCounts.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

// 층 하나의 페이지 점유 수와 바뀜 표시다(Docs/Design/Renderer 55.5절 RSI3a).
namespace rocks::render {

namespace {

// 단계 창에서 상자가 닿는 페이지 구간이다(양 끝 포함, 창의 최소 페이지에서 센 좌표). 닿지 않으면
// 어느 축의 first가 last보다 크다.
struct WindowPageRange {
    IntVec3 first;
    IntVec3 last;

    bool IsEmpty() const noexcept {
        return first.x > last.x || first.y > last.y || first.z > last.z;
    }
};

WindowPageRange PagesInWindow(const VoxelConeTracingSettings& settings, uint32 level,
                              const IntVec3& origin, const VoxelBounds& bounds) noexcept {
    // int32로 바꾸기 전에 창 안으로 자른다. 아주 먼 상자의 페이지 좌표는 int32에 들지 않는다.
    const double size = VoxelPageSizeOfLevel(settings, level);
    const double end = static_cast<double>(settings.pagesPerAxis);
    const auto first = [&](double low, int32 windowMin) noexcept {
        return static_cast<int32>(math::Clamp(
            platform::PlatformMath::Floor(low / size) - static_cast<double>(windowMin), 0.0, end));
    };
    const auto last = [&](double high, int32 windowMin) noexcept {
        return static_cast<int32>(
            math::Clamp(platform::PlatformMath::Floor(high / size) - static_cast<double>(windowMin),
                        -1.0, end - 1.0));
    };
    return WindowPageRange{IntVec3(first(bounds.min.x, origin.x), first(bounds.min.y, origin.y),
                                   first(bounds.min.z, origin.z)),
                           IntVec3(last(bounds.max.x, origin.x), last(bounds.max.y, origin.y),
                                   last(bounds.max.z, origin.z))};
}

uint32 LevelMask(const VoxelConeTracingSettings& settings) noexcept {
    return (1u << settings.levels) - 1u;
}

usize PagesOfLevel(const VoxelConeTracingSettings& settings) noexcept {
    return usize{settings.pagesPerAxis} * settings.pagesPerAxis * settings.pagesPerAxis;
}

} // namespace

VoxelPageCounts::VoxelPageCounts(Allocator& allocator) noexcept
    : counts_(allocator), marks_(allocator) {
}

Result<void> VoxelPageCounts::Configure(const VoxelConeTracingSettings& settings) noexcept {
    settings_ = settings;
    counts_.Clear();
    marks_.Clear();
    waitingLevels_ = 0;
    const usize pages = PagesOfLevel(settings) * settings.levels;
    auto sized = counts_.TryResize(pages);
    if (sized) {
        sized = marks_.TryResize(pages);
    }

    if (!sized) {
        counts_.Clear();
        return sized;
    }

    waitingLevels_ = LevelMask(settings);
    return Result<void>::Success();
}

void VoxelPageCounts::Clear() noexcept {
    for (uint32& count : counts_) {
        count = 0;
    }

    for (uint8& mark : marks_) {
        mark = 0;
    }

    waitingLevels_ = counts_.IsEmpty() ? 0u : LevelMask(settings_);
}

void VoxelPageCounts::MoveWindow(const Vec3d& camera) noexcept {
    for (uint8& mark : marks_) {
        mark = 0;
    }

    if (counts_.IsEmpty()) {
        return;
    }

    const usize perLevel = PagesOfLevel(settings_);
    for (uint32 level = 0; level < settings_.levels; ++level) {
        const IntVec3 origin = VoxelWindowOriginAt(settings_, level, camera);
        if (origin == origins_[level] && (waitingLevels_ & (1u << level)) == 0) {
            continue;
        }

        origins_[level] = origin;
        waitingLevels_ |= 1u << level;
        for (uint32& count : counts_.View().Slice(perLevel * level, perLevel)) {
            count = 0;
        }
    }
}

template <typename Body>
void VoxelPageCounts::ForEachPage(uint32 levels, const VoxelBounds& bounds,
                                  Body&& body) const noexcept {
    if (counts_.IsEmpty()) {
        return;
    }

    const usize width = settings_.pagesPerAxis;
    const usize perLevel = PagesOfLevel(settings_);
    for (uint32 level = 0; level < settings_.levels; ++level) {
        if ((levels & (1u << level)) == 0) {
            continue;
        }

        const WindowPageRange range = PagesInWindow(settings_, level, origins_[level], bounds);
        for (int32 z = range.first.z; z <= range.last.z; ++z) {
            for (int32 y = range.first.y; y <= range.last.y; ++y) {
                for (int32 x = range.first.x; x <= range.last.x; ++x) {
                    body(perLevel * level +
                             (static_cast<usize>(z) * width + static_cast<usize>(y)) * width +
                             static_cast<usize>(x),
                         level);
                }
            }
        }
    }
}

void VoxelPageCounts::Add(const VoxelBounds& bounds) noexcept {
    ForEachPage(VoxelAllLevels, bounds, [this](usize page, uint32 level) noexcept {
        marks_[page] |= VoxelPageMarkDirty;
        counts_[page] += (waitingLevels_ & (1u << level)) == 0 ? 1u : 0u;
    });
}

void VoxelPageCounts::Remove(const VoxelBounds& bounds) noexcept {
    ForEachPage(VoxelAllLevels, bounds, [this](usize page, uint32 level) noexcept {
        marks_[page] |= VoxelPageMarkDirty;
        counts_[page] -= (waitingLevels_ & (1u << level)) == 0 ? 1u : 0u;
    });
}

void VoxelPageCounts::MarkStale(const VoxelBounds& bounds) noexcept {
    ForEachPage(VoxelAllLevels, bounds,
                [this](usize page, uint32) noexcept { marks_[page] |= VoxelPageMarkStale; });
}

bool VoxelPageCounts::WantsRefill(const VoxelBounds& bounds) const noexcept {
    for (uint32 level = 0; level < settings_.levels; ++level) {
        if ((waitingLevels_ & (1u << level)) != 0 &&
            !PagesInWindow(settings_, level, origins_[level], bounds).IsEmpty()) {
            return true;
        }
    }

    return false;
}

void VoxelPageCounts::Refill(const VoxelBounds& bounds) noexcept {
    ForEachPage(waitingLevels_, bounds, [this](usize page, uint32) noexcept { ++counts_[page]; });
}

} // namespace rocks::render
