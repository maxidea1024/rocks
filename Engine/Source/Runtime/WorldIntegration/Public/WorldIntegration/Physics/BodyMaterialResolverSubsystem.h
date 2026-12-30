#pragma once

#include <EngineAssets/ComponentAssetSlots.h>
#include <World/Physics/BodyMaterialResolver.h>
#include <World/World.h>

namespace rocks {

struct ComponentAssetReady;

// World의 body 물리 재질 해석 접점 구현이다(Docs/Design/PhysicsModule 7.1.31절 PH7a2).
// Initialize에서 World::SetBodyMaterialResolver로 꽂고 Deinitialize에서 뗀다. 요청은
// ComponentAssetLoader의 BodyMaterialAssetSlot으로 PhysicalMaterial 에셋을 로드하고, 준비 통지가
// 에셋 범위에서 값을 읽어(ReadPhysicalBodyMaterial) 범위를 나와
// PrimitiveComponent::ApplyOverrideBodyMaterial로 넣는다. 실패(로드 실패·다른 클래스
// TypeMismatch·범위 밖 값)는 Warning PhysMaterialUnresolved 뒤 null을 넣는다(실효 재질은 다음
// 우선순위 — 조용히 넘기지 않는다).
//
// 필수 의존: ComponentAssetLoader(없으면 이 Subsystem은 생략되고 override가 있는 컴포넌트가 접점
// 없음 Warning을 남긴다). 호스트가 World Subsystem 목록에 넣는다:
//   config.worldSubsystems.TryPushBack(ComponentAssetLoader::Type());
//   config.worldSubsystems.TryPushBack(BodyMaterialResolverSubsystem::Type());
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_WORLDINTEGRATION_API BodyMaterialResolverSubsystem final : public WorldSubsystem,
                                                                       public BodyMaterialResolver {
public:
    // override 재질 로드 slot이다(ComponentAssetLoader 키 — 메시 slot과 다르다, EngineRuntime
    // 33.3절).
    static constexpr uint32 BodyMaterialAssetSlot = ComponentBodyMaterialAssetSlot;

    BodyMaterialResolverSubsystem() noexcept;
    ~BodyMaterialResolverSubsystem() override;

    // World Subsystem 목록에 넣을 생성 정보다(이름 "BodyMaterialResolver", ComponentAssetLoader
    // 뒤).
    static WorldSubsystemType Type() noexcept;

    // World에 접점을 꽂는다. 오류: World::SetBodyMaterialResolver의 오류(다른 접점이 꽂힘
    // AlreadyExists).
    Result<void> Initialize(World& world) noexcept override;

    // World에서 접점을 뗀다(남은 요청은 loader 정리가 놓는다).
    void Deinitialize(World& world) noexcept override;

    // loader에 요청한다. 오류: null 인자(InvalidArgument), Initialize 전·Deinitialize 뒤
    // (NotReady), loader 없음(Unsupported), ComponentAssetLoader::Request의 오류.
    Result<void> Request(ObjectHandle component, AssetId material) noexcept override;
    void Release(ObjectHandle component) noexcept override;
    bool IsPending(ObjectHandle component) const noexcept override;

private:
    static void OnMaterialReady(const ComponentAssetReady& ready) noexcept;

    World* world_ = nullptr;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::BodyMaterialResolverSubsystem, ROCKS_WORLDINTEGRATION_API)
