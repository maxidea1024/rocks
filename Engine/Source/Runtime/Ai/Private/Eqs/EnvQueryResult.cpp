#include <Ai/Eqs/EnvQueryResult.h>
#include <Ai/Eqs/Items/EnvQueryItemTypeActorBase.h>
#include <Ai/Eqs/Items/EnvQueryItemTypeVectorBase.h>
#include <Platform/Fatal.h>

// 질의 결과 읽기다(UE FEnvQueryResult — Docs/Design/AiRuntime 11.2절).
namespace rocks {

float EnvQueryResult::ItemScore(usize index) const noexcept {
    return index < items.Size() ? items[index].score : 0.0f;
}

ObjectHandle EnvQueryResult::ItemAsActor(usize index) const noexcept {
    if (index >= items.Size() || itemType == nullptr ||
        !itemType->IsChildOf(EnvQueryItemTypeActorBase::Get())) {
        return ObjectHandle();
    }

    const auto& actors = static_cast<const EnvQueryItemTypeActorBase&>(*itemType);
    return actors.ItemActor(ItemRawMemory(index));
}

Vec3d EnvQueryResult::ItemAsLocation(World& world, usize index) const noexcept {
    if (index >= items.Size() || itemType == nullptr ||
        !itemType->IsChildOf(EnvQueryItemTypeVectorBase::Get())) {
        return Vec3d();
    }

    const auto& vectors = static_cast<const EnvQueryItemTypeVectorBase&>(*itemType);
    return vectors.ItemLocation(world, ItemRawMemory(index));
}

Result<void> EnvQueryResult::AllAsActors(Array<ObjectHandle>& out) const noexcept {
    if (itemType == nullptr || !itemType->IsChildOf(EnvQueryItemTypeActorBase::Get()) ||
        items.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto reserved = out.TryReserve(out.Size() + items.Size()); !reserved) {
        return reserved;
    }

    const auto& actors = static_cast<const EnvQueryItemTypeActorBase&>(*itemType);
    for (const EnvQueryItem& item : items) {
        if (auto pushed = out.TryPushBack(actors.ItemActor(rawData.Data() + item.dataOffset));
            !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> EnvQueryResult::AllAsLocations(World& world, Array<Vec3d>& out) const noexcept {
    if (itemType == nullptr || !itemType->IsChildOf(EnvQueryItemTypeVectorBase::Get()) ||
        items.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto reserved = out.TryReserve(out.Size() + items.Size()); !reserved) {
        return reserved;
    }

    const auto& vectors = static_cast<const EnvQueryItemTypeVectorBase&>(*itemType);
    for (const EnvQueryItem& item : items) {
        if (auto pushed =
                out.TryPushBack(vectors.ItemLocation(world, rawData.Data() + item.dataOffset));
            !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

const uint8* EnvQueryResult::ItemRawMemory(usize index) const noexcept {
    if (index >= items.Size()) {
        platform::Fatal("EnvQueryResult::ItemRawMemory index is out of range");
    }

    return rawData.Data() + items[index].dataOffset;
}

} // namespace rocks
