#pragma once

#include <AnimationGraph/Nodes/AnimationNodeEasing.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/RandomStream.h>

namespace rocks::animation_nodes {

inline constexpr uint32 MaxRandomEntries = 32;

// 무작위 재생의 클립 하나다.
struct RandomEntrySettings {
    // AnimationGraphData::clips의 번호다.
    uint32 clip = 0;
    float chance = 1.0f;
    uint32 minLoops = 0;
    uint32 maxLoops = 0;
    float minRate = 1.0f;
    float maxRate = 1.0f;
    float blendSeconds = 0.2f;
    EasingSettings easing;
};

struct PlayRandomSettings {
    // 1개에서 MaxRandomEntries개다. shuffle이 아니면 chance의 합이 0보다 크다.
    Span<const RandomEntrySettings> entries;
    bool shuffle = false;
    bool ignoreForAutomatic = false;
};

// 다음에 재생할 원소를 고른다(Docs/Design/AnimationGraph 17.7절).
class RandomEntryPicker {
public:
    // 섞어 둔 순서를 버린다.
    void Reset() noexcept {
        *this = RandomEntryPicker();
    }

    // entries의 번호다. 한 노드는 늘 같은 settings로 부른다.
    uint32 Pick(const PlayRandomSettings& settings, RandomStream& random) noexcept;

private:
    static uint32 PickByChance(Span<const RandomEntrySettings> entries,
                               RandomStream& random) noexcept;
    void Shuffle(uint32 count, RandomStream& random) noexcept;

    // 섞은 순서와, 거기서 다음에 꺼낼 자리다. 다 꺼냈거나 아직 섞지 않았으면 끝이다.
    uint8 order_[MaxRandomEntries] = {};
    uint32 next_ = MaxRandomEntries;
    // 앞 순서의 마지막 원소를 아는지다.
    bool hasLast_ = false;
    uint8 last_ = 0;
};

} // namespace rocks::animation_nodes
