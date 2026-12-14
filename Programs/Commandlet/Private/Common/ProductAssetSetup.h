#pragma once

#include <AnimationTools/AnimationClipCook.h>
#include <AssetCooker/CookProcessor.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AudioTools/SoundClipCook.h>
#include <AudioTools/WaveTableBankCook.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <CurveAssetTools/CurveTableCook.h>
#include <LevelAssetsEditor/LevelCook.h>
#include <MaterialCook/MaterialCookProcessor.h>
#include <MaterialCook/MaterialCookRunBinding.h>
#include <MaterialCook/MaterialEditorShaderSetRebuilder.h>
#include <MaterialCook/MaterialInstanceCookProcessor.h>
#include <MaterialCook/MaterialShaderBundleTable.h>
#include <MeshTools/PhysicsAssetCook.h>
#include <MeshTools/SkeletalMeshCook.h>
#include <MeshTools/StaticMeshCook.h>
#include <PrefabEditor/PrefabCook.h>
#include <SoundGraphTools/SoundGraphCook.h>
#include <TextureTools/TextureCook.h>

// 제품 명령 실행 파일의 에셋 쿠킹 처리기 묶음이다(Docs/Design/MeshAnimationAssets 13.1절 1).
// AssetCommandContext의 등록 칸은 함수 하나 + state라 제품이 가진 처리기를 이 묶음 하나로 건다.
// 타입 hook 묶음은 에디터 셸과 함께 쓰는 ProductAssetHooks 모듈에 있다(Docs/Design/RocksStrata 22장
// STD42).
//
// 사용 예(CommandletHost):
//   ProductCookProcessors cook(allocator);
//   assetContext.cookProcessors = {&RegisterProductCookProcessors, &cook};
//   assetContext.typeHooks = {&RegisterProductTypeHooks, nullptr};
namespace rocks {

// 제품 쿠킹 처리기다(명령 동안 산다). 머티리얼 처리기는 등록 때 형식 정의 사실을 읽고, 실행 안
// 셰이더 묶음 표를 MaterialCook 원천에 건다(MaterialSystem 12.8절 MS3d4 — 원천은 MaterialCook 모듈
// 수명 객체가 등록한다).
struct ProductCookProcessors {
    explicit ProductCookProcessors(Allocator& allocator) noexcept
        : soundGraph(allocator), level(allocator), prefab(allocator),
          material(allocator, {}, nullptr), formats(allocator), bundles(allocator) {
    }

    // 프로세스 설정 문맥이다(PhysicsModule 7.1.30절 PH6e3c — asset-cook이 쿠킹 프로젝트 층을 넣은
    // 뒤 등록하므로 등록 때 읽는다). null(설정 부팅 실패)이면 등록이 실패한다.
    config::ConfigContext* settings = nullptr;
    TextureCookProcessor texture;
    StaticMeshCookProcessor staticMesh;
    SkeletalMeshCookProcessor skeletalMesh;
    // physics asset 쿠킹 hull(PhysicsModule 9.9.3절 PH9e4 — 정적 메시와 같은 프로젝트 물리 설정).
    PhysicsAssetCookProcessor physicsAsset;
    AnimationClipCookProcessor animationClip;
    SoundClipCookProcessor soundClip;
    SoundGraphCookProcessor soundGraph;
    // WaveTable bank(AudioSystem 3.57.47절 f10b — 곡선·원본을 표로 굽는다).
    WaveTableBankCookProcessor waveTableBank;
    CurveTableCookProcessor curveTable;
    // 레벨(LevelPackage 4.1절 — 등록이 처리기 표의 TypeRegistry를 건다).
    LevelCookProcessor level;
    // 프리팹(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37절 — 쿠킹 평탄화, 등록이 처리기 표의
    // TypeRegistry를 건다). 레벨 처리기의 PrefabPlacement 배치 쿠커이기도 하다(16.37.3절 B1 — 첫
    // 등록이 한 번 건다).
    PrefabCookProcessor prefab;
    bool prefabPlacementLinked = false;
    MaterialCookProcessor material;
    // 실행 안 표·너겟에 Record가 없는 재사용 머티리얼의 묶음을 에디터 패키지로 다시 만든다(MS3d4b).
    MaterialEditorShaderSetRebuilder rebuilder{material};
    // 변형 인스턴스 쿠킹은 머티리얼 처리기를 빌린다(MaterialSystem 12.9절 MS6b2).
    MaterialInstanceCookProcessor materialInstance{material};
    // 머티리얼 처리기가 빌리는 형식 사실·실행 안 셰이더 묶음 표와 원천 연결이다.
    Array<shader::ShaderFormatFacts> formats;
    MaterialShaderBundleTable bundles;
    UniquePtr<MaterialCookRunBinding> binding;
};

// state(ProductCookProcessors*)의 처리기를 table에 차례로 등록한다(머티리얼은 형식 정의를 읽고
// 셰이더 묶음 표를 원천에 건다, 정적 메시·physics asset은 settings의 PhysicsSettings를 받는다 —
// PhysicsModule 7.1.30절 PH6e3c·9.9.3절 PH9e4). 오류: null state InvalidArgument,
// ConfigureStaticMeshCookPhysics·ConfigurePhysicsAssetCookPhysics의 오류(settings null
// InvalidArgument·PhysicsSettings 미등록 NotFound·검증 거부 InvalidArgument — Error 로그), 형식
// 정의 읽기 오류, 원천이 다른 명령에 걸려 있음 Busy, 처음 실패한 등록의 오류.
Result<void> RegisterProductCookProcessors(void* state, CookProcessorTable& table) noexcept;

} // namespace rocks
