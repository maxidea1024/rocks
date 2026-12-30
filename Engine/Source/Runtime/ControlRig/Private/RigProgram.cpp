#include "RigProgramLinker.h"

#include <ControlRig/RigProgram.h>

namespace rocks {

RigProgram::RigProgram(Allocator& allocator) noexcept
    : instructions_(allocator), constants_(allocator), constantArrays_(allocator),
      instanceImage_(allocator), instanceArrays_(allocator), inputs_(allocator),
      outputs_(allocator), conditions_(allocator), copies_(allocator), jumps_(allocator),
      loops_(allocator), states_(allocator), nodes_(allocator), variables_(allocator),
      events_(allocator),
      settings_(allocator, FrameArenaConfig{FrameArenaConfig::MinBlockBytes, 0}) {
}

Result<void> RigProgram::Link(const RigProgramTables& tables, const RigNodeRegistry& registry,
                              NamePool& names) noexcept {
    ROCKS_ASSERT(!isLinked_ && nodes_.IsEmpty());
    RigProgramLinker linker(tables, registry, names, *this);
    auto linked = linker.Link();
    isLinked_ = linked.IsOk();
    names_ = &names;
    return linked;
}

uint32 RigProgram::FindEvent(RigEvent event, Name name) const noexcept {
    for (uint32 index = 0; index < events_.Size(); ++index) {
        if (events_[index].event == event &&
            (event != RigEvent::Named || events_[index].name == name)) {
            return index;
        }
    }

    return NoIndex;
}

uint32 RigProgram::FindVariable(Name name) const noexcept {
    for (uint32 index = 0; index < variables_.Size(); ++index) {
        if (variables_[index].name == name) {
            return index;
        }
    }

    return NoIndex;
}

} // namespace rocks
