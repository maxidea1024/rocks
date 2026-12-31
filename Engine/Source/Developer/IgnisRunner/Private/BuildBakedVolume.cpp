#include "BuildBakedVolume.h"

#include <IgnisCore/Volume/BakedVolumeFile.h>
#include <IgnisCore/Volume/FinishBakeVolume.h>

namespace rocks::ignis {

Result<ContentHash> BuildBakedVolume(BakeVolumeField& field, const BakeScene& scene,
                                     const BakeVolumeTree& tree, const BakedVolumeKey& key,
                                     BakeWorkSplitter& splitter, Array<uint8>& bytes) noexcept {
    auto baked = FinishBakeVolume(field, HasBakeVolumeSky(scene), splitter);
    if (!baked) {
        return Result<ContentHash>::Failure(baked.Error());
    }

    BakedVolume& volume = baked.Value();
    volume.key = key;
    // 나무를 만들 때 먼저 뺀 것도 묻힌 벽돌이다.
    volume.buriedBricks += tree.buriedBricks;
    return WriteBakedVolumeFile(volume, bytes);
}

} // namespace rocks::ignis
