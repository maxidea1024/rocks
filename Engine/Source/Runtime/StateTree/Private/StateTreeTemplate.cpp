#include <Platform/Atomics.h>
#include <Platform/Fatal.h>
#include <StateTree/StateTreeTemplate.h>

namespace rocks {

namespace {

// 마지막으로 준 template 번호다.
uint32 StateTreeLastTemplateNumber = 0;

uint32 NextStateTreeTemplateNumber() noexcept {
    return platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&StateTreeLastTemplateNumber,
                                                                    uint32{1}) +
           1;
}

// index의 id다(없으면 빈 id).
Guid StateTreeIdOf(Span<const StateTreeTemplate::IdEntry> table, uint16 index) noexcept {
    for (const StateTreeTemplate::IdEntry& entry : table) {
        if (entry.index == index) {
            return entry.id;
        }
    }

    return Guid{};
}

// id 순 테이블에서 id를 찾는다(없으면 null).
const StateTreeTemplate::IdEntry* FindStateTreeIdEntry(Span<const StateTreeTemplate::IdEntry> table,
                                                       const Guid& id) noexcept {
    usize low = 0;
    usize high = table.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (GuidLess(table[middle].id, id)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < table.Size() && table[low].id == id ? &table[low] : nullptr;
}

} // namespace

StateTreeTemplate::StateTreeTemplate(Allocator& allocator) noexcept
    : states_(allocator), transitions_(allocator), frames_(allocator), linkedAssets_(allocator),
      nodes_(allocator), instanceTemplates_(allocator), executionRuntimeTemplates_(allocator),
      stateIds_(allocator), nodeIds_(allocator), transitionIds_(allocator),
      contextDataDescs_(allocator), externalDataDescs_(allocator), copies_(allocator),
      copyBatches_(allocator), copySteps_(allocator), objectHops_(allocator),
      propertyReferences_(allocator), completionDispatchers_(allocator), bindingTypes_(allocator),
      objectServices_(allocator), stateNames_(allocator), text_(allocator), assetName_(allocator),
      number_(NextStateTreeTemplateNumber()) {
}

StateTreeTemplate::~StateTreeTemplate() noexcept = default;

const StateTreeRuntimeNode& StateTreeTemplate::Node(usize index) const noexcept {
    if (index >= nodes_.Size()) {
        platform::Fatal("StateTreeTemplate node index out of range");
    }

    return *nodes_[index];
}

StringView StateTreeTemplate::StateName(StateTreeStateHandle state) const noexcept {
    if (state.index >= stateNames_.Size()) {
        platform::Fatal("StateTreeTemplate state name index out of range");
    }

    const TextRange& range = stateNames_[state.index];
    return StringView(text_.Data() + range.begin, range.size);
}

StateTreeStateHandle StateTreeTemplate::FindState(const Guid& id) const noexcept {
    const IdEntry* entry = FindStateTreeIdEntry(stateIds_.View(), id);
    return entry != nullptr ? StateTreeStateHandle{entry->index} : StateTreeStateHandle::Invalid();
}

StateTreeIndex16 StateTreeTemplate::FindNode(const Guid& id) const noexcept {
    const IdEntry* entry = FindStateTreeIdEntry(nodeIds_.View(), id);
    return entry != nullptr ? StateTreeIndex16{entry->index} : StateTreeIndex16{};
}

Guid StateTreeTemplate::StateId(StateTreeStateHandle state) const noexcept {
    return StateTreeIdOf(stateIds_.View(), state.index);
}

Guid StateTreeTemplate::TransitionId(StateTreeIndex16 transition) const noexcept {
    return StateTreeIdOf(transitionIds_.View(), transition.value);
}

StateTreeIndex16 StateTreeTemplate::FindContextData(StringView name) const noexcept {
    // 문맥 data는 StateTreeMaxDataViews개 이하라 차례로 본다.
    for (usize index = 0; index < contextDataDescs_.Size(); ++index) {
        if (contextDataDescs_[index].name == name) {
            return StateTreeIndex16{static_cast<uint16>(index)};
        }
    }

    return StateTreeIndex16{};
}

StateTreeIndex16 StateTreeTemplate::FindTransition(const Guid& id) const noexcept {
    const IdEntry* entry = FindStateTreeIdEntry(transitionIds_.View(), id);
    return entry != nullptr ? StateTreeIndex16{entry->index} : StateTreeIndex16{};
}

} // namespace rocks
