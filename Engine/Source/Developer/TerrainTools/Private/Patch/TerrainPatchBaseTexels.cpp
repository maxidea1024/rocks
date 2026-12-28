// 패치 텍스처의 texel을 읽을 component로 나누기(Docs/Design/Terrain 15.9절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainPatchBaseTexels.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/HashMap.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

namespace rocks {

namespace {

constexpr uint32 PatchBaseNoComponent = NumericLimits<uint32>::Max();
// 칸의 경계에 이만큼 가까운 자리(정점)는 이웃 칸의 것이기도 하다. 자리 계산의 오차로 지형의 변이
// 빈 칸으로 가지 않는다.
constexpr double PatchBaseEdgeTolerance = 1.0e-4;

// 칸 key의 [0, 1] 사각형까지의 거리 제곱이다. 단위는 칸이다.
double PatchBaseDistance(const IntVec2& key, const Vec2d& cell) noexcept {
    const Vec2d low(static_cast<double>(key.x), static_cast<double>(key.y));
    const double x = cell.x - math::Clamp(cell.x, low.x, low.x + 1.0);
    const double y = cell.y - math::Clamp(cell.y, low.y, low.y + 1.0);
    return x * x + y * y;
}

// 자리가 든 component를 찾는다. 자리는 모두 칸 단위다.
class PatchBaseFinder {
public:
    explicit PatchBaseFinder(Span<const IntVec2> keys) noexcept : keys_(keys) {
    }

    Result<void> Prepare() noexcept {
        if (auto reserved = byKey_.Reserve(keys_.Size()); !reserved) {
            return reserved;
        }

        low_ = keys_[0];
        high_ = keys_[0];
        for (usize index = 0; index < keys_.Size(); ++index) {
            const IntVec2 key = keys_[index];
            low_ = IntVec2(math::Min(low_.x, key.x), math::Min(low_.y, key.y));
            high_ = IntVec2(math::Max(high_.x, key.x), math::Max(high_.y, key.y));
            if (auto added = byKey_.InsertOrAssign(Pack(key), static_cast<uint32>(index)); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        return Result<void>::Success();
    }

    // cell이 든 component다. 경계의 tolerance 안이면 이웃의 것도 된다. 없으면
    // PatchBaseNoComponent다.
    uint32 Inside(const Vec2d& cell, double tolerance) const noexcept {
        const IntVec2 own = CellOf(cell);
        if (const uint32 found = At(own); found != PatchBaseNoComponent) {
            return found;
        }

        for (int32 corner = 0; corner < 4; ++corner) {
            const Vec2d away((corner & 1) != 0 ? tolerance : -tolerance,
                             (corner & 2) != 0 ? tolerance : -tolerance);
            if (const uint32 found = At(CellOf(cell + away)); found != PatchBaseNoComponent) {
                return found;
            }
        }

        return PatchBaseNoComponent;
    }

    // 지형의 경계로 자른 자리에서 가장 가까운 component다. 거리가 같으면 앞의 것이다.
    Result<uint32> Nearest(const Vec2d& cell) noexcept {
        const Vec2d clamped(
            math::Clamp(cell.x, static_cast<double>(low_.x), static_cast<double>(high_.x) + 1.0),
            math::Clamp(cell.y, static_cast<double>(low_.y), static_cast<double>(high_.y) + 1.0));
        auto range = CandidatesOf(CellOf(clamped));
        if (!range) {
            return Result<uint32>::Failure(range.Error());
        }

        uint32 best = 0;
        double bestDistance = NumericLimits<double>::Max();
        for (uint32 at = range.Value().first; at < range.Value().last; ++at) {
            const double distance = PatchBaseDistance(keys_[candidates_[at]], clamped);
            if (distance < bestDistance) {
                bestDistance = distance;
                best = candidates_[at];
            }
        }

        return Result<uint32>::Success(best);
    }

private:
    struct Range {
        uint32 first = 0;
        uint32 last = 0;
    };

    static uint64 Pack(const IntVec2& key) noexcept {
        return (static_cast<uint64>(static_cast<uint32>(key.x)) << 32) |
               static_cast<uint64>(static_cast<uint32>(key.y));
    }

    static IntVec2 CellOf(const Vec2d& cell) noexcept {
        constexpr double Limit = 1073741824.0;
        return IntVec2(static_cast<int32>(math::Clamp(math::Floor(cell.x), -Limit, Limit)),
                       static_cast<int32>(math::Clamp(math::Floor(cell.y), -Limit, Limit)));
    }

    uint32 At(const IntVec2& key) const noexcept {
        const uint32* const found = byKey_.Find(Pack(key));
        return found != nullptr ? *found : PatchBaseNoComponent;
    }

    // 칸 cell 안의 어느 자리에서든 가장 가까울 수 있는 component들이다. 칸마다 한 번만 찾는다.
    Result<Range> CandidatesOf(const IntVec2& cell) noexcept {
        if (const Range* const known = ranges_.Find(Pack(cell)); known != nullptr) {
            return Result<Range>::Success(*known);
        }

        // 두 칸 사이의 거리는 가운데 거리에서 칸의 대각선 하나 안에 있다.
        constexpr double CellDiagonal = 1.5;
        const Vec2d middle(static_cast<double>(cell.x) + 0.5, static_cast<double>(cell.y) + 0.5);
        double nearest = NumericLimits<double>::Max();
        for (const IntVec2& key : keys_) {
            nearest = math::Min(nearest, PatchBaseDistance(key, middle));
        }

        const double reach = math::Sqrt(nearest) + CellDiagonal;
        Range range;
        range.first = static_cast<uint32>(candidates_.Size());
        for (usize index = 0; index < keys_.Size(); ++index) {
            if (PatchBaseDistance(keys_[index], middle) > reach * reach) {
                continue;
            }

            if (auto added = candidates_.TryPushBack(static_cast<uint32>(index)); !added) {
                return Result<Range>::Failure(added.Error());
            }
        }

        range.last = static_cast<uint32>(candidates_.Size());
        if (auto added = ranges_.InsertOrAssign(Pack(cell), range); !added) {
            return Result<Range>::Failure(added.Error());
        }

        return Result<Range>::Success(range);
    }

    Span<const IntVec2> keys_;
    IntVec2 low_;
    IntVec2 high_;
    HashMap<uint64, uint32> byKey_{TerrainAllocator()};
    HashMap<uint64, Range> ranges_{TerrainAllocator()};
    Array<uint32> candidates_{TerrainAllocator()};
};

} // namespace

TerrainPatchBaseTexels::TerrainPatchBaseTexels(const TerrainPatchUvMapping& uv, IntVec2 size,
                                               int32 componentSizeQuads) noexcept
    : uv_(uv), size_(size), quads_(static_cast<double>(componentSizeQuads)) {
}

Result<TerrainPatchBaseTexels> TerrainPatchBaseTexels::Make(const TerrainPatchUvMapping& uv,
                                                            IntVec2 size, Span<const IntVec2> keys,
                                                            int32 componentSizeQuads) noexcept {
    using TexelsResult = Result<TerrainPatchBaseTexels>;
    if (keys.IsEmpty()) {
        return TexelsResult::Failure(ErrorCode::NotFound);
    }

    TerrainPatchBaseTexels made(uv, size, componentSizeQuads);
    const usize count = static_cast<usize>(size.x) * static_cast<usize>(size.y);
    Array<uint32> components(TerrainAllocator());
    if (auto copied = made.keys_.TryAppend(keys); !copied) {
        return TexelsResult::Failure(copied.Error());
    }

    if (auto resized = made.starts_.TryResize(keys.Size() + 1); !resized) {
        return TexelsResult::Failure(resized.Error());
    }

    if (auto resized = made.order_.TryResize(count); !resized) {
        return TexelsResult::Failure(resized.Error());
    }

    if (auto resized = components.TryResize(count); !resized) {
        return TexelsResult::Failure(resized.Error());
    }

    PatchBaseFinder finder(keys);
    if (auto prepared = finder.Prepare(); !prepared) {
        return TexelsResult::Failure(prepared.Error());
    }

    for (uint32& start : made.starts_) {
        start = 0;
    }

    for (usize texel = 0; texel < count; ++texel) {
        const Vec2d cell = made.VertexOf(static_cast<uint32>(texel)) / made.quads_;
        uint32 found = finder.Inside(cell, PatchBaseEdgeTolerance / made.quads_);
        if (found == PatchBaseNoComponent) {
            ++made.outsideCount_;
            auto nearest = finder.Nearest(cell);
            if (!nearest) {
                return TexelsResult::Failure(nearest.Error());
            }

            found = nearest.Value();
        }

        components[texel] = found;
        ++made.starts_[found + 1];
    }

    for (usize index = 0; index < keys.Size(); ++index) {
        made.starts_[index + 1] += made.starts_[index];
    }

    // 채우는 동안 starts_[c]는 c의 다음 자리다. 끝나면 c + 1의 시작이 되므로 한 칸 민다.
    for (usize texel = 0; texel < count; ++texel) {
        made.order_[made.starts_[components[texel]]++] = static_cast<uint32>(texel);
    }

    for (usize index = keys.Size(); index > 0; --index) {
        made.starts_[index] = made.starts_[index - 1];
    }

    made.starts_[0] = 0;
    return TexelsResult::Success(Move(made));
}

Vec2d TerrainPatchBaseTexels::VertexOf(uint32 texel) const noexcept {
    const uint32 width = static_cast<uint32>(size_.x);
    return uv_.VertexAt(
        Vec2d((static_cast<double>(texel % width) + 0.5) / static_cast<double>(size_.x),
              (static_cast<double>(texel / width) + 0.5) / static_cast<double>(size_.y)));
}

Vec2d TerrainPatchBaseTexels::LocalOf(uint32 texel, usize component) const noexcept {
    const Vec2d vertex = VertexOf(texel);
    const IntVec2 key = keys_[component];
    return Vec2d(math::Clamp(vertex.x - static_cast<double>(key.x) * quads_, 0.0, quads_),
                 math::Clamp(vertex.y - static_cast<double>(key.y) * quads_, 0.0, quads_));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
