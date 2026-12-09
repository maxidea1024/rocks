#pragma once

#include "SandboxPreviewCast.h"

#include <Gameplay/GameInstanceClient.h>
#include <Object/AssetId.h>
#include <World/World.h>

namespace sandbox {

inline constexpr double AtriumPreviewSeconds = 30.0;

// Sandbox 게임 설정이다(Docs/Design/EngineRuntime 21.5절). 기본 맵 "Main"은 PlayerStart 하나이고,
// 기본 GameDirector가 첫 LocalPlayer를 Login시켜 SandboxPawn을 준다. SandboxPawn은 Controller의
// 입력 스냅숏에서 새로 눌린 키·마우스 버튼을 로그로 남긴다(엔진 1차 목표 입력 확인 — 창 입력은
// 호스트가 SetLocalPlayerInput으로 넘긴다). 게임 World에는 물리 장면이 있다(PhysicsWorldSubsystem —
// Docs/Design/PhysicsModule 1.2절: Gameplay는 Physics에 의존하지 않으므로 호스트가 넣는다)과 오디오
// scene(AudioWorldSubsystem — 키 1–3 오디오 확인, Docs/Design/AudioSystem 3.35.11절)이 있다.
struct SandboxGame {
    // 게임 World Subsystem 수(PhysicsWorldSubsystem·AudioWorldSubsystem·ComponentAssetLoader·
    // BodyMaterialResolverSubsystem — 물리 재질 override 해석)다.
    static constexpr rocks::usize WorldSubsystemCount = 5;

    explicit SandboxGame(rocks::AssetId mesh = {}, const rocks::Transform& placement = {},
                         rocks::AssetId animation = {}, rocks::AssetId scene = {},
                         const rocks::Transform& scenePlacement = {},
                         rocks::AssetId walk = {}) noexcept;

    // config.worldSubsystems가 자기 멤버를 가리키므로 복사하지 않는다.
    SandboxGame(const SandboxGame&) = delete;
    SandboxGame& operator=(const SandboxGame&) = delete;

    // 시선이 닿는 인물 주변에서만 재생하고, 먼 인물은 마지막 pose를 유지한다.
    void UpdatePreviewAnimations(rocks::World& world, const rocks::Vec3d& focus) noexcept;

    // config.worldSubsystems가 가리키는 목록이다(config와 같은 수명).
    rocks::WorldSubsystemType worldSubsystems[WorldSubsystemCount];
    rocks::GameInstanceConfig config;
    rocks::AssetId previewMesh;
    rocks::AssetId previewAnimation;
    rocks::AssetId previewWalk;
    rocks::Transform previewPlacement;
    rocks::AssetId previewScene;
    rocks::Transform previewScenePlacement;
    bool previewColorLighting = false;
    rocks::Span<const PreviewCompanion> previewCompanions;
    rocks::ObjectHandle previewCharacter;
    rocks::ObjectHandle previewCompanionMeshes[MaxPreviewCompanions];
};

// SandboxPawn 등을 엔진 TypeRegistry에 등록한다(EngineConfig::registerTypes).
rocks::Result<void> RegisterSandboxTypes(rocks::TypeRegistry& types) noexcept;

} // namespace sandbox
