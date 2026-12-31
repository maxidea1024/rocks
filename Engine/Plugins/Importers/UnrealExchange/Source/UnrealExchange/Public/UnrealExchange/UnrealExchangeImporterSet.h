#pragma once

#include <UnrealExchange/UnrealAnimMontageImporter.h>
#include <UnrealExchange/UnrealAnimSequenceImporter.h>
#include <UnrealExchange/UnrealBlendSpaceImporter.h>
#include <UnrealExchange/UnrealControlRigImporter.h>
#include <UnrealExchange/UnrealCurveFloatImporter.h>
#include <UnrealExchange/UnrealGrassTypeImporter.h>
#include <UnrealExchange/UnrealIkRetargeterImporter.h>
#include <UnrealExchange/UnrealIkRigImporter.h>
#include <UnrealExchange/UnrealMaterialFunctionImporter.h>
#include <UnrealExchange/UnrealMaterialFunctionInstanceImporter.h>
#include <UnrealExchange/UnrealMaterialImporter.h>
#include <UnrealExchange/UnrealMaterialInstanceImporter.h>
#include <UnrealExchange/UnrealParameterCollectionImporter.h>
#include <UnrealExchange/UnrealPhysicalMaterialImporter.h>
#include <UnrealExchange/UnrealPhysicalMaterialMaskImporter.h>
#include <UnrealExchange/UnrealPhysicsAssetImporter.h>
#include <UnrealExchange/UnrealSkeletalMeshImporter.h>
#include <UnrealExchange/UnrealSkeletalMeshLodSettingsImporter.h>
#include <UnrealExchange/UnrealSkeletonImporter.h>
#include <UnrealExchange/UnrealStaticMeshImporter.h>
#include <UnrealExchange/UnrealTextureImporter.h>

// 교환 A2f 임포터 묶음이다(Docs/Design/UnrealExchange 4.6절 1번 텍스처 다섯, 5.5절 10번 정적
// 메시, 6.4절 8번 스켈레톤·스킨 메시, 7.2절 7번 애니메이션 클립, 8.7절 머티리얼, 19.2절 물리 재질,
// 22.2절 물리 에셋, 24.2절 지형 grass 종류, 21.3절 스칼라 커브, 21.6절 AnimMontage, 23.6절 Blend
// Space, 25.6절 IK rig, 26.6절 리타기터, 28.4절 Control Rig). UnrealExchange 모듈이 하나를 갖고
// AssetImporterSetRegistry에 올린다. 그래서 프로젝트가 플러그인을 켜면 세션의 임포터 표에 든다. 표
// 하나에 묶음을 두 번 등록할 수 없으므로 플러그인을 켠 세션에 직접 등록하지 않는다.
//
// 사용 예(세션 없이 표 하나에 등록할 때):
//   UnrealExchangeImporterSet unrealImporters;
//   auto registered = RegisterUnrealExchangeImporters(&unrealImporters, table, tokens);
namespace rocks {

// 임포터 수다(텍스처 다섯 + 정적 메시 + 스켈레톤 + 스킨 메시 + 애니메이션 클립 + 머티리얼 +
// 물리 재질 + 머티리얼 함수 + 파라미터 컬렉션 + 머티리얼 함수 인스턴스 + 머티리얼 인스턴스 +
// 물리 에셋 + 지형 grass 종류 + 스칼라 커브 + AnimMontage + Blend Space + IK rig + 리타기터 +
// LOD 설정 에셋 + 물리 재질 마스크 + Control Rig).
inline constexpr usize UnrealExchangeImporterCount = UnrealTextureImporterCount + 20;

class ROCKS_UNREALEXCHANGE_API UnrealExchangeImporterSet {
public:
    UnrealExchangeImporterSet() noexcept;

    // 텍스처 클래스의 임포터다(전제: IsExchangeTextureClass(type)).
    UnrealTextureImporter& TextureImporter(ExchangeClass type) noexcept {
        return textures_[static_cast<usize>(type) - static_cast<usize>(ExchangeClass::Texture2D)];
    }

    UnrealStaticMeshImporter& StaticMeshImporter() noexcept {
        return staticMesh_;
    }

    UnrealSkeletonImporter& SkeletonImporter() noexcept {
        return skeleton_;
    }

    UnrealSkeletalMeshImporter& SkeletalMeshImporter() noexcept {
        return skeletalMesh_;
    }

    UnrealAnimSequenceImporter& AnimSequenceImporter() noexcept {
        return animSequence_;
    }

    UnrealMaterialImporter& MaterialImporter() noexcept {
        return material_;
    }

    UnrealMaterialFunctionImporter& MaterialFunctionImporter() noexcept {
        return materialFunction_;
    }

    UnrealMaterialInstanceImporter& MaterialInstanceImporter() noexcept {
        return materialInstance_;
    }

    UnrealMaterialFunctionInstanceImporter& MaterialFunctionInstanceImporter() noexcept {
        return materialFunctionInstance_;
    }

    UnrealParameterCollectionImporter& ParameterCollectionImporter() noexcept {
        return parameterCollection_;
    }

    UnrealPhysicalMaterialImporter& PhysicalMaterialImporter() noexcept {
        return physicalMaterial_;
    }

    UnrealPhysicsAssetImporter& PhysicsAssetImporter() noexcept {
        return physicsAsset_;
    }

    UnrealGrassTypeImporter& GrassTypeImporter() noexcept {
        return grassType_;
    }

    UnrealCurveFloatImporter& CurveFloatImporter() noexcept {
        return curveFloat_;
    }

    UnrealAnimMontageImporter& AnimMontageImporter() noexcept {
        return animMontage_;
    }

    UnrealBlendSpaceImporter& BlendSpaceImporter() noexcept {
        return blendSpace_;
    }

    UnrealIkRigImporter& IkRigImporter() noexcept {
        return ikRig_;
    }

    UnrealIkRetargeterImporter& IkRetargeterImporter() noexcept {
        return ikRetargeter_;
    }

    UnrealSkeletalMeshLodSettingsImporter& SkeletalMeshLodSettingsImporter() noexcept {
        return lodSettings_;
    }

    UnrealPhysicalMaterialMaskImporter& PhysicalMaterialMaskImporter() noexcept {
        return materialMask_;
    }

    UnrealControlRigImporter& ControlRigImporter() noexcept {
        return controlRig_;
    }

private:
    UnrealTextureImporter textures_[UnrealTextureImporterCount];
    UnrealStaticMeshImporter staticMesh_;
    UnrealSkeletonImporter skeleton_;
    UnrealSkeletalMeshImporter skeletalMesh_;
    UnrealAnimSequenceImporter animSequence_;
    UnrealMaterialImporter material_;
    UnrealPhysicalMaterialImporter physicalMaterial_;
    UnrealMaterialFunctionImporter materialFunction_;
    UnrealParameterCollectionImporter parameterCollection_;
    UnrealMaterialFunctionInstanceImporter materialFunctionInstance_;
    UnrealMaterialInstanceImporter materialInstance_;
    UnrealPhysicsAssetImporter physicsAsset_;
    UnrealGrassTypeImporter grassType_;
    UnrealCurveFloatImporter curveFloat_;
    UnrealAnimMontageImporter animMontage_;
    UnrealBlendSpaceImporter blendSpace_;
    UnrealIkRigImporter ikRig_;
    UnrealIkRetargeterImporter ikRetargeter_;
    UnrealSkeletalMeshLodSettingsImporter lodSettings_;
    UnrealPhysicalMaterialMaskImporter materialMask_;
    UnrealControlRigImporter controlRig_;
};

// state(UnrealExchangeImporterSet*)의 임포터를 모두 table에 등록하고 토큰을 tokens에 둔다. 옵션
// 타입(UnrealExchangeImportOptions)과 출력 타입(텍스처·StaticMesh·Skeleton·SkeletalMesh·
// AnimationClip·Material·PhysicalMaterial·MaterialFunction·ParameterCollection·
// MaterialFunctionInstance·MaterialInstance·PhysicsAsset·TerrainGrassType·FloatCurveAsset·
// AnimationComposition·AnimationBlend·IkRig·PoseRetarget·SkeletalMeshLodSettings·
// PhysicalMaterialMask·ControlRig)가 table의 TypeRegistry에 있어야 한다(없으면 NotFound). 오류:
// null state InvalidArgument, 등록 오류, 할당 실패.
ROCKS_UNREALEXCHANGE_API Result<void>
RegisterUnrealExchangeImporters(void* state, AssetImporterTable& table,
                                Array<AssetImporterRegistration>& tokens) noexcept;

} // namespace rocks
