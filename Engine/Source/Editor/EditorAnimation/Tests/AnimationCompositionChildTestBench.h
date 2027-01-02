#pragma once

#include "AnimationCompositionEditsTestBench.h"

// 파생 컴포지션 시험이 함께 쓰는 에셋이다(Docs/Design/AnimationComposition 14장).
namespace rocks::editor::animation_composition_edits_test_support {

inline constexpr uint64 BaseId = 0x9220;
inline constexpr uint64 SprintId = 0x9221;
inline constexpr uint64 LeanId = 0x9222;
inline constexpr uint64 GallopId = 0x9223;

// 장면의 컴포지션을 /Game/Base의 자식으로 바꾼다. Base의 구성은 CompositionBench의 것이다. 클립이
// 셋 늘어난다: Sprint(2초), Lean(1초, 가산), Gallop(1초, 스켈레톤 Horse). 기록에는 남지 않는다.
inline bool MakeChild(CompositionBench& bench) noexcept {
    ObjectRegistry& registry = bench.Packages().Registry();
    const ObjectHandle self = bench.Asset(CompositionId);
    return bench.Create<AnimationComposition>("/Game/Base", BaseId) &&
           bench.Change<AnimationComposition>(bench.Asset(BaseId),
                                              [&](AnimationComposition& target) noexcept {
                                                  return bench.FillComposition(target, BaseId);
                                              }) &&
           bench.Save(BaseId) &&
           bench.MakeClip("/Game/Sprint", SprintId, SkeletonId,
                          [](AnimationClip& clip) noexcept {
                              clip.source.frameCount = 60;
                              return true;
                          }) &&
           bench.MakeClip("/Game/Lean", LeanId, SkeletonId,
                          [](AnimationClip& clip) noexcept {
                              clip.additive.type = AdditiveType::LocalSpace;
                              return true;
                          }) &&
           bench.MakeClip("/Game/Gallop", GallopId, OtherSkeletonId) &&
           bench.Modify([&](AnimationComposition& child) noexcept {
               child.slotTracks.Clear();
               child.sections.Clear();
               child.events.Clear();
               child.eventTracks.Clear();
               return registry.ClearReferences(bench.Packages().Access(), self, child.clips) &&
                      registry.SetReference(bench.Packages().Access(), self, child.parent,
                                            bench.Asset(BaseId));
           }) &&
           bench.Save(CompositionId);
}

// 검사하지 않고 바꾸기를 적는다.
inline bool AddSubstitution(CompositionBench& bench, uint64 source, uint64 target) noexcept {
    ObjectRegistry& registry = bench.Packages().Registry();
    const ObjectHandle self = bench.Asset(CompositionId);
    return bench.Modify([&](AnimationComposition& child) noexcept {
        auto& items = child.substitutions;
        const auto added = registry.AddElement(bench.Packages().Access(), self, items);
        return added && items[added.Value()].source.TryAssign(FixedId(source), StringView()) &&
               registry.SetElementReference(bench.Packages().Access(), self, items, added.Value(),
                                            items[added.Value()].target, bench.Asset(target));
    });
}

// 에셋에 적힌 바꾸기의 수다.
inline usize SubstitutionCount(CompositionBench& bench) noexcept {
    usize count = 0;
    CHECK(bench.Reads([&count](const AnimationComposition& child) noexcept {
        count = child.substitutions.Size();
        return true;
    }));
    return count;
}

} // namespace rocks::editor::animation_composition_edits_test_support
