#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

namespace rocks {

class Allocator;
class ModuleLoader;

} // namespace rocks

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::editor {

// 기능 모듈의 명령 하나를 창 없이 돌리는 재료다(Docs/Design/RocksStrata 53장 — `--run=<명령>`).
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
};

} // namespace rocks::editor
