#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringView.h>
#include <Graphics/Device.h>
#include <ModuleLoader/ModuleLoader.h>
#include <RenderBase/CookedManifestShaderLibraries.h>
#include <RenderBase/EngineShaderHost.h>
#include <RenderBase/ShaderSet.h>

namespace rocks::ui {

// 엔진 렌더러 없이 UI만 그리는 프로그램(UiDemo, Rocks Lens, 장면이 붙기 전의 Rocks Strata)의 셰이더
// 연결이다(Docs/Design/UiToolkit 33.7절, RenderBase 9.12절 RR11). Sandbox self-test와 같은 순서다:
// 엔진 셰이더 호스트(render::EngineShaderHost)를 호스트 서비스로 붙이고 엔진 모듈 묶음을 시작하면
// 각 모듈이 셰이더 타입을 등록하고(RenderBase 엔진 타입, UiRender UI 타입) 개발 구성에서는
// DevelopmentShaderProvider 모듈이 공급자를 붙인다. Freeze 뒤 장치마다 셰이더 집합을 연다
// (StandaloneUiLaneProcessor). 생성자가 붙이기와 묶음 시작을, Freeze가 등록 닫기를 한다 — 둘 사이에
// 동적으로 적재하는 모듈(에디터 셸 — Docs/Design/RocksStrata 16.5절)이 셰이더 타입을 등록할 수
// 있다. 공급자가 없는 실행(Release, 자식 프로세스가 없는 iOS)은 엔진 쿠킹(`asset-cook --engine`)의
// 셰이더 라이브러리를 AttachCookedLibraries로 붙여 연다(Docs/Design/IosPlatform.ko.md 7.3절). 엔진
// 렌더러를 쓰는 게임 프로그램은 이것 대신 엔진 lane에 UiLaneRenderer를 단다. 에디터 셸(Rocks
// Strata)은 같은 호스트로 UI 렌더러와 장면 렌더러를 한 lane 처리기에 연다(OpenShaders 뒤 둘 다 —
// Docs/Design/RocksStrata 37장 STD190). 장면 렌더러 셰이더 타입은 Freeze 전에 시작한 Renderer
// 모듈이 등록한다 — Freeze 뒤 적재한 모듈은 셰이더 타입을 등록할 수 없다.
//
// 사용 예:
//   StandaloneShaderHost host(context.Modules());   // 프로세스 앞부분에서 한 번, 장치보다 먼저
//   if (!host.IsStarted() || !host.Freeze()) { return 2; }
//   StandaloneUiLaneProcessor processor(allocator); // 렌더 lane 처리기(장치마다 집합을 연다)
class ROCKS_UIWINDOWHOST_API StandaloneShaderHost {
public:
    // 호스트를 붙이고 엔진 모듈 묶음을 시작한다. 실패는 원인을 Error로 남기고 IsStarted가 거짓이다
    // (붙인 것은 소멸자가 거꾸로 푼다).
    explicit StandaloneShaderHost(ModuleLoader& modules) noexcept;
    ~StandaloneShaderHost() noexcept;

    StandaloneShaderHost(const StandaloneShaderHost&) = delete;
    StandaloneShaderHost& operator=(const StandaloneShaderHost&) = delete;

    // 붙이기와 엔진 모듈 묶음 시작이 끝났다(Freeze할 수 있다).
    bool IsStarted() const noexcept {
        return engineGroup_;
    }

    // 셰이더 타입 등록을 닫는다(그 뒤 장치 집합을 열 수 있다). 두 번째 호출은 성공이다. 오류: 시작
    // 전 NotReady, 등록부 Freeze 오류는 그 오류(원인은 EngineShaderHost가 Error로 남긴다).
    Result<void> Freeze() noexcept;

    // 등록부를 Freeze했다(장치 집합을 열 수 있다).
    bool IsReady() const noexcept {
        return frozen_;
    }

    // cookedRoot(엔진 쿠킹 루트 — `<Engine>/Saved/Cooked/<프로파일>`)의 CookedManifest.rman이
    // 가리키는 셰이더 라이브러리를 엔진 셰이더 호스트에 붙인다. 장치 집합을 열기 전에 부르고,
    // 소멸자가 뗀다. 서명 검증은 EngineAssets 몫이라 여기서는 서명하지 않은 개발 쿠킹만 읽는다:
    // 서명 봉투 (CookedManifest.rsig)가 있거나 Release 실행이면 Unsupported다(Release는 서명된
    // 콘텐츠만 쓴다 — ContentSigning CS5). 오류: 시작 전 NotReady, 이미 붙임 Busy, 매니페스트 없음
    // NotFound, 읽기·해석 오류, 할당 실패.
    Result<void> AttachCookedLibraries(Allocator& allocator, StringView cookedRoot) noexcept;

    // 엔진 셰이더 준비 진행을 받는 곳을 건다(빈 값이면 뗀다 — render::EngineShaderHost::
    // SetPreparationProgress와 같다, 시작 화면 Shaders 단계 — Docs/Design/SplashScreen 7.2a절).
    // 받는 곳은 공급자의 아무 스레드에서 불린다. 떼기가 돌아온 뒤에는 불리지 않는다. 시작 전에도
    // 부를 수 있다(공급자가 없으면 불리지 않는다).
    //
    // 사용 예:
    //   host.SetPreparationProgress({&OnAdded, &OnFinished, &counter});
    //   ...                                      // 장치·렌더 lane 시작(셰이더 컴파일)
    //   host.SetPreparationProgress({});
    void SetPreparationProgress(const render::ShaderPreparationProgress& progress) noexcept;
    // 장치의 엔진 셰이더 집합(UI 셰이더 포함)을 resources로 연다. 렌더 lane 처리기가
    // OnLaneStart에서 부른다(장치 소유 스레드). 실패: 호스트가 Freeze 전이거나 집합을 열지 못하면
    // NotReady(원인은 resources.Problem()).
    static Result<void> OpenShaders(render::EngineRenderResources& resources,
                                    graphics::Device& device) noexcept;

private:
    ModuleLoader& modules_;
    // 붙인 쿠킹 라이브러리 원천이다(없으면 null).
    UniquePtr<render::CookedManifestShaderLibraries> cooked_;
    bool attached_ = false;
    bool engineGroup_ = false;
    bool frozen_ = false;
};

} // namespace rocks::ui
