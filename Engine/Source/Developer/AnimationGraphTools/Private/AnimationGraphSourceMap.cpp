#include <AnimationGraphTools/AnimationGraphSourceMap.h>
#include <Core/Algorithms.h>

namespace rocks {

void AnimationGraphSourceMap::Clear() noexcept {
    program = ContentHash();
    poses.Clear();
    blends.Clear();
    firstInputNames.Clear();
    inputNames.Clear();
    machines.Clear();
    states.Clear();
    transitions.Clear();
    values.Clear();
}

Span<const String> AnimationGraphSourceMap::InputNames(uint32 pose) const noexcept {
    if (pose >= firstInputNames.Size()) {
        return {};
    }

    const usize first = firstInputNames[pose];
    const usize end =
        pose + 1 < firstInputNames.Size() ? firstInputNames[pose + 1] : inputNames.Size();
    return inputNames.View().Slice(first, end - first);
}

const AnimationSourceValue* AnimationGraphSourceMap::FindValue(Guid node, Name pin) const noexcept {
    const usize first = algo::LowerBound(
        values.View(), node, [](const AnimationSourceValue& value, const Guid& key) noexcept {
            return GuidLess(value.source.node, key);
        });
    for (usize index = first; index < values.Size() && values[index].source.node == node; ++index) {
        if (values[index].pin == pin) {
            return &values[index];
        }
    }

    return nullptr;
}

} // namespace rocks
