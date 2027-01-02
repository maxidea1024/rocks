#pragma once

#include <Base/Types.h>

// 성장의 난수다(Docs/Design/Foliage 16.3절). 차례가 없는 함수라 눈을 어떤 차례로 봐도, 다른 눈이 더
// 나거나 빠져도 같은 값이다.
namespace rocks::plant {

// 값을 쓰는 자리다. 저장된 그래프의 나무가 달라지므로 숫자를 바꾸거나 다시 쓰지 않는다.
enum class PlantRandomUse : uint32 {
    // 키를 만드는 자리다.
    SeedKey = 1,
    TipKey = 2,
    SideKey = 3,
    SplitKey = 4,
    LostKey = 5,
    // 마디에 새로 넣은 점과 접붙인 나무다.
    PointKey = 6,
    GraftKey = 7,
    // 해를 넣는 자리다. SideChoice는 다시 해 보기를 켰을 때만 넣는다.
    TipChoice = 16,
    SideChoice = 17,
    Degradation = 18,
    // 해를 넣지 않는 자리다.
    SplitChoice = 32,
    SideCount = 33,
    SplitCount = 34,
    Length = 35,
    TipAngle = 36,
    SideAngle = 37,
    SplitAngle = 38,
    Cytokinin = 39,
    LightYears = 40,
    AgeYears = 41,
    LeafCount = 42,
    LeafFall = 43,
    // 줄기 메시의 그림을 가지마다 옮기는 만큼이다.
    MaterialU = 64,
    MaterialV = 65,
    // 가지에 놓는 자리마다다.
    SiteCount = 80,
    SiteScale = 81,
    SiteAngle = 82,
    SiteTurn = 83,
    SitePick = 84,
    SiteOrder = 85
};

// 계보의 키가 parent인 눈에서 난 index번째 눈의 키다. 씨앗이면 parent가 식물 번호다. 0은 나오지
// 않는다.
ROCKS_PLANTGRAPHTOOLS_API uint64 PlantLineageKey(uint64 parent, PlantRandomUse use,
                                                 uint32 index = 0) noexcept;

// 사용 예:
//   const PlantRandom random(settings.randomSeed);
//   if (random.Value(bud.key, PlantRandomUse::TipChoice, year) > threshold) { ... }
class PlantRandom {
public:
    explicit PlantRandom(int32 seed) noexcept : seed_(static_cast<uint32>(seed)) {
    }

    // 0 이상 1 미만이다. 같은 인자면 늘 같다. 해마다 다시 뽑지 않는 자리는 year가 0이다.
    ROCKS_PLANTGRAPHTOOLS_API float Value(uint64 key, PlantRandomUse use, uint32 year = 0,
                                          uint32 index = 0) const noexcept;

    // [minimum, maximum]의 정수다. 사이를 고르게 뽑아 반올림하므로 양 끝은 안쪽의 절반만큼
    // 나온다(UE와 같다).
    ROCKS_PLANTGRAPHTOOLS_API int32 Count(uint64 key, PlantRandomUse use, int32 minimum,
                                          int32 maximum, uint32 index = 0) const noexcept;

private:
    uint32 seed_;
};

} // namespace rocks::plant
