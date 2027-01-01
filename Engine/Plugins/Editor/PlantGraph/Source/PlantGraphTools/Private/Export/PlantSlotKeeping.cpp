// 다시 내보낼 때 사람이 바꾼 머티리얼을 지킨다(Docs/Design/Foliage 19.5절).
#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <PlantGraphTools/Export/PlantSlotKeeping.h>

namespace rocks::plant {

namespace {

// 옛 슬롯과 새 슬롯을 잇는 규칙이다. 앞의 것부터 쓴다.
enum class SlotMatch : uint8 {
    NameAndMaterial,
    Material,
    Name
};

const PlantExportedSlot* FindRecorded(const PlantExportRecord* record, StringView name) noexcept {
    if (record != nullptr) {
        for (const PlantExportedSlot& slot : record->slots) {
            if (EqualsIgnoringAsciiCase(slot.name.View(), name)) {
                return &slot;
            }
        }
    }

    return nullptr;
}

bool IsSameSlot(SlotMatch match, const PlantExportSlot& slot, StringView oldName,
                const AssetId& oldMaterial) noexcept {
    const bool isSameName = EqualsIgnoringAsciiCase(slot.name.View(), oldName);
    const bool isSameMaterial = slot.material.asset == oldMaterial;
    switch (match) {
    case SlotMatch::NameAndMaterial:
        return isSameName && isSameMaterial;
    case SlotMatch::Material:
        return isSameMaterial;
    case SlotMatch::Name:
        return isSameName;
    }

    return false;
}

// 짝이 없는 빈 슬롯이 옛것과 새것에 하나씩인지다. 여럿이면 머티리얼로는 가릴 수 없다.
bool HasOneEmptyPair(Span<const PlantExportSlot> slots, Span<const bool> isMatched,
                     Span<const PlantMeshSlot> before, Span<const bool> isTaken,
                     const PlantExportRecord* record) noexcept {
    usize emptySlots = 0;
    for (usize index = 0; index < slots.Size(); ++index) {
        emptySlots += !isMatched[index] && slots[index].material.asset.IsNull() ? 1 : 0;
    }

    usize emptyBefore = 0;
    for (usize old = 0; old < before.Size(); ++old) {
        const PlantExportedSlot* const recorded =
            isTaken[old] ? nullptr : FindRecorded(record, before[old].name);
        emptyBefore += recorded != nullptr && recorded->material.asset.IsNull() ? 1 : 0;
    }

    return emptySlots == 1 && emptyBefore == 1;
}

} // namespace

Result<void> KeepPlantSlotMaterials(Span<const PlantExportSlot> slots,
                                    Span<const PlantMeshSlot> before,
                                    const PlantExportRecord* record,
                                    Array<AssetId>& materials) noexcept {
    Array<AssetId> chosen(materials.GetAllocator());
    Array<bool> isMatched(materials.GetAllocator());
    Array<bool> isTaken(materials.GetAllocator());
    for (const PlantExportSlot& slot : slots) {
        if (auto added = chosen.TryPushBack(slot.material.asset); !added) {
            return added;
        }
    }

    if (auto sized = isMatched.TryResize(slots.Size()); !sized) {
        return sized;
    }

    if (auto sized = isTaken.TryResize(before.Size()); !sized) {
        return sized;
    }

    // 바꾸지 않은 옛 슬롯도 짝을 짓는다. 그래야 그 자리를 이은 새 슬롯이 남이 바꾼 것을 받지
    // 않는다.
    for (const SlotMatch match :
         {SlotMatch::NameAndMaterial, SlotMatch::Material, SlotMatch::Name}) {
        const bool canMatchEmpty =
            match != SlotMatch::Material ||
            HasOneEmptyPair(slots, isMatched.View(), before, isTaken.View(), record);
        for (usize old = 0; old < before.Size(); ++old) {
            const PlantExportedSlot* const recorded = FindRecorded(record, before[old].name);
            // 기록이 있는데 거기 없는 슬롯은 사람이 더한 LOD의 것이다.
            const bool isOurs = record == nullptr ? match == SlotMatch::Name : recorded != nullptr;
            if (isTaken[old] || !isOurs) {
                continue;
            }

            const AssetId exported = recorded != nullptr ? recorded->material.asset : AssetId{};
            if (exported.IsNull() && !canMatchEmpty) {
                continue;
            }

            for (usize index = 0; index < slots.Size(); ++index) {
                if (isMatched[index] ||
                    !IsSameSlot(match, slots[index], before[old].name, exported)) {
                    continue;
                }

                isMatched[index] = true;
                isTaken[old] = true;
                if (recorded == nullptr || !(before[old].material == exported)) {
                    chosen[index] = before[old].material;
                }

                break;
            }
        }
    }

    materials = Move(chosen);
    return Result<void>::Success();
}

} // namespace rocks::plant
