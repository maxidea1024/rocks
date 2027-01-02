#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <GraphicsTypes/GraphicsBackend.h>

namespace rocks {

class Allocator;
class ModuleLoader;

} // namespace rocks

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::editor {

// 기능 모듈의 명령 하나를 창 없이 돌리는 재료다(Docs/Design/RocksStrata 55장 — `--run=<명령>`).
// 호스트가 채운다. 문자열과 목록은 RunCommandlet이 끝날 때까지 산다.
struct ShellCommandletArgs {
    // 필수다.
    Allocator* allocator = nullptr;
    // 필수다.
    ModuleLoader* modules = nullptr;
    // 호스트가 세운 설정 문맥이다. 없으면 설정 기본값을 쓴다.
    config::ConfigContext* settings = nullptr;
    // 등록된 명령 이름이다.
    StringView name{};
    // 명령에 넘길 인자다. 호스트가 쓴 것(`--run=`, `--set=`, 프로젝트)은 들지 않는다.
    Span<const StringView> arguments{};
    // 연 프로젝트의 폴더와 이름이다. 비면 엔진 콘텐츠만 있다.
    StringView projectDirectory{};
    StringView projectName{};
    // 이 Strata의 빌드 구성 이름이다(EditorShellArgs::buildConfiguration과 같다).
    StringView buildConfiguration{};
    // 장면을 그리는 명령이 쓰는 장치의 backend다. 그 모듈을 호스트가 먼저 실었다(다른 명령에서는
    // 쓰지 않는다).
    graphics::Backend graphicsBackend = graphics::Backend::D3D12;
    // 실행을 멈추라는 요청(Ctrl-C)이 왔는지 묻는 함수다. 없으면 요청이 오지 않는 실행이다
    // (CommandletStopsOnRequest가 거짓인 명령). 아무
    // 스레드에서나 불릴 수 있다.
    bool (*isStopRequested)() noexcept = nullptr;
};

} // namespace rocks::editor
