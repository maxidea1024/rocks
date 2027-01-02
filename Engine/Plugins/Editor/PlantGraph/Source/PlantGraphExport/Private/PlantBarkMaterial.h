#pragma once

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Material/MaterialInstance.h>
#include <MaterialCook/MaterialInstanceParameter.h>
#include <Object/SoftObjectRef.h>
#include <PlantGraph/Surface/PlantBarkChannel.h>

// 구운 그림을 머티리얼의 텍스처 파라미터에 넣는다(Docs/Design/Foliage 20.7절 "머티리얼").
namespace rocks::plant {

// 파라미터의 이름이 그 채널의 것인지다. Custom이면 customName과 꼭 같아야 한다.
ROCKS_PLANTGRAPHEXPORT_API bool IsPlantBarkParameter(StringView parameter, PlantBarkChannel channel,
                                                     StringView customName) noexcept;

class PlantBarkMaterial {
public:
    PlantBarkMaterial(EditorPackageSet& packages, Allocator& allocator) noexcept
        : packages_(packages), parameters_(allocator) {
    }

    // material을 열고 텍스처 파라미터를 모은다. 오류: 여는 오류, 인스턴스가 아니면 TypeMismatch,
    // 부모가 없으면 NotFound, 할당 실패.
    Result<void> Open(const SoftObjectRef<MaterialInstance>& material) noexcept;

    Span<const MaterialInstanceParameter> Parameters() const noexcept {
        return parameters_.View();
    }

    // 머티리얼이 스스로 덮은 parameter의 그림이다. 덮지 않았으면 null이다.
    Result<AssetId> Shown(const MaterialInstanceParameter& parameter) noexcept;

    // parameter에 texture를 넣는다. object는 그것을 연 객체다.
    Result<void> Show(const MaterialInstanceParameter& parameter, AssetId texture,
                      ObjectHandle object) noexcept;

private:
    EditorPackageSet& packages_;
    ObjectHandle material_{};
    Array<MaterialInstanceParameter> parameters_;
};

} // namespace rocks::plant
