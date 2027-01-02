#pragma once

#include "SandboxShowcase.h"
#include "SandboxSky.h"

#include <Core/Containers/Array.h>
#include <Gameplay/GameInstanceClient.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <World/World.h>

namespace sandbox {

class SourceShowcase;

// Sandbox 게임 설정이다(Docs/Design/EngineRuntime 21.5절). 기본 맵 "Main"은 PlayerStart 하나이고,
// 기본 GameDirector가 첫 LocalPlayer를 Login시켜 SandboxPawn을 준다. SandboxPawn은 Controller의
// 입력 스냅숏에서 새로 눌린 키·마우스 버튼을 로그로 남긴다(엔진 1차 목표 입력 확인 — 창 입력은
// 호스트가 SetLocalPlayerInput으로 넘긴다). World Subsystem은 링크한 모듈의 catalog에서
// 모은다(GameInstanceConfig::moduleSubsystems — EngineRuntime 40장 ERD135). 그래서 `--level`로 여는
// 레벨도, Sandbox가 링크한 모듈의 Subsystem은 따로 적지 않아도 모두 갖는다.
struct SandboxGame {
    explicit SandboxGame(rocks::AssetId mesh = {}, const rocks::Transform& placement = {},
                         SandboxShowcase selected = SandboxShowcase::None, bool startTour = false,
                         SandboxSky selectedSky = SandboxSky::Atmosphere,
                         const char* focusExhibit = nullptr, double tourStart = 0.0) noexcept;

    // config.defaultMap이 이 객체를 가리키므로 복사하지 않는다.
    SandboxGame(const SandboxGame&) = delete;
    SandboxGame& operator=(const SandboxGame&) = delete;

    rocks::GameInstanceConfig config;
    rocks::AssetId previewMesh;
    rocks::Transform previewPlacement;
    SandboxShowcase showcase = SandboxShowcase::None;
    // 쇼케이스 자동 투어로 시작한다(`--showcase-tour` — Docs/Design/MaterialSystem 20.12절).
    bool showcaseTour = false;
    // 투어를 시작하는 시각(초)이다(`--showcase-tour-start`).
    double showcaseTourStart = 0.0;
    // 투어가 시작 단추를 기다린다(`--showcase-wait-start` — 공중 항모 데모). 엔진 Initialize 전에
    // 정한다.
    bool showcaseWaitStart = false;
    // 하늘 구성이다(`--sky` — Docs/Design/Renderer 28.10.2절).
    SandboxSky sky = SandboxSky::Atmosphere;
    // 이 전시물 앞에서 시작한다(`--showcase-focus` — MaterialSystem 20.23절, null이면 전경).
    const char* showcaseFocus = nullptr;
    // 그 전시물의 구체를 런타임 머티리얼로 다시 칠한다(`--showcase-focus-recolor` — 지형 14.4.2절).
    bool showcaseRecolor = false;
    // 기본 맵의 정육면체에 디버그 글자를 띄운다(`--debug-text` — EngineRuntime 45.10절).
    bool debugText = false;
    // 기본 맵의 화면에 글자와 도형을 바로 그린다(`--screen-canvas` — ScreenCanvasSample.h).
    bool screenCanvas = false;
    // null이 아니면 기본 맵에 월드 패널 견본을 놓고 그 컴포넌트를 여기에 적는다(`--world-panel` —
    // SandboxWorldPanel.h). 호스트가 소유하고 게임보다 오래 산다.
    rocks::ObjectHandle* worldPanel = nullptr;
    // 쇼케이스가 스폰한 머티리얼 목록을 받을 곳이다(선택 — MaterialSystem 11.6절 MDS-4 공급 판정).
    // 호스트가 소유하고 게임보다 오래 산다.
    rocks::Array<rocks::AssetId>* showcaseMaterials = nullptr;
    // 기본 맵 대신 World를 채울 쇼케이스다(선택 — Docs/Design/Terrain 14.7.4절). 호스트가 소유하고
    // 게임보다 오래 산다.
    SourceShowcase* sourceShowcase = nullptr;
};

// SandboxPawn 등을 엔진 TypeRegistry에 등록한다(EngineConfig::registerTypes).
rocks::Result<void> RegisterSandboxTypes(rocks::TypeRegistry& types) noexcept;

} // namespace sandbox
