#include "AdoptSceneValues.h"

#include <Core/Move.h>
#include <Ignis/BakeExtractResult.h>

namespace rocks::bake_session {

void AdoptSceneValues(BakeExtractResult& from, BakeExtractResult& to) noexcept {
    to.status = from.status;
    to.diagnostics = Move(from.diagnostics);
    to.instanceLevels = Move(from.instanceLevels);
    to.instanceOwners = Move(from.instanceOwners);
    to.lightLevels = Move(from.lightLevels);
    to.volumeLevels = Move(from.volumeLevels);
    to.surfaceStats = from.surfaceStats;
    to.instanceFingerprints = Move(from.instanceFingerprints);
    to.lightFingerprints = Move(from.lightFingerprints);
    to.levelFingerprints = Move(from.levelFingerprints);
    to.bakeFingerprint = from.bakeFingerprint;
    to.bakedObjects = Move(from.bakedObjects);
    to.allocationObjects = Move(from.allocationObjects);
    to.allocationGroups = Move(from.allocationGroups);
    to.bakedLevels = Move(from.bakedLevels);
    to.bakedLevelInstances = Move(from.bakedLevelInstances);
    to.mainLevel = from.mainLevel;
    to.publishLevels = Move(from.publishLevels);
    to.levels = Move(from.levels);
    to.lightmapMeshes = Move(from.lightmapMeshes);
    to.hasPassingFailure = from.hasPassingFailure;
}

} // namespace rocks::bake_session
