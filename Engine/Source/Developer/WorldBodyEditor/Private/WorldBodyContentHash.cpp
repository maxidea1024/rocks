#include <WorldBodyEditor/WorldBodyContentHash.h>

namespace rocks {

void WriteWorldBodyContent(NuggetKeyWriter& writer, Span<const uint8> bytes,
                           Span<const WorldBodyType> types,
                           Span<const WorldBodySubobject> subobjects) noexcept {
    writer.WriteBytes(bytes);
    writer.WriteList(types.Size());
    for (const WorldBodyType& row : types) {
        writer.WriteGuid(row.type);
        writer.WriteU32(row.schemaVersion);
        writer.WriteDigest(row.classDefaults);
    }

    writer.WriteList(subobjects.Size());
    for (const WorldBodySubobject& row : subobjects) {
        writer.WriteGuid(row.owner);
        writer.WriteGuid(row.subobject);
        writer.WriteDigest(row.defaults);
    }
}

} // namespace rocks
