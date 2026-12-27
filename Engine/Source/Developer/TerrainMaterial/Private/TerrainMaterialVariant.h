#pragma once

#include <AssetDatabase/DerivedAssetBuildContext.h>
#include <AssetDatabase/DerivedAssetDescription.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <MaterialSchema/MaterialTraitOverrides.h>
#include <Object/AssetId.h>
#include <Object/ObjectRegistry.h>

// 지형 머티리얼의 정적 변형 instance를 만드는 파생 에셋 생성기들이 함께 쓴다(Docs/Design/Terrain
// 14.5절).
namespace rocks {

// 원본 source를 부모로 하는 instance의 색인 항목을 채운다. hasLayers면 layer weight 목록이 비지
// 않는다. 오류: 할당 실패.
Result<void> DescribeTerrainVariant(const AssetId& source, bool hasLayers,
                                    DerivedAssetDescription& out) noexcept;

// 원본이 MaterialBase인지 보고 만들 instance의 부모로 넣는다. 오류: 원본이 MaterialBase가 아니면
// TypeMismatch, 참조를 넣는 오류.
Result<void> LinkTerrainVariant(const DerivedAssetBuildContext& context) noexcept;

// layer의 weight 자리를 더한다. 오류: 할당 실패.
Result<void> AddTerrainVariantLayer(NamePool& names, StringView layer, uint32 weightmapIndex,
                                    MaterialInstance& instance) noexcept;

// 정점 입력을 used 하나만 컴파일하게 한다. 원본의 다른 정점 입력이 남으면 변형마다 쓰지 않는
// 셰이더를 컴파일한다. 오류: 할당 실패.
Result<void> UseOnlyVertexInput(NamePool& names, StringView used,
                                material::MaterialTraitOverrides& traits) noexcept;

// 그래프에 노드가 없는 정적 스위치 name을 켠다(material::IsGeneratedStaticSwitch). 오류: 할당 실패.
Result<void> EnableGeneratedSwitch(StringView name, MaterialInstance& instance) noexcept;

// 다 채운 instance의 에셋 참조를 모은다. 오류: 빈 weightmap 엔진 텍스처를 열지 못하면
// NotFound(layer가 있을 때), 참조 모으기 오류.
Result<void> SyncTerrainVariant(const DerivedAssetBuildContext& context) noexcept;

// 만들 instance를 fill(NamePool&, MaterialInstance&)로 채운다. 오류: 이름 pool이 없으면
// InvalidArgument, 객체를 빌리는 오류, fill의 오류.
template <class Fill>
Result<void> FillTerrainVariant(const DerivedAssetBuildContext& context,
                                const Fill& fill) noexcept {
    ObjectRegistry& registry = context.packages.Registry();
    NamePool* names = registry.Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto borrow = registry.Resolve<MaterialInstance>(context.packages.Access(), context.asset);
    auto pointer =
        borrow ? borrow.Value().Get() : Result<MaterialInstance*>::Failure(borrow.Error());
    return pointer ? fill(*names, *pointer.Value()) : Result<void>::Failure(pointer.Error());
}

} // namespace rocks
