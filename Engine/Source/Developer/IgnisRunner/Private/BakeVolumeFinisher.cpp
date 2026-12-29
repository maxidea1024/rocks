#include "BakeVolumeFinisher.h"

#include <IgnisCore/Backend/BakeResultFile.h>
#include <IgnisCore/Backend/BakeUnitFile.h>
#include <IgnisCore/Backend/BakeVolumeUnitFile.h>
#include <IgnisCore/Lightmap/BakePostProcessVersion.h>
#include <IgnisCore/Volume/BakedVolumeFile.h>
#include <IgnisCore/Volume/FinishBakeVolume.h>

namespace rocks::ignis {

namespace BakeVolumeFinisher_cpp {

// 진행률에서 표본점 하나를 읽는 일과 후처리하는 일이다. 누적보다 훨씬 가볍다.
constexpr uint64 ReadWorkPerPoint = 32;
constexpr uint64 FinishWorkPerPoint = 32;

uint64 PointsOf(usize brickCount) noexcept {
    return uint64{brickCount} * BakeVolumeBrickPoints;
}

} // namespace BakeVolumeFinisher_cpp

BakeVolumeFinisher::BakeVolumeFinisher(const Input& input, BakeWorkSplitter& pool,
                                       Allocator& allocator) noexcept
    : input_(input), pool_(pool), allocator_(allocator),
      firstUnit_(static_cast<uint32>(input.units.Size())) {
    while (firstUnit_ > 0 && input_.units[firstUnit_ - 1].kind == BakeWorkUnitKind::VolumeBricks) {
        --firstUnit_;
    }
}

uint64 BakeVolumeFinisher::WorkOf(usize brickCount) noexcept {
    using namespace BakeVolumeFinisher_cpp;
    return PointsOf(brickCount) * (ReadWorkPerPoint + FinishWorkPerPoint);
}

ErrorCode BakeVolumeFinisher::Finish() noexcept {
    BakedVolumeKey key;
    if (const ErrorCode error = MakeKey(key); error != ErrorCode::None) {
        return error;
    }

    const auto brickCount = static_cast<uint32>(input_.bricks.Size());
    if (const ErrorCode error = input_.store.LoadVolume(key, brickCount, volume_, allocator_);
        error != ErrorCode::None) {
        return error;
    }

    if (volume_.HasValue()) {
        pool_.AddProgress(WorkOf(brickCount));
        return ErrorCode::None;
    }

    BakeVolumeField field(allocator_);
    if (const ErrorCode error = field.Prepare(input_.tree, input_.bricks);
        error != ErrorCode::None) {
        return error;
    }

    const ErrorCode error = ReadUnits(field);
    return error == ErrorCode::None ? Write(key, field) : error;
}

ErrorCode BakeVolumeFinisher::MakeKey(BakedVolumeKey& out) const noexcept {
    Array<ContentHash> hashes(allocator_);
    for (usize unit = firstUnit_; unit < input_.units.Size(); ++unit) {
        if (!hashes.TryPushBack(input_.stored[unit].hash)) {
            return ErrorCode::OutOfMemory;
        }
    }

    out.sceneRevision = input_.sceneRevision;
    out.postProcessVersion = BakePostProcessVersion;
    out.units = HashBakeUnits(hashes.View());
    return ErrorCode::None;
}

ErrorCode BakeVolumeFinisher::ReadUnits(BakeVolumeField& field) noexcept {
    return pool_.ForEach(input_.units.Size() - firstUnit_, [&](usize index) noexcept {
        return ReadUnit(firstUnit_ + static_cast<uint32>(index), field);
    });
}

ErrorCode BakeVolumeFinisher::ReadUnit(uint32 unit, BakeVolumeField& field) noexcept {
    BakeUnitFileHeader header;
    header.unit = input_.units[unit];
    const uint64 maxBytes =
        MaxBakeUnitFileBytes(header, static_cast<uint32>(input_.scene.lights.Size()));
    Array<uint8> bytes(allocator_);
    if (const ErrorCode error = input_.store.ReadUnit(unit, maxBytes, bytes, allocator_);
        error != ErrorCode::None) {
        return error;
    }

    auto file = ReadBakeVolumeUnitFile(bytes.View(), allocator_);
    if (!file) {
        return file.Error() == ErrorCode::OutOfMemory ? ErrorCode::OutOfMemory
                                                      : ErrorCode::CorruptData;
    }

    // 해시가 헤더까지 덮으므로 다른 단위나 다른 조건의 파일이 아니다.
    if (file.Value().hash != input_.stored[unit].hash) {
        return ErrorCode::CorruptData;
    }

    const Span<const BakeVolumeAccumulator> points = file.Value().data.points.View();
    field.SetPoints(header.unit.firstBrick, points);
    pool_.AddProgress(points.Size() * BakeVolumeFinisher_cpp::ReadWorkPerPoint);
    return ErrorCode::None;
}

ErrorCode BakeVolumeFinisher::Write(const BakedVolumeKey& key, BakeVolumeField& field) noexcept {
    using namespace BakeVolumeFinisher_cpp;
    auto baked = FinishBakeVolume(field, HasBakeVolumeSky(input_.scene), pool_);
    if (!baked) {
        return baked.Error();
    }

    BakedVolume& volume = baked.Value();
    volume.key = key;
    // 나무를 만들 때 먼저 뺀 것도 묻힌 벽돌이다.
    volume.buriedBricks += input_.tree.buriedBricks;
    Array<uint8> bytes(allocator_);
    auto hash = WriteBakedVolumeFile(volume, bytes);
    if (!hash) {
        return hash.Error();
    }

    if (const ErrorCode error = input_.store.WriteVolume(bytes.View(), allocator_);
        error != ErrorCode::None) {
        hasWriteFailed_ = true;
        return error;
    }

    volume_ = hash.Value();
    pool_.AddProgress(PointsOf(input_.bricks.Size()) * FinishWorkPerPoint);
    return ErrorCode::None;
}

} // namespace rocks::ignis
