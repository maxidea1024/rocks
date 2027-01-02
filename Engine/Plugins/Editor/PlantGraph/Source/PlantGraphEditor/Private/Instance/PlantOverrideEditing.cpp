#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantOverrideEditing.h"

#include "../Parameters/PlantParameterHash.h"
#include "PlantInstanceValue.h"

#include <ContentHashing/ContentHasher.h>
#include <Core/Move.h>

namespace rocks::plant {

namespace {

template <class T>
void AddToHash(ContentHasher& hasher, const T& value) noexcept {
    hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(&value), sizeof(T)));
}

void AddToHash(ContentHasher& hasher, StringView text) noexcept {
    AddToHash(hasher, static_cast<uint64>(text.ByteCount()));
    hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
}

} // namespace

PlantOverrideEditing::~PlantOverrideEditing() noexcept = default;

Result<bool> PutPlantOverride(Array<PlantParameterOverride>& overrides,
                              const PlantParameterOverride& value) noexcept {
    for (PlantParameterOverride& kept : overrides) {
        if (kept.id != value.id) {
            continue;
        }

        if (kept.type == value.type && kept.number == value.number &&
            kept.object.asset == value.object.asset) {
            return Result<bool>::Success(false);
        }

        if (auto copied = kept.object.TryAssign(value.object); !copied) {
            return Result<bool>::Failure(copied.Error());
        }

        kept.type = value.type;
        kept.number = value.number;
        return Result<bool>::Success(true);
    }

    PlantParameterOverride added(overrides.GetAllocator());
    added.id = value.id;
    added.type = value.type;
    added.number = value.number;
    auto pushed = added.object.TryAssign(value.object);
    pushed = pushed ? overrides.TryPushBack(Move(added)) : Move(pushed);
    return pushed ? Result<bool>::Success(true) : Result<bool>::Failure(pushed.Error());
}

Result<bool> RemovePlantOverride(Array<PlantParameterOverride>& overrides,
                                 const Guid& id) noexcept {
    for (usize at = 0; at < overrides.Size(); ++at) {
        if (overrides[at].id == id) {
            auto removed = overrides.TryRemoveAt(at);
            return removed ? Result<bool>::Success(true) : Result<bool>::Failure(removed.Error());
        }
    }

    return Result<bool>::Success(false);
}

ContentHash HashPlantOverrideRows(AssetId graph, const PlantOverrideValues& values) noexcept {
    ContentHasher hasher;
    AddToHash(hasher, graph);
    AddToHash(hasher, static_cast<uint32>(values.isOpened ? 1 : 0));
    if (values.isOpened) {
        AddToHash(hasher, HashPlantParameterRows(values.parameters));
        for (const PlantGraphParameter& parameter : values.parameters) {
            AddToHash(hasher, parameter.tooltip.View());
            // 줄의 경고다.
            AddToHash(hasher, ReadPlantInstanceValue(parameter, values.overrides).issue);
        }
    }

    // 그래프에 없는 값만 따로 줄이 있다. 있는 값을 처음 적을 때 줄을 다시 지으면 입력 칸의 초점을
    // 잃는다.
    for (const PlantParameterOverride& value : values.overrides) {
        bool isUsed = false;
        for (const PlantGraphParameter& parameter : values.parameters) {
            isUsed = isUsed || parameter.id == value.id;
        }

        if (!isUsed) {
            AddToHash(hasher, value.id);
        }
    }

    return hasher.Finish();
}

ContentHash HashPlantOverrideValues(Span<const PlantParameterOverride> overrides) noexcept {
    ContentHasher hasher;
    for (const PlantParameterOverride& value : overrides) {
        AddToHash(hasher, value.id);
        AddToHash(hasher, value.type);
        AddToHash(hasher, value.number);
        AddToHash(hasher, value.object.asset);
        AddToHash(hasher, value.object.objectPath.View());
    }

    return hasher.Finish();
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
