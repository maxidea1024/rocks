#include "AnimationProgramLinker.h"
#include "AnimationStateMachine.h"

#include <AnimationGraph/AnimationGraphProgram.h>
#include <AnimationGraph/AnimationProgramFormat.h>

namespace rocks {

AnimationGraphProgram::AnimationGraphProgram(Allocator& allocator) noexcept
    : nodeTypes_(allocator),
      arena_(allocator, FrameArenaConfig{FrameArenaConfig::MinBlockBytes, 0}) {
}

uint32 AnimationGraphProgram::FindParameter(Name name) const noexcept {
    uint32 index = 0;
    while (index < parameters_.Size() && !(parameters_[index].name == name)) {
        ++index;
    }

    return index;
}

Name AnimationGraphProgram::FindStateName(uint32 machine, uint32 state) const noexcept {
    if (machine >= machines_.Size() || state >= machines_[machine].machine->states.Size()) {
        return Name{};
    }

    const AnimationMachineState& found = machines_[machine].machine->states[state];
    return found.isJunction ? Name{} : found.name;
}

Result<SharedPtr<const AnimationGraphProgram>>
LinkAnimationProgram(const AnimationProgramTables& tables, const AnimationNodeRegistry& nodes,
                     NamePool& names, Allocator& allocator) noexcept {
    using Program = SharedPtr<const AnimationGraphProgram>;
    auto made = SharedPtr<AnimationGraphProgram>::TryMake(allocator, allocator);
    if (!made) {
        return Result<Program>::Failure(made.Error());
    }

    AnimationProgramLinker linker(tables, nodes, names, allocator, *made.Value());
    if (auto linked = linker.Link(); !linked) {
        return Result<Program>::Failure(linked.Error());
    }

    return Result<Program>::Success(Program(Move(made.Value())));
}

Result<SharedPtr<const AnimationGraphProgram>>
LoadAnimationProgram(Span<const uint8> bytes, const AnimationNodeRegistry& nodes, NamePool& names,
                     Allocator& allocator) noexcept {
    AnimationProgramTables tables(allocator);
    if (auto read = ReadAnimationProgramTables(bytes, names, tables); !read) {
        return Result<SharedPtr<const AnimationGraphProgram>>::Failure(read.Error());
    }

    return LinkAnimationProgram(tables, nodes, names, allocator);
}

} // namespace rocks
