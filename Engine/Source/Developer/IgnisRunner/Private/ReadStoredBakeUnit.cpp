#include "ReadStoredBakeUnit.h"

#include <IgnisCore/Backend/BakeUnitData.h>

namespace rocks::ignis {

namespace ReadStoredBakeUnit_cpp {

// 읽은 파일의 해시를 견준다. 메모리가 모자란 것 말고는 모두 손상이다.
template <class File>
Result<File> CheckHash(Result<File>&& file, const ContentHash& hash) noexcept {
    if (!file) {
        return Result<File>::Failure(file.Error() == ErrorCode::OutOfMemory
                                         ? ErrorCode::OutOfMemory
                                         : ErrorCode::CorruptData);
    }

    return file.Value().hash == hash ? static_cast<Result<File>&&>(file)
                                     : Result<File>::Failure(ErrorCode::CorruptData);
}

} // namespace ReadStoredBakeUnit_cpp

ErrorCode ReadStoredUnitBytes(BakeUnitStore& store, const BakeScene& scene,
                              const BakeWorkUnit& unit, Array<uint8>& bytes,
                              Allocator& allocator) noexcept {
    BakeUnitFileHeader header;
    header.unit = unit;
    header.hemispheres =
        unit.kind == BakeWorkUnitKind::Lightmap
            ? BakeHemispheresOf(scene.instances[scene.allocations[unit.allocation].instance])
            : 1;
    const uint64 maxBytes = MaxBakeUnitFileBytes(header, static_cast<uint32>(scene.lights.Size()));
    return store.ReadUnit(unit.index, maxBytes, bytes, allocator);
}

Result<BakeUnitFile> ReadStoredLightmapUnit(BakeUnitStore& store, const BakeScene& scene,
                                            const BakeWorkUnit& unit, const ContentHash& hash,
                                            Allocator& allocator) noexcept {
    Array<uint8> bytes(allocator);
    if (const ErrorCode error = ReadStoredUnitBytes(store, scene, unit, bytes, allocator);
        error != ErrorCode::None) {
        return Result<BakeUnitFile>::Failure(error);
    }

    return ReadStoredBakeUnit_cpp::CheckHash(ReadBakeUnitFile(bytes.View(), allocator), hash);
}

Result<BakeVolumeUnitFile> ReadStoredVolumeUnit(BakeUnitStore& store, const BakeScene& scene,
                                                const BakeWorkUnit& unit, const ContentHash& hash,
                                                Allocator& allocator) noexcept {
    Array<uint8> bytes(allocator);
    if (const ErrorCode error = ReadStoredUnitBytes(store, scene, unit, bytes, allocator);
        error != ErrorCode::None) {
        return Result<BakeVolumeUnitFile>::Failure(error);
    }

    return ReadStoredBakeUnit_cpp::CheckHash(ReadBakeVolumeUnitFile(bytes.View(), allocator), hash);
}

} // namespace rocks::ignis
