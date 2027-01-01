#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Foliage/FoliageAllocator.h>
#include <Material/MaterialBase.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

class AssetLease;
class AssetManager;
class StaticMeshComponent;

// 식생이 그리는 메시 하나와 그 재질이다. 타입 에셋의 hard 참조를 컴포넌트가 쓰는 soft 참조로 옮긴
// 것이라, 에셋 객체를 놓은 뒤에도 쓴다.
//
// 사용 예(정적 메시 타입 하나를 보이는 도구):
//   auto look = FoliageMeshLook::Read(assets, lease);
//   ... world.With<StaticMeshComponent>(component, [&](StaticMeshComponent& value) noexcept {
//       return look.Value().ApplyTo(value);
//   }) ...
struct ROCKS_FOLIAGE_API FoliageMeshLook {
    // 로드한 FoliageTypeStaticMesh를 읽는다. 메시가 없는 타입이면 mesh가 비고, 이는 오류가 아니다.
    // 오류: 다른 타입 TypeMismatch, 끝난 lease(AssetManager::With의 오류), 할당 실패. 스레드:
    // assets의 스레드 전용이다.
    static Result<FoliageMeshLook> Read(AssetManager& assets, const AssetLease& lease) noexcept;

    // component가 이 메시를 이 재질로 그리게 한다. 오류: 컴포넌트 setter의 오류.
    Result<void> ApplyTo(StaticMeshComponent& component) const noexcept;

    SoftObjectRef<StaticMesh> mesh{FoliageAllocator()};
    // 재질 칸마다 하나다. 빈 칸은 메시의 재질을 쓴다.
    Array<SoftObjectRef<MaterialBase>> overrideMaterials{FoliageAllocator()};
};

} // namespace rocks
