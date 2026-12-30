#include "PlumeScriptTranslator.h"

#include <Core/Move.h>
#include <Plume/PlumeTypeRegistry.h>

// 단계 스크립트 번역기의 보간 생성 link 자리 값이다(Docs/Design/Plume/08-Simulation/
// 08.18-Pu5dSpawnDetails.ko.md 8.18.3절 — UE DefineInterpolatedParametersFunction의 Interpolation.*
// 변수와 HackSpawnInterp).
namespace rocks::plume_compiler_detail {

namespace {

// link 자리 하나의 이름·타입이다(PlumeLinkSlot 값 차례).
struct LinkSlotInfo {
    StringView name;
    PlumeTypeId type;
};

const LinkSlotInfo& LinkSlotInfoOf(PlumeLinkSlot kind) noexcept {
    static const LinkSlotInfo table[] = {
        {"Interpolation.SpawnInterp", PlumeTypes::Float},
        {"Interpolation.InterpSpawn_Index", PlumeTypes::Int},
        {"Interpolation.InterpSpawn_SpawnTime", PlumeTypes::Float},
        {"Interpolation.InterpSpawn_UpdateTime", PlumeTypes::Float},
        {"Interpolation.InterpSpawn_InvSpawnTime", PlumeTypes::Float},
        {"Interpolation.InterpSpawn_InvUpdateTime", PlumeTypes::Float},
        {"Interpolation.Emitter_SpawnInterval", PlumeTypes::Float},
        {"Interpolation.Emitter_InterpSpawnStartDt", PlumeTypes::Float},
        {"Interpolation.Emitter_SpawnGroup", PlumeTypes::Int},
        {"DataInstance.Alive", PlumeTypes::Bool},
    };
    static_assert(sizeof(table) / sizeof(table[0]) ==
                  static_cast<usize>(PlumeLinkSlot::SpawnAlive) + 1);
    return table[static_cast<usize>(kind)];
}

} // namespace

bool PlumeScriptTranslator::LinkSlotNamed(StringView text, PlumeLinkSlot& kind) const noexcept {
    // 생성 쪽 맵 읽기만 자리다(UE는 생성 맵 PrevMap에만 Interpolation.*를 둔다). 이름 비교는 UE
    // FName처럼 대소문자 무시다.
    if (request_.spawnLink != PlumeSpawnLink::Spawn) {
        return false;
    }

    for (uint8 index = 0; index < static_cast<uint8>(PlumeLinkSlot::SpawnAlive); ++index) {
        const PlumeLinkSlot candidate = static_cast<PlumeLinkSlot>(index);
        if (EqualsIgnoringAsciiCase(LinkSlotInfoOf(candidate).name, text)) {
            kind = candidate;
            return true;
        }
    }

    return false;
}

uint32 PlumeScriptTranslator::LinkSlotRead(PlumeLinkSlot kind, PlumeTypeId type, Guid node,
                                           Name pin) noexcept {
    if (LinkSlotInfoOf(kind).type != type) {
        Report(PlumeCompileMessageCode::TypeMismatch, node, pin, LinkSlotInfoOf(kind).name);
        return ErrorValue();
    }

    return LinkSlotValue(kind);
}

uint32 PlumeScriptTranslator::LinkSlotValue(PlumeLinkSlot kind) noexcept {
    for (const PlumeLinkSlotEntry& entry : linkSlots_) {
        if (entry.kind == kind) {
            return uniformValues_[entry.uniform];
        }
    }

    const LinkSlotInfo& info = LinkSlotInfoOf(kind);
    Array<PlumeIrType> types(allocator_);
    if (!ComponentTypes(info.type, types) || types.Size() != 1) {
        outOfMemory_ = outOfMemory_ || types.IsEmpty();
        return ErrorValue();
    }

    PlumeCompiledUniform uniform(allocator_);
    uniform.type = info.type;
    uniform.slotCount = 1;
    uniform.firstSlot = builder_.AddUniform(types[0]);
    const PlumeIrValue component = builder_.Uniform(uniform.firstSlot);
    const uint32 value = MakeValue(info.type, Span<const PlumeIrValue>(&component, 1));
    const PlumeLinkSlotEntry entry{static_cast<uint32>(uniforms_.Size()), kind};
    if (!uniform.name.TryAppend(info.name) || !uniforms_.TryPushBack(Move(uniform)) ||
        !uniformValues_.TryPushBack(value) || !linkSlots_.TryPushBack(entry)) {
        outOfMemory_ = true;
        return ErrorValue();
    }

    return value;
}

} // namespace rocks::plume_compiler_detail
