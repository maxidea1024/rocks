#pragma once

#include <Base/Types.h>
#include <Core/Hash/ContentHash.h>
#include <IgnisCore/Backend/BakeBackendKind.h>
#include <IgnisCore/Backend/BakeUnitFileField.h>
#include <IgnisCore/Backend/BakeWorkUnit.h>

namespace rocks::ignis {

// 단위 파일이 어떤 조건에서 나온 값인지다. 모두 같을 때만 이어 쓴다. 굽기 설정은 sceneRevision이
// 덮는다.
struct BakeUnitFileHeader {
    // expected와 처음으로 다른 항목이다. 모두 같으면 None이다.
    constexpr BakeUnitFileField FindMismatch(const BakeUnitFileHeader& expected) const noexcept {
        if (sceneRevision != expected.sceneRevision) {
            return BakeUnitFileField::SceneRevision;
        }

        if (backend != expected.backend) {
            return BakeUnitFileField::Backend;
        }

        if (backendVersion != expected.backendVersion) {
            return BakeUnitFileField::BackendVersion;
        }

        // 나무가 다르면 단위의 벽돌 수도 다를 수 있으므로 단위보다 먼저 본다.
        if (volumeTree != expected.volumeTree && unit.kind == expected.unit.kind) {
            return BakeUnitFileField::VolumeTree;
        }

        if (unit != expected.unit || hemispheres != expected.hemispheres) {
            return BakeUnitFileField::Unit;
        }

        return targetSamples != expected.targetSamples ? BakeUnitFileField::TargetSamples
                                                       : BakeUnitFileField::None;
    }

    ContentHash sceneRevision;
    BakeBackendKind backend = BakeBackendKind::Cpu;
    uint32 backendVersion = 0;
    BakeWorkUnit unit;
    uint32 hemispheres = 1;
    uint32 targetSamples = 0;
    // 볼륨 단위의 나무(HashBakeVolumeTree)다. 다른 단위는 0이다.
    ContentHash volumeTree;
};

} // namespace rocks::ignis
