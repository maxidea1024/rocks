#pragma once

#include <AssetDatabase/DerivedAssetBuildContext.h>
#include <AssetDatabase/DerivedAssetDescription.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <MaterialSchema/MaterialTraitOverrides.h>
#include <Object/AssetId.h>
#include <Object/ObjectRegistry.h>

// 원본 머티리얼을 부모로 하는 static 변형 MaterialInstance를 만드는 파생 에셋 생성기의 공용
// 부분이다(Docs/Design/AssetSystem 24장 — 지형 조합 머티리얼(Docs/Design/Terrain 14.5절)과 Plume
// static bool 머티리얼(Docs/Design/Plume/10-Renderers/10.19-Pu6dMaterialContract.ko.md 10.19.5절)이
// 함께 쓴다). 생성기는 Describe에서 DescribeMaterialDerivedInstance를, Build에서
// LinkMaterialDerivedInstance → FillMaterialDerivedInstance(덮어쓰기·UseOnlyVertexInput) →
// SyncMaterialDerivedInstance를 차례로 부른다.
//
// 사용 예(생성기 Build):
//   if (auto linked = LinkMaterialDerivedInstance(context); !linked) { return linked; }
//   auto filled = FillMaterialDerivedInstance(context, [&](NamePool& names, MaterialInstance& mi) {
//       return UseOnlyVertexInput(names, material::PlumeSpriteVertexInputName, mi.traitOverrides);
//   });
//   if (!filled) { return filled; }
//   return SyncMaterialDerivedInstance(context);
//
// 스레드: 파생 에셋 생성기와 같다(집합의 소유 스레드).
namespace rocks {

// 원본 source를 부모로 하는 instance의 색인 항목을 채운다: 대표 타입 MaterialInstance, 부모 Hard·
// Build 의존(MaterialInstance 저장 hook과 같다), 태그 MaterialParentTagKey(원본 id)와
// MaterialStaticVariantTagKey(늘 static 변형 — 정점 입력을 바꾸므로). 오류: 할당 실패.
ROCKS_MATERIALCOOK_API Result<void>
DescribeMaterialDerivedInstance(const AssetId& source, DerivedAssetDescription& out) noexcept;

// 원본이 MaterialBase인지 보고 만들 instance의 부모로 넣는다. 오류: 원본이 MaterialBase가 아니면
// TypeMismatch, 타입 조회·참조를 넣는 오류.
ROCKS_MATERIALCOOK_API Result<void>
LinkMaterialDerivedInstance(const DerivedAssetBuildContext& context) noexcept;

// 정점 입력을 used 하나만 컴파일하게 한다(더하기 used, 엔진이 아는 다른 정점 입력은 모두 빼기).
// 원본의 다른 정점 입력이 남으면 변형마다 쓰지 않는 셰이더를 컴파일한다. 오류: 할당 실패.
ROCKS_MATERIALCOOK_API Result<void>
UseOnlyVertexInput(NamePool& names, StringView used,
                   material::MaterialTraitOverrides& traits) noexcept;

// 다 채운 instance의 에셋 참조를 모은다(SyncMaterialInstanceReferences — 덮어쓴 값이 가리키는
// 에셋을 의존으로). 오류: 노드 라이브러리 없음, 참조 모으기 오류.
ROCKS_MATERIALCOOK_API Result<void>
SyncMaterialDerivedInstance(const DerivedAssetBuildContext& context) noexcept;

// 만들 instance를 fill(NamePool&, MaterialInstance&)로 채운다. 오류: 이름 pool이 없으면
// InvalidArgument, 객체를 빌리는 오류, fill의 오류.
template <class Fill>
Result<void> FillMaterialDerivedInstance(const DerivedAssetBuildContext& context,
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
