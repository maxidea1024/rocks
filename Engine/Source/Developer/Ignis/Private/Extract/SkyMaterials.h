#pragma once

#include "../Material/BakeContextTable.h"
#include "../Material/BakeSkyProgram.h"
#include "../Material/BakeSupplyInstance.h"
#include "../Material/BakeSupplyMesh.h"
#include "ExtractSurfaceTextures.h"
#include "SkyMaterialFailure.h"

#include <Core/Containers/Array.h>
#include <Core/Result.h>

namespace rocks {

struct BakeScene;

} // namespace rocks

namespace rocks::bake_material {

class BakeSkyAtmosphere;
struct BakeSkyCamera;

} // namespace rocks::bake_material

namespace rocks::bake_extract {

struct ExtractState;

// 하늘에 찍는 sky 재질(ExtractState::skyMaterials)의 평가 준비다(Docs/Design/Ignis 14.14.6절).
// 텍스처와 인스턴스의 기하를 한 번 만들어 두면, 줄 작업마다 SkyMaterialRow를 하나 만들어 평가한다.
//
// 예:
//   SkyMaterials materials(state);
//   if (auto prepared = materials.Prepare(scene, resolution); !prepared) { return prepared; }
//   if (HasError(state)) { return Result<void>::Success(); }   // 진단을 이미 냈다
//   materials.SetView(camera, atmosphere);                     // cube 면마다
//   SkyMaterialRow row(materials);
//
// 스레드: Prepare·SetView·Report는 게임 스레드에서, 나머지는 그 사이에 여러 스레드에서 부른다.
class SkyMaterials {
public:
    explicit SkyMaterials(ExtractState& state) noexcept;

    // 상수 블록은 이미 평가했어야 한다. scene은 추출한 장면이고 resolution은 cube 한 변이다. 쓸 수
    // 없는 텍스처는 Error 진단이고 성공을 돌려준다. 오류: 할당 실패.
    Result<void> Prepare(const BakeScene& scene, uint32 resolution) noexcept;

    // 둘은 다음 SetView까지 살아 있어야 한다.
    void SetView(const bake_material::BakeSkyCamera& camera,
                 const bake_material::BakeSkyAtmosphere& atmosphere) noexcept {
        camera_ = &camera;
        atmosphere_ = &atmosphere;
    }

    bool IsEmpty() const noexcept {
        return programs_.IsEmpty();
    }

    // 평가 실패를 계약 위반(IGN033)으로 낸다.
    Result<void> Report(const SkyMaterialFailure& failure) noexcept;

private:
    friend class SkyMaterialRow;

    // 인스턴스 하나의 기하와 값이다.
    struct Instance {
        bake_material::BakeSupplyMesh mesh;
        bake_material::BakeSupplyInstance values;
    };

    Result<void> PrepareTextures() noexcept;
    Result<void> PreparePrograms(uint32 resolution) noexcept;
    Result<void> PrepareInstances(const BakeScene& scene) noexcept;

    ExtractState& state_;
    bake_material::BakeContextTable table_;
    SurfaceTextures textures_;
    // ExtractState::skyMaterials와 같은 번호다. slots_는 재질들의 텍스처 slot을 이어 붙인 것이다.
    Array<bake_material::BakeSkyProgram> programs_;
    Array<const bake_texture::BakeTexture*> slots_;
    // 장면 인스턴스 번호마다의 instances_ 번호다. 하늘에 찍는 것만 있다.
    Array<uint32> instanceIndex_;
    Array<Instance> instances_;
    const bake_material::BakeSkyCamera* camera_ = nullptr;
    const bake_material::BakeSkyAtmosphere* atmosphere_ = nullptr;
};

} // namespace rocks::bake_extract
