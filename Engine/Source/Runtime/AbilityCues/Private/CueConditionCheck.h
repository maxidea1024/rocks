#pragma once

namespace rocks {

class RandomStream;
class World;
struct CueConditionTemplate;

namespace detail {

struct QueuedAbilityCue;

// cue가 condition에 모두 맞는지다(Docs/Design/Abilities 8.4절). 확률은 부를 때마다 random에서 새로
// 뽑는다.
bool MeetsCueCondition(World& world, const CueConditionTemplate& condition,
                       const QueuedAbilityCue& cue, RandomStream& random) noexcept;

} // namespace detail
} // namespace rocks
