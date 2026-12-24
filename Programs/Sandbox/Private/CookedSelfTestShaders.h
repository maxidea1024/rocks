#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <RenderBase/CookedManifestShaderLibraries.h>
#include <RenderBase/EngineShaderHost.h>

// 쿠킹 엔진 셰이더 라이브러리 self-test의 셰이더 호스트다(Docs/Design/ShaderSystem 16.1절 SSD48).
// 시험 호스트(Sandbox 시험 타입 + 공급자)와 따로, 쿠커와 같은 엔진 모듈 타입(RenderBase 엔진 셰이더
// 타입·정점 입력 타입)만 등록해 Freeze한 엔진 셰이더 호스트에 엔진 쿠킹 루트
// (`<엔진>/Saved/Cooked/<실행 프로파일>` — `asset-cook --engine --profile=<id>`의 결과)의
// 매니페스트 원천을 붙인다. 매니페스트가 없거나 읽지 못하면 준비되지 않았고 Reason이 이유를 말한다.
//
// 사용 예(장치마다):
//   CookedSelfTestShaders& cooked = CookedSelfTestShaders::Get();
//   if (!cooked.IsReady()) { printf("[NOT RUN] ... %s", cooked.Reason()); }
//   else { screen::ScreenHost screen(allocator, device, cooked.Host(), {}); ... }
//
// 수명: 프로세스 하나에 하나(처음 Get이 만든다). 호스트는 서비스에 올리지 않는다(시험 호스트가
// 서비스 자리를 가진다).
namespace sandbox {

// 시험 콘텐츠 쿠킹 루트(<엔진>/../Programs/Sandbox/TestContent/Saved/Cooked/<실행 프로파일> —
// `asset-cook --profile=<id> --project=Programs/Sandbox/TestContent`의 결과)를 root에 둔다.
// 매니페스트가 없으면 false다.
bool FindTestContentCook(rocks::String& root) noexcept;

// ClearCoat 아래 법선 시험 콘텐츠 쿠킹 루트(<엔진>/../Programs/Sandbox/TestContentClearCoatNormal/
// Saved/Cooked/<실행 프로파일> — 프로젝트 셰이더 설정 clearCoatBottomNormal 켬, Renderer 32.4절
// RS9a2)를 root에 둔다. 매니페스트가 없으면 false다.
bool FindClearCoatNormalCook(rocks::String& root) noexcept;

// Forward+ screen-space 반사 시험 콘텐츠 쿠킹
// 루트(<엔진>/../Programs/Sandbox/TestContentForwardSsr/ Saved/Cooked/<실행 프로파일> — 프로젝트
// 셰이더 설정 forwardScreenSpaceReflections 켬, Renderer 34.2절 RS10d)를 root에 둔다. 매니페스트가
// 없으면 false다.
bool FindForwardSsrCook(rocks::String& root) noexcept;

// 공중 항모 데모 쿠킹 루트(<엔진>/../Programs/Sandbox/SkyCarrierContent/Saved/Cooked/<실행
// 프로파일> — Docs/Design/SkyCarrierDemo.ko.md)를 root에 둔다. 매니페스트가 없으면 false다.
bool FindSkyCarrierCook(rocks::String& root) noexcept;

// 다층 표면 시험 콘텐츠 쿠킹 루트(<엔진>/../Programs/Sandbox/TestContentLayered/Saved/Cooked/<실행
// 프로파일> — 렌더 경로 ForwardPlus·Deferred·DeferredLayered, LayeredSurface 8.1절 LS2g4)를 root에
// 둔다. 매니페스트가 없으면 false다.
bool FindLayeredCook(rocks::String& root) noexcept;

class CookedSelfTestShaders {
public:
    // 엔진 쿠킹 루트의 호스트다. 처음 부르면 준비한다(로더 스레드).
    static CookedSelfTestShaders& Get() noexcept;

    // 시험 콘텐츠 쿠킹 루트(FindTestContentCook)의 호스트다(엔진·Project 라이브러리 — Renderer
    // 23.5절 RS0b3 self-test 4부). 처음 부르면 준비한다.
    static CookedSelfTestShaders& TestContent() noexcept;

    // ClearCoat 아래 법선 시험 콘텐츠 쿠킹 루트(FindClearCoatNormalCook)의 호스트다(Renderer
    // 32.4절 RS9a2). 처음 부르면 준비한다.
    static CookedSelfTestShaders& ClearCoatNormalContent() noexcept;

    // Forward+ screen-space 반사 시험 콘텐츠 쿠킹 루트(FindForwardSsrCook)의 호스트다(Renderer
    // 34.2절 RS10d). 처음 부르면 준비한다.
    static CookedSelfTestShaders& ForwardSsrContent() noexcept;

    // 다층 표면 시험 콘텐츠 쿠킹 루트(FindLayeredCook)의 호스트다(LayeredSurface 8.1절 LS2g4). 처음
    // 부르면 준비한다.
    static CookedSelfTestShaders& LayeredContent() noexcept;

    CookedSelfTestShaders(const CookedSelfTestShaders&) = delete;
    CookedSelfTestShaders& operator=(const CookedSelfTestShaders&) = delete;

    bool IsReady() const noexcept {
        return ready_;
    }

    // 준비되지 않은 이유다(영어).
    const char* Reason() const noexcept {
        return reason_;
    }

    const rocks::render::EngineShaderHost& Host() const noexcept {
        return host_;
    }

    // 쿠킹에 backend의 형식이 있는가(출시·미리보기 backend — Windows 엔진 쿠킹에는 OpenGL이 없고,
    // 시험 콘텐츠 쿠킹은 OpenGL을 미리보기 backend로 둔다, Renderer 31.10절 RS8c2). 준비되지
    // 않았으면 false다.
    bool Cooks(rocks::graphics::Backend backend) const noexcept;

    // 출시 backend 표(순서와 backend마다 형식 목록)가 other와 같은가(시험 콘텐츠 프로필의
    // shaderFormats 복사본이 엔진 Windows 프로필과 어긋나지 않았는지 — Renderer 31.10절 RS8c2).
    // 둘 중 하나라도 준비되지 않았으면 false다.
    bool SameShippingBackends(const CookedSelfTestShaders& other) const noexcept;

private:
    explicit CookedSelfTestShaders(rocks::Allocator& allocator) noexcept;
    // project가 null이면 엔진 쿠킹 루트, 아니면 엔진 디렉터리 기준 프로젝트의 쿠킹 루트(project는
    // "Programs/Sandbox/<폴더>" — 이유 문구에도 쓴다)를 쓴다.
    void Prepare(const char* project) noexcept;

    // 이유 버퍼 byte 수다.
    static constexpr rocks::usize ReasonBytes = 512;

    rocks::Allocator& allocator_;
    rocks::render::EngineShaderHost host_;
    rocks::UniquePtr<rocks::render::CookedManifestShaderLibraries> source_;
    bool ready_ = false;
    char reason_[ReasonBytes] = {};
};

} // namespace sandbox
