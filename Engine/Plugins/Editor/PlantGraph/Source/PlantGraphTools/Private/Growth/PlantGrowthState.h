#pragma once

#include "PlantRandom.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Quaternion.h>
#include <Core/Result.h>
#include <PlantGraph/Growth/PlantGrowerSettings.h>
#include <PlantGraphTools/Skeleton/PlantSkeleton.h>
#include <PlantGraphTools/Skeleton/PlantSkeletonTree.h>

// 자라는 식물의 상태다(Docs/Design/Foliage 16.2절). 길이는 cm다.
namespace rocks::plant {

inline constexpr uint32 NoPlantIndex = NumericLimits<uint32>::Max();

struct GrowingBud {
    PlantPoint point;
    PlantBudGrowth growth;
    // 뿌리 쪽과 끝 쪽의 눈이다. previous는 가지의 첫 눈이면 붙은 점, 줄기의 밑동이면 없음이다.
    // next는 같은 가지의 것만이다.
    uint32 previous = NoPlantIndex;
    uint32 next = NoPlantIndex;
    uint32 branch = NoPlantIndex;
    // 가지가 줄기에서 갈라진 자리의 lengthFromRoot다.
    float trunkLength = 0.0f;
    bool isNew = false;
    bool isThickened = false;
    // 앞 성장에서 온 눈이다.
    bool isInput = false;
    bool isRemoved = false;

    float LengthFromTrunk() const noexcept {
        return point.lengthFromRoot - trunkLength;
    }
};

struct GrowingBranch {
    uint32 number = 0;
    uint32 plantNumber = 0;
    // 줄기만 쓴다.
    uint32 plantAge = 0;
    uint64 key = 0;
    uint32 parent = NoPlantIndex;
    // 그 식물의 줄기다.
    uint32 trunk = NoPlantIndex;
    // 붙은 점이다. 부모의 눈이고, 줄기면 없음이다.
    uint32 attach = NoPlantIndex;
    // 자기 눈의 처음과 끝이다. 붙은 점은 들지 않는다.
    uint32 first = NoPlantIndex;
    uint32 last = NoPlantIndex;
    // 올해 light.branch를 구했는지다.
    bool hasLight = false;
    bool isRemoved = false;

    bool IsTrunk() const noexcept {
        return parent == NoPlantIndex;
    }
};

// 눈과 가지의 배열이다. 늘 뿌리 쪽이 앞이다: previous와 attach와 parent는 자기보다 작은 색인이다.
// 그래서 앞에서부터 보면 뿌리에서 끝으로, 뒤에서부터 보면 끝에서 뿌리로 간다.
class PlantGrowthState {
public:
    ROCKS_PLANTGRAPHTOOLS_API explicit PlantGrowthState(Allocator& allocator) noexcept;

    // 뼈대를 읽는다. 붙은 점만 있는 가지는 버린다. 오류: 규칙을 어기거나 성장 자료가 없으면
    // InvalidArgument, 할당 실패.
    ROCKS_PLANTGRAPHTOOLS_API Result<void> Load(const PlantSkeleton& skeleton) noexcept;
    // 빈 skeleton에 쓴다.
    ROCKS_PLANTGRAPHTOOLS_API Result<void> Save(PlantSkeleton& skeleton) const noexcept;

    // 번호를 주고 더한다. bud.branch와 previous는 이미 있는 것이다. 오류: 상한을 넘으면
    // CapacityExceeded, 할당 실패.
    Result<void> AddBud(GrowingBud bud) noexcept;
    // attach에서 나는 빈 가지를 더하고 색인을 준다. 바로 AddBud로 첫 눈을 넣는다.
    ROCKS_PLANTGRAPHTOOLS_API Result<uint32> AddBranch(uint32 attach, uint64 key) noexcept;

    // isRemoved인 눈과 가지를 뺀다. 가지가 빠지면 그 눈과 아래 가지가, 눈이 빠지면 거기 붙은 가지가
    // 함께 빠진다. 남은 것의 차례는 그대로다.
    ROCKS_PLANTGRAPHTOOLS_API Result<void> Compact() noexcept;

    const GrowingBranch& BranchOf(const GrowingBud& bud) const noexcept {
        return branches[bud.branch];
    }

    // 그 식물이 자란 해의 수다.
    uint32 PlantAge(const GrowingBud& bud) const noexcept {
        return branches[BranchOf(bud).trunk].plantAge;
    }

    // 그 식물의 땅의 높이다(밑동의 높이).
    float GroundHeight(const GrowingBud& bud) const noexcept {
        return buds[branches[BranchOf(bud).trunk].first].point.position.z;
    }

    Array<GrowingBud> buds;
    Array<GrowingBranch> branches;

private:
    Result<void> OrderRows(const PlantSkeleton& skeleton, const PlantSkeletonTree& tree,
                           Array<uint32>& branchOrder, Array<uint32>& pointOrder) const noexcept;
    Result<void> LoadRows(const PlantSkeleton& skeleton, const PlantSkeletonTree& tree,
                          Span<const uint32> branchOrder, Span<const uint32> pointOrder) noexcept;
    void FillKeys() noexcept;
    // next, first, last, trunk, trunkLength를 previous와 branch에서 다시 구한다.
    void Relink() noexcept;

    uint32 nextBudNumber_ = 1;
    uint32 nextBranchNumber_ = 1;
};

// 한 해의 계산들이 함께 보는 것이다.
struct PlantGrowthStep {
    const PlantGrowerSettings& settings;
    PlantRandom random;
    PlantGrowthState& state;
};

// 눈의 방향 셋이다.
struct PlantBudFrame {
    Vec3 apical;
    Vec3 axillary;
    Vec3 up;

    PlantBudFrame Turned(const Quat& turn) const noexcept {
        return {turn.RotateVector(apical), turn.RotateVector(axillary), turn.RotateVector(up)};
    }
};

// axis를 축으로 radians만큼 돈다. axis의 길이가 0이면 돌지 않는다.
ROCKS_PLANTGRAPHTOOLS_API Quat TurnAbout(const Vec3& axis, float radians) noexcept;
// from에서 to로 가는 가장 짧은 회전이다. 길이가 0인 쪽이 있으면 돌지 않는다.
ROCKS_PLANTGRAPHTOOLS_API Quat TurnBetween(const Vec3& from, const Vec3& to) noexcept;

// 굵기 하나가 해마다 늘어나는 만큼(cm)이다. 씨앗의 굵기와 눈의 배율을 건다.
float YearlyThickening(const PlantGrowthSettings& settings, const PlantBudGrowth& bud) noexcept;

// 한 해의 계산이다(Docs/Design/Foliage 16.5절의 차례). 오류: 할당 실패, SproutPlantBuds는 상한을
// 넘으면 CapacityExceeded.
Result<void> AgePlantBranches(const PlantGrowthStep& step) noexcept;
ROCKS_PLANTGRAPHTOOLS_API Result<void> SproutPlantBuds(const PlantGrowthStep& step) noexcept;
void ThickenPlantWood(const PlantGrowthStep& step) noexcept;
ROCKS_PLANTGRAPHTOOLS_API Result<void> BendPlantBranches(const PlantGrowthStep& step) noexcept;
ROCKS_PLANTGRAPHTOOLS_API Result<void> BreakPlantBranches(const PlantGrowthStep& step) noexcept;

} // namespace rocks::plant
