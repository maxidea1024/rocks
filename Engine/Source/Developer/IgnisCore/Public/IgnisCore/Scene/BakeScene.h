#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <IgnisCore/Scene/BakeAllocation.h>
#include <IgnisCore/Scene/BakeDensityVolume.h>
#include <IgnisCore/Scene/BakeImportanceVolume.h>
#include <IgnisCore/Scene/BakeInstance.h>
#include <IgnisCore/Scene/BakeInstanceSurface.h>
#include <IgnisCore/Scene/BakeLight.h>
#include <IgnisCore/Scene/BakeMaterialCombo.h>
#include <IgnisCore/Scene/BakeMaterialSurface.h>
#include <IgnisCore/Scene/BakeMesh.h>
#include <IgnisCore/Scene/BakePortal.h>
#include <IgnisCore/Scene/BakeSceneSettings.h>
#include <IgnisCore/Scene/BakeSky.h>

namespace rocks {

// 굽기 입력 장면이다(Docs/Design/Ignis 4장·14.8.3절). 추출(Ignis)이 World에서 만들고
// WriteBakeScene으로 파일에 쓰며, worker가 ReadBakeScene으로 읽는다. World·Material을 모르는 값
// 형이다(포인터 없음 — 번호로 잇는다).
//
// 정렬(결정성 — World 순회 순서와 관계없이 같은 byte):
// - meshes: (asset, lod), materialCombos: material(GuidLess)
// - instances: (key, subIndex, lod), allocations: instance 번호
// - lights·importanceVolumes·densityVolumes·portals: key(LightBakeKeyLess)
// - materialSurfaces: materialCombos와 같은 번호(길이도 같다)
// - instanceSurfaces: (instance, section). 인스턴스 공간 채널이 있는 조합을 쓰는 section마다 하나다
// 같은 정렬 키는 둘 있을 수 없다. 검사는 ValidateBakeScene이다.
//
// - shadowChannels: lights와 같은 번호(길이도 같다). AssignShadowChannels가 만든다
//
// 예:
//   BakeScene scene(allocator);
//   scene.origin = Vec3d(500.0, 0.0, 0.0);
//   (void)scene.materialCombos.TryPushBack(BakeMaterialCombo{whiteMaterial});
//
// 스레드: 값 형이다. 여러 스레드가 읽기만 하면 안전하다.
struct BakeScene {
    explicit BakeScene(Allocator& allocator) noexcept
        : meshes(allocator), instances(allocator), instanceMaterials(allocator),
          allocations(allocator), materialCombos(allocator), materialSurfaces(allocator),
          instanceSurfaces(allocator), lights(allocator), shadowChannels(allocator),
          importanceVolumes(allocator), densityVolumes(allocator), portals(allocator),
          bakedLevels(allocator) {
    }

    BakeSceneSettings settings;
    // 장면 원점(world cm)이다. 장면의 모든 위치·변환은 이 점 기준이다(4.4절 — float 정밀도).
    Vec3d origin;
    Array<BakeMesh> meshes;
    Array<BakeInstance> instances;
    Array<uint32> instanceMaterials;
    Array<BakeAllocation> allocations;
    Array<BakeMaterialCombo> materialCombos;
    Array<BakeMaterialSurface> materialSurfaces;
    Array<BakeInstanceSurface> instanceSurfaces;
    Array<BakeLight> lights;
    // 광원마다 정적 그림자 채널(0–3)이다. NoShadowMapChannel(−1)이면 채널이 없다.
    Array<int32> shadowChannels;
    Optional<BakeSky> sky;
    Array<BakeImportanceVolume> importanceVolumes;
    Array<BakeDensityVolume> densityVolumes;
    Array<BakePortal> portals;
    // 이번에 결과를 게시할 Level의 번호다(BakeInstance::level, 오름차순). 볼륨 라이트맵은 이
    // Level의 벽돌에 필요한 표본만 뽑는다.
    Array<uint32> bakedLevels;

    Allocator& GetAllocator() const noexcept {
        return meshes.GetAllocator();
    }
};

} // namespace rocks
