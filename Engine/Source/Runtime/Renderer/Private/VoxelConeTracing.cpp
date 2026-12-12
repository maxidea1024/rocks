#include <Renderer/VoxelConeTracing.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

// VoxelConeTracing 설정과 sparse brick clipmap이다(Docs/Design/Renderer 36.2절 VC1).
namespace rocks::render {

namespace {

constexpr uint32 VoxelMaxLevels = 8;
constexpr uint32 VoxelMinPagesPerAxis = 2;
constexpr uint32 VoxelMaxPagesPerAxis = 32;
constexpr uint32 VoxelMaxIntegrationMode = 2;
constexpr uint32 VoxelMaxBounces = 3;
constexpr uint32 VoxelSmallBrickPool = 128;
constexpr uint32 VoxelLargeBrickPool = 256;

int32 VoxelFloorDiv(double value, double size) noexcept {
    return static_cast<int32>(platform::PlatformMath::Floor(value / size));
}

// 음수도 [0, n)으로 가는 나머지다.
int32 VoxelWrap(int32 value, int32 n) noexcept {
    const int32 r = value % n;
    return r < 0 ? r + n : r;
}

int32 VoxelChebyshev(const IntVec3& a, const IntVec3& b) noexcept {
    return math::Max(math::Abs(a.x - b.x), math::Max(math::Abs(a.y - b.y), math::Abs(a.z - b.z)));
}

bool VoxelFinitePositive(float value) noexcept {
    return math::IsFinite(value) && value > 0.0f;
}

} // namespace

const char* ValidateVoxelConeTracingSettings(const VoxelConeTracingSettings& settings) noexcept {
    if (settings.levels == 0 || settings.levels > VoxelMaxLevels) {
        return "voxel clipmap levels must be 1 to 8";
    }

    if (settings.pagesPerAxis < VoxelMinPagesPerAxis ||
        settings.pagesPerAxis > VoxelMaxPagesPerAxis || settings.pagesPerAxis % 2 != 0) {
        return "voxel clipmap pages per axis must be an even number from 2 to 32";
    }

    if (settings.brickPoolResolution != VoxelSmallBrickPool &&
        settings.brickPoolResolution != VoxelLargeBrickPool) {
        return "voxel brick pool resolution must be 128 or 256";
    }

    if (!VoxelFinitePositive(settings.minVoxelSize) ||
        !VoxelFinitePositive(settings.coneMaxLength)) {
        return "voxel size and cone length must be positive and finite";
    }

    if (settings.integrationMode > VoxelMaxIntegrationMode || settings.bounces > VoxelMaxBounces) {
        return "voxel integration mode must be 0 to 2 and bounces 0 to 3";
    }

    return nullptr;
}

uint32 VoxelBrickCapacity(const VoxelConeTracingSettings& settings) noexcept {
    const uint32 perAxis = settings.brickPoolResolution / VoxelBrickSize;
    return perAxis * perAxis * perAxis;
}

double VoxelSizeOfLevel(const VoxelConeTracingSettings& settings, uint32 level) noexcept {
    return static_cast<double>(settings.minVoxelSize) * static_cast<double>(1u << level);
}

double VoxelPageSizeOfLevel(const VoxelConeTracingSettings& settings, uint32 level) noexcept {
    return VoxelSizeOfLevel(settings, level) * static_cast<double>(VoxelBrickSize);
}

IntVec3 VoxelPageOf(const VoxelConeTracingSettings& settings, uint32 level,
                    const Vec3d& position) noexcept {
    const double size = VoxelPageSizeOfLevel(settings, level);
    return IntVec3(VoxelFloorDiv(position.x, size), VoxelFloorDiv(position.y, size),
                   VoxelFloorDiv(position.z, size));
}

VoxelClipmap::VoxelClipmap(Allocator& allocator) noexcept
    : pages_(allocator), origins_(allocator), freeBricks_(allocator), occupiedScratch_(allocator) {
}

Result<void> VoxelClipmap::Configure(const VoxelConeTracingSettings& settings) noexcept {
    if (ValidateVoxelConeTracingSettings(settings) != nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize perLevel =
        static_cast<usize>(settings.pagesPerAxis) * settings.pagesPerAxis * settings.pagesPerAxis;
    const usize total = perLevel * settings.levels;
    const uint32 capacity = VoxelBrickCapacity(settings);
    if (!pages_.TryResize(total) || !occupiedScratch_.TryResize(total) ||
        !origins_.TryResize(settings.levels) || !freeBricks_.TryResize(capacity)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (Page& page : pages_) {
        page = Page{};
    }

    for (IntVec3& origin : origins_) {
        origin = IntVec3(0, 0, 0);
    }

    // 뒤에서 꺼내므로 낮은 번호가 먼저 나간다.
    for (uint32 index = 0; index < capacity; ++index) {
        freeBricks_[index] = capacity - 1 - index;
    }

    settings_ = settings;
    configured_ = true;
    brickOverflow_ = 0;
    return Result<void>::Success();
}

usize VoxelClipmap::SlotOf(uint32 level, const IntVec3& page) const noexcept {
    const int32 n = static_cast<int32>(settings_.pagesPerAxis);
    const usize x = static_cast<usize>(VoxelWrap(page.x, n));
    const usize y = static_cast<usize>(VoxelWrap(page.y, n));
    const usize z = static_cast<usize>(VoxelWrap(page.z, n));
    const usize p = settings_.pagesPerAxis;
    return static_cast<usize>(level) * p * p * p + (z * p + y) * p + x;
}

bool VoxelClipmap::InWindow(uint32 level, const IntVec3& page) const noexcept {
    const IntVec3& origin = origins_[level];
    const int32 n = static_cast<int32>(settings_.pagesPerAxis);
    return page.x >= origin.x && page.x < origin.x + n && page.y >= origin.y &&
           page.y < origin.y + n && page.z >= origin.z && page.z < origin.z + n;
}

void VoxelClipmap::ReleasePage(Page& page) noexcept {
    if (page.brick != VoxelNoBrick) {
        (void)freeBricks_.TryPushBack(page.brick);
        page.brick = VoxelNoBrick;
    }
}

void VoxelClipmap::Update(const Vec3d& camera, Span<const VoxelBounds> occupied) noexcept {
    if (!configured_) {
        return;
    }

    camera_ = camera;
    const int32 n = static_cast<int32>(settings_.pagesPerAxis);
    for (uint8& value : occupiedScratch_) {
        value = 0;
    }

    for (uint32 level = 0; level < settings_.levels; ++level) {
        const IntVec3 center = VoxelPageOf(settings_, level, camera);
        origins_[level] = IntVec3(center.x - n / 2, center.y - n / 2, center.z - n / 2);
        const double size = VoxelPageSizeOfLevel(settings_, level);
        const IntVec3& origin = origins_[level];
        for (const VoxelBounds& bounds : occupied) {
            const int32 x0 = math::Max(VoxelFloorDiv(bounds.min.x, size), origin.x);
            const int32 y0 = math::Max(VoxelFloorDiv(bounds.min.y, size), origin.y);
            const int32 z0 = math::Max(VoxelFloorDiv(bounds.min.z, size), origin.z);
            const int32 x1 = math::Min(VoxelFloorDiv(bounds.max.x, size), origin.x + n - 1);
            const int32 y1 = math::Min(VoxelFloorDiv(bounds.max.y, size), origin.y + n - 1);
            const int32 z1 = math::Min(VoxelFloorDiv(bounds.max.z, size), origin.z + n - 1);
            for (int32 z = z0; z <= z1; ++z) {
                for (int32 y = y0; y <= y1; ++y) {
                    for (int32 x = x0; x <= x1; ++x) {
                        occupiedScratch_[SlotOf(level, IntVec3(x, y, z))] = 1;
                    }
                }
            }
        }

        for (int32 sz = 0; sz < n; ++sz) {
            for (int32 sy = 0; sy < n; ++sy) {
                for (int32 sx = 0; sx < n; ++sx) {
                    // 슬롯이 가리키는 창 안 world 페이지다(toroidal).
                    const IntVec3 world(origin.x + VoxelWrap(sx - origin.x, n),
                                        origin.y + VoxelWrap(sy - origin.y, n),
                                        origin.z + VoxelWrap(sz - origin.z, n));
                    const usize slot = SlotOf(level, world);
                    Page& page = pages_[slot];
                    const bool occupiedNow = occupiedScratch_[slot] != 0;
                    if (!page.live || !(page.page == world)) {
                        // 창을 떠난 페이지는 brick을 돌려주고 새 페이지가 자리를 받는다.
                        ReleasePage(page);
                        page.live = true;
                        page.page = world;
                        page.occupied = occupiedNow;
                        page.dirty = occupiedNow;
                        continue;
                    }

                    if (occupiedNow && !page.occupied) {
                        page.occupied = true;
                        page.dirty = true;
                    } else if (!occupiedNow && page.occupied) {
                        ReleasePage(page);
                        page.occupied = false;
                        page.dirty = false;
                    }
                }
            }
        }
    }
}

void VoxelClipmap::MarkDirty(const Vec3d& min, const Vec3d& max) noexcept {
    if (!configured_) {
        return;
    }

    const int32 n = static_cast<int32>(settings_.pagesPerAxis);
    for (uint32 level = 0; level < settings_.levels; ++level) {
        const double size = VoxelPageSizeOfLevel(settings_, level);
        const IntVec3& origin = origins_[level];
        const int32 x0 = math::Max(VoxelFloorDiv(min.x, size), origin.x);
        const int32 y0 = math::Max(VoxelFloorDiv(min.y, size), origin.y);
        const int32 z0 = math::Max(VoxelFloorDiv(min.z, size), origin.z);
        const int32 x1 = math::Min(VoxelFloorDiv(max.x, size), origin.x + n - 1);
        const int32 y1 = math::Min(VoxelFloorDiv(max.y, size), origin.y + n - 1);
        const int32 z1 = math::Min(VoxelFloorDiv(max.z, size), origin.z + n - 1);
        for (int32 z = z0; z <= z1; ++z) {
            for (int32 y = y0; y <= y1; ++y) {
                for (int32 x = x0; x <= x1; ++x) {
                    Page& page = pages_[SlotOf(level, IntVec3(x, y, z))];
                    if (page.live && page.occupied) {
                        page.dirty = true;
                    }
                }
            }
        }
    }
}

void VoxelClipmap::TakeUpdates(uint32 budget, Array<VoxelPageUpdate>& out) noexcept {
    out.Clear();
    if (!configured_) {
        return;
    }

    // 후보를 (단계, 체비셰프 거리, z, y, x) 순으로 예산만큼 고른다(선택 정렬 — 페이지 수가 작다).
    const usize perLevel = static_cast<usize>(settings_.pagesPerAxis) * settings_.pagesPerAxis *
                           settings_.pagesPerAxis;
    while (out.Size() < budget) {
        Page* best = nullptr;
        uint32 bestLevel = 0;
        int32 bestDistance = 0;
        for (usize slot = 0; slot < pages_.Size(); ++slot) {
            Page& page = pages_[slot];
            if (!page.live || !page.occupied || !page.dirty) {
                continue;
            }

            const uint32 level = static_cast<uint32>(slot / perLevel);
            const int32 distance =
                VoxelChebyshev(page.page, VoxelPageOf(settings_, level, camera_));
            const bool better =
                best == nullptr || level < bestLevel ||
                (level == bestLevel &&
                 (distance < bestDistance ||
                  (distance == bestDistance &&
                   (page.page.z < best->page.z ||
                    (page.page.z == best->page.z &&
                     (page.page.y < best->page.y ||
                      (page.page.y == best->page.y && page.page.x < best->page.x)))))));
            if (better) {
                best = &page;
                bestLevel = level;
                bestDistance = distance;
            }
        }

        if (best == nullptr) {
            return;
        }

        if (best->brick == VoxelNoBrick) {
            if (freeBricks_.IsEmpty()) {
                // brick이 모자라면 이번 프레임은 멈춘다(dirty는 남는다 — 다른 페이지가 brick을
                // 돌려주면 다음 프레임에 그린다).
                ++brickOverflow_;
                return;
            }

            best->brick = freeBricks_.TryPopBack().Value();
        }

        best->dirty = false;
        if (!out.TryPushBack(VoxelPageUpdate{bestLevel, best->page, best->brick})) {
            best->dirty = true;
            return;
        }
    }
}

IntVec3 VoxelClipmap::WindowOrigin(uint32 level) const noexcept {
    return level < origins_.Size() ? origins_[level] : IntVec3(0, 0, 0);
}

uint32 VoxelClipmap::BrickOf(uint32 level, const IntVec3& page) const noexcept {
    if (!configured_ || level >= settings_.levels || !InWindow(level, page)) {
        return VoxelNoBrick;
    }

    const Page& entry = pages_[SlotOf(level, page)];
    return entry.live && entry.page == page ? entry.brick : VoxelNoBrick;
}

bool VoxelClipmap::IsOccupied(uint32 level, const IntVec3& page) const noexcept {
    if (!configured_ || level >= settings_.levels || !InWindow(level, page)) {
        return false;
    }

    const Page& entry = pages_[SlotOf(level, page)];
    return entry.live && entry.page == page && entry.occupied;
}

bool VoxelClipmap::IsDirty(uint32 level, const IntVec3& page) const noexcept {
    if (!configured_ || level >= settings_.levels || !InWindow(level, page)) {
        return false;
    }

    const Page& entry = pages_[SlotOf(level, page)];
    return entry.live && entry.page == page && entry.dirty;
}

uint32 VoxelClipmap::FreeBrickCount() const noexcept {
    return static_cast<uint32>(freeBricks_.Size());
}

} // namespace rocks::render
