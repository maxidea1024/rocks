#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringView.h>
#include <GraphicsTypes/GraphicsBackend.h>

// 에디터 에셋 소스 모드(`--editor-source` — Docs/Design/RocksStrata/39-EditorAssetSourceHost.ko.md
// 39.3절 3)의 프로젝트 세션과 소스 호스트다. 구현(Programs/Sandbox/EditorSource)은 SandboxSource
// 모듈만 컴파일한다(STD217 — 소스 호스트 의존과 그 쿠킹 모듈의 에디터 데이터를 Game 타깃 Sandbox에
// 두지 않는다). 이 헤더는 소스 호스트 헤더를 include하지 않는다.
//
// 사용 예(RunEngine — Engine Initialize 전):
//   SandboxEditorSource source;
//   if (!source.Start(allocator, modules, settings, "Programs/Sandbox/TestContent",
//                     graphics::Backend::D3D12)) {
//       return 1;   // 원인 Error는 프로젝트 세션·호스트가 남겼다
//   }
//   ... 프레임마다 source.Tick() ...
//   engine.Shutdown();   // 준비자를 먼저 놓는다. 소멸자가 호스트 Stop → 세션 Close다
//
// 수명: modules·settings는 이 객체보다 오래 산다. 이 객체는 소스을 쓰는 Engine보다 오래 산다.
// 스레드: 만든 스레드(Sandbox Game)에서만 쓴다.
namespace rocks {

class EditorPackageSet;
class ModuleLoader;

namespace config {
class ConfigContext;
} // namespace config

} // namespace rocks

namespace sandbox {

class SandboxEditorSource final {
public:
    SandboxEditorSource() noexcept;
    // 호스트를 멈추고 프로젝트 세션을 닫는다.
    ~SandboxEditorSource();
    SandboxEditorSource(const SandboxEditorSource&) = delete;
    SandboxEditorSource& operator=(const SandboxEditorSource&) = delete;

    // projectDirectory 프로젝트 세션을 열고 소스 호스트를 시작한다(장치 backend와 그 엔진 셰이더
    // 형식, 셰이더 타입 등록부는 Sandbox 엔진 셰이더 호스트의 것 — 아직 Freeze 전이어도 되고 첫
    // Tick 전에 Freeze돼 있어야 한다, STD214). 실패하면 false다(원인 Error는 세션·호스트가 한 번
    // 남긴다 — STD215). 이미 시작했으면 InvalidArgument Error와 false다.
    bool Start(rocks::Allocator& allocator, rocks::ModuleLoader& modules,
               rocks::config::ConfigContext& settings, rocks::StringView projectDirectory,
               rocks::graphics::Backend backend) noexcept;

    // 소스 준비를 거둔다(시작하지 않았으면 무동작 — 호스트 Tick, 39.3절 3 "프레임").
    void Tick() noexcept;

    // 소스에 쿠킹할 준비 기록이 있는지다(호스트 HasPendingWork — 시작하지 않았으면 거짓). 머티리얼
    // 쇼케이스 공급 판정(MDS-4a)이 프레임마다 읽는다.
    bool HasPendingWork() const noexcept;

    // 프로젝트 세션이 에디터 패키지를 여는 집합이다. 시작하지 않았으면 null이다. 소스 쇼케이스가
    // 에셋의 에디터 값(지형 layer info 등)을 읽는 데 쓴다.
    rocks::EditorPackageSet* Packages() noexcept;

    // 구현 상태다(SandboxSource 모듈 안에서만 정의를 본다).
    struct Impl;

private:
    rocks::UniquePtr<Impl> impl_;
};

} // namespace sandbox
