#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantParameterHash.h"

#include <ContentHashing/ContentHasher.h>

namespace rocks::plant {

namespace {

template <class T>
void HashParameterValue(ContentHasher& hasher, const T& value) noexcept {
    hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(&value), sizeof(T)));
}

void HashParameterText(ContentHasher& hasher, StringView text) noexcept {
    HashParameterValue(hasher, static_cast<uint64>(text.ByteCount()));
    hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
}

} // namespace

ContentHash HashPlantParameterRows(Span<const PlantGraphParameter> parameters) noexcept {
    ContentHasher hasher;
    for (const PlantGraphParameter& parameter : parameters) {
        HashParameterValue(hasher, parameter.id);
        HashParameterText(hasher, parameter.name.View());
        HashParameterText(hasher, parameter.group.View());
        HashParameterValue(hasher, parameter.type);
        HashParameterValue(hasher, parameter.minimum);
        HashParameterValue(hasher, parameter.maximum);
        HashParameterValue(hasher, static_cast<uint64>(parameter.targets.Size()));
        for (const PlantParameterTarget& target : parameter.targets) {
            HashParameterValue(hasher, target.node);
            HashParameterValue(hasher, static_cast<uint64>(target.path.Size()));
            for (const PropertyBindingSegment& segment : target.path) {
                HashParameterValue(hasher, segment.field);
            }

            HashParameterValue(hasher, static_cast<uint32>(target.isRemapped ? 1 : 0));
        }
    }

    return hasher.Finish();
}

ContentHash HashPlantParameterNumbers(Span<const PlantGraphParameter> parameters) noexcept {
    ContentHasher hasher;
    for (const PlantGraphParameter& parameter : parameters) {
        HashParameterValue(hasher, parameter.number);
        HashParameterValue(hasher, parameter.object.asset);
        HashParameterText(hasher, parameter.object.objectPath.View());
        for (const PlantParameterTarget& target : parameter.targets) {
            HashParameterValue(hasher, target.atMinimum);
            HashParameterValue(hasher, target.atMaximum);
        }
    }

    return hasher.Finish();
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
