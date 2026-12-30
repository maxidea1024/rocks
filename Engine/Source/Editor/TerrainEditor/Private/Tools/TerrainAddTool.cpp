// component 더하기 도구(Docs/Design/Terrain 7.9.4절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainAddTool.h"
#include "TerrainToolTarget.h"
#include "TerrainToolTransaction.h"

#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Error.h>
#include <Core/Math/Transform.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <Terrain/TerrainSizing.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/World/TerrainComponentKeys.h>
#include <TerrainTools/World/TerrainComponentOps.h>

namespace rocks {

namespace {

// 테두리 색이다(UE LandscapeEdModeComponentTools.cpp:780).
constexpr uint32 AddCellUsableColor = render::RenderSimpleColor(0, 255, 128);
constexpr uint32 AddCellRefusedColor = render::RenderSimpleColor(255, 0, 64);
// 칸 테두리를 도는 모서리 번호다(TerrainAddCandidate::corners).
constexpr usize AddCellOutline[] = {0, 1, 3, 2, 0};
constexpr usize AddCellEdgeCount = sizeof(AddCellOutline) / sizeof(AddCellOutline[0]) - 1;

// 지형이 차지한 칸의 범위(양 끝 포함)와 한 변의 상한이다.
struct AddCellLimits {
    IntVec2 minimum;
    IntVec2 maximum;
    int32 most = 0;

    // key까지 넓혀도 되면 넓히고 참이다. 이미 상한을 넘은 지형도 그 범위 안의 칸은 된다.
    bool TryInclude(IntVec2 key) noexcept {
        const IntVec2 low(key.x < minimum.x ? key.x : minimum.x,
                          key.y < minimum.y ? key.y : minimum.y);
        const IntVec2 high(key.x > maximum.x ? key.x : maximum.x,
                           key.y > maximum.y ? key.y : maximum.y);
        const bool isGrowingX = low.x != minimum.x || high.x != maximum.x;
        const bool isGrowingY = low.y != minimum.y || high.y != maximum.y;
        if ((isGrowingX && static_cast<int64>(high.x) - low.x + 1 > most) ||
            (isGrowingY && static_cast<int64>(high.y) - low.y + 1 > most)) {
            return false;
        }

        minimum = low;
        maximum = high;
        return true;
    }
};

IntVec2 AddCellNeighbor(IntVec2 key, const IntVec2& offset) noexcept {
    return IntVec2(key.x + offset.x, key.y + offset.y);
}

// 이어진 칸들의 모서리 높이를 채운다. 더할 수 있는 칸 목록에 있는 칸은 그 높이를 쓰고, 그보다 먼
// 칸은 앞 칸과 같이 쓰는 모서리의 높이를 이어 받는다.
class AddCellCorners {
public:
    explicit AddCellCorners(const TerrainAddCandidates& candidates, int32 quads) noexcept
        : candidates_(candidates), quads_(quads) {
    }

    Result<void> Fill(IntVec2 key, Vec3d (&corners)[TerrainAddCandidate::CornerCount]) noexcept {
        double sum = 0.0;
        usize known = 0;
        bool isKnown[TerrainAddCandidate::CornerCount] = {};
        const TerrainAddCandidate* candidate = candidates_.Find(key);
        for (usize index = 0; index < TerrainAddCandidate::CornerCount; ++index) {
            const IntVec2 vertex = Vertex(key, index);
            corners[index] = Vec3d(static_cast<double>(vertex.x) * quads_,
                                   static_cast<double>(vertex.y) * quads_, 0.0);
            const double* height = heights_.Find(TerrainComponentKeys::Pack(vertex));
            if (candidate == nullptr && height == nullptr) {
                continue;
            }

            corners[index].z = candidate != nullptr ? candidate->corners[index].z : *height;
            isKnown[index] = true;
            sum += corners[index].z;
            ++known;
        }

        for (usize index = 0; index < TerrainAddCandidate::CornerCount; ++index) {
            if (!isKnown[index]) {
                corners[index].z = known != 0 ? sum / static_cast<double>(known) : 0.0;
            }

            auto stored = heights_.FindOrAdd(TerrainComponentKeys::Pack(Vertex(key, index)),
                                             corners[index].z);
            if (!stored) {
                return Result<void>::Failure(stored.Error());
            }
        }

        return Result<void>::Success();
    }

private:
    static IntVec2 Vertex(IntVec2 key, usize corner) noexcept {
        return IntVec2(key.x + static_cast<int32>(corner % 2),
                       key.y + static_cast<int32>(corner / 2));
    }

    const TerrainAddCandidates& candidates_;
    int32 quads_;
    HashMap<uint64, double> heights_{TerrainAllocator()};
};

Result<void> AppendAddCell(const Transform& frame,
                           const Vec3d (&corners)[TerrainAddCandidate::CornerCount], uint32 color,
                           editor::SceneViewElements& elements) noexcept {
    Result<void> added = Result<void>::Success();
    for (usize edge = 0; edge < AddCellEdgeCount && added; ++edge) {
        added = elements.AddLine(render::RenderDepthGroup::Foreground,
                                 {frame.TransformPoint(corners[AddCellOutline[edge]]),
                                  frame.TransformPoint(corners[AddCellOutline[edge + 1]]), color});
    }

    return added;
}

} // namespace

StringView TerrainAddTool::TransactionTitle() const noexcept {
    return "Terrain Editing: Add";
}

Optional<TerrainToolHit> TerrainAddTool::Locate(TerrainToolTarget& target,
                                                const Ray<double>& ray) noexcept {
    return target.HitAddable(ray);
}

Result<void> TerrainAddTool::Begin(TerrainToolTarget& target, const TerrainToolHit& hit) noexcept {
    (void)target;
    (void)hit;
    return Result<void>::Success();
}

Result<void> TerrainAddTool::FindAddableCells(const TerrainToolTarget& target,
                                              Span<const IntVec2> keys,
                                              Array<IntVec2>& out) noexcept {
    out.Clear();
    const TerrainInfo* info = target.Info();
    AddCellLimits limits;
    if (info == nullptr || !info->ComponentBounds(limits.minimum, limits.maximum)) {
        return Result<void>::Success();
    }

    limits.most = TerrainSizing::MaxComponentCount(info->ComponentSizeQuads());
    // 아직 담지 않은 빈 칸이다.
    HashSet<uint64> waiting(TerrainAllocator());
    for (const IntVec2 key : keys) {
        if (info->FindComponent(key).IsNull()) {
            if (auto added = waiting.Add(TerrainComponentKeys::Pack(key)); !added) {
                return Result<void>::Failure(added.Error());
            }
        }
    }

    const auto take = [&](IntVec2 key) noexcept -> Result<void> {
        if (!waiting.Contains(TerrainComponentKeys::Pack(key)) || !limits.TryInclude(key)) {
            return Result<void>::Success();
        }

        (void)waiting.Erase(TerrainComponentKeys::Pack(key));
        return out.TryPushBack(key);
    };
    const auto fail = [&out](ErrorCode error) noexcept {
        out.Clear();
        return Result<void>::Failure(error);
    };

    // 지금 지형에 닿는 칸에서 시작해 이어지는 칸으로 넓힌다.
    for (const IntVec2 key : keys) {
        bool isTouching = false;
        for (const IntVec2& offset : TerrainComponentKeys::Neighbors) {
            isTouching = isTouching || !info->FindComponent(AddCellNeighbor(key, offset)).IsNull();
        }

        if (isTouching) {
            if (auto taken = take(key); !taken) {
                return fail(taken.Error());
            }
        }
    }

    for (usize next = 0; next < out.Size(); ++next) {
        const IntVec2 key = out[next];
        for (const IntVec2& offset : TerrainComponentKeys::Neighbors) {
            if (auto taken = take(AddCellNeighbor(key, offset)); !taken) {
                return fail(taken.Error());
            }
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainAddTool::Apply(TerrainToolTarget& target, TerrainToolTransaction& transaction,
                                   Span<const IntVec2> keys) noexcept {
    if (auto found = FindAddableCells(target, keys, cells_); !found) {
        return found;
    }

    if (cells_.IsEmpty()) {
        return Result<void>::Success();
    }

    return transaction.Run(TerrainToolTransaction::Edit::CreateLambda(
        [&](TerrainChangeSink& sink) noexcept -> Result<void> {
            return AddTerrainComponents(target.GetWorld(), target.TerrainGuid(), cells_.View(),
                                        sink, added_);
        }));
}

Result<void> TerrainAddTool::End(TerrainToolTarget& target,
                                 TerrainToolTransaction& transaction) noexcept {
    (void)target;
    (void)transaction;
    return Result<void>::Success();
}

void TerrainAddTool::Cancel(TerrainToolTarget& target) noexcept {
    (void)target; // 모두 Transaction에 들어 있다
}

Result<void> TerrainAddTool::AppendElements(TerrainToolTarget& target, Span<const IntVec2> keys,
                                            editor::SceneViewElements& elements) noexcept {
    if (target.Info() == nullptr) {
        return Result<void>::Success();
    }

    const Optional<Transform> frame = target.Subsystem()->TerrainToWorld(target.TerrainGuid());
    if (!frame) {
        return Result<void>::Success();
    }

    if (target.HasOwner()) {
        if (auto found = FindAddableCells(target, keys, cells_); !found) {
            return found;
        }
    } else {
        cells_.Clear();
    }

    const TerrainAddCandidates& candidates = target.Candidates();
    HashSet<uint64> usable(TerrainAllocator());
    AddCellCorners heights(candidates, target.ComponentSizeQuads());
    for (const IntVec2 key : cells_) {
        Vec3d corners[TerrainAddCandidate::CornerCount];
        Result<void> drawn = heights.Fill(key, corners);
        if (drawn) {
            drawn = AppendAddCell(*frame, corners, AddCellUsableColor, elements);
        }

        if (auto added = usable.Add(TerrainComponentKeys::Pack(key)); drawn && !added) {
            drawn = Result<void>::Failure(added.Error());
        }

        if (!drawn) {
            return drawn;
        }
    }

    for (const IntVec2 key : keys) {
        const TerrainAddCandidate* candidate = candidates.Find(key);
        if (candidate == nullptr || usable.Contains(TerrainComponentKeys::Pack(key))) {
            continue;
        }

        if (auto drawn = AppendAddCell(*frame, candidate->corners, AddCellRefusedColor, elements);
            !drawn) {
            return drawn;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
