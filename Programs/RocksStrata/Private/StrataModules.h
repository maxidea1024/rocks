#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <GraphicsTypes/GraphicsBackend.h>

namespace rocks {

class Allocator;
class ModuleLoader;

} // namespace rocks

namespace rocks::graphics {

class GraphicsBackendRegistry;

} // namespace rocks::graphics

namespace rocks::editor {

// 이 Strata의 빌드 구성 이름이다(SDK 구성 — Asan·Coverage는 Debug). 다시 빌드와 프로젝트 Editor
// 타깃의 Sparks 프로그램 찾기가 쓴다(Docs/Design/RocksStrata 30.4절 7 ST7d3).
StringView StrataBuildConfiguration() noexcept;

// 그래픽 backend, 셸, 런타임, 기능 모듈을 이름으로 싣고(Docs/Design/RocksStrata 16.12절·22장
// STD46· 40.14절 7), 켠 플러그인과 연 프로젝트의 PostEngineInit 모듈을 그 뒤에 싣는다(Docs/Design/
// BuildTargets 3.13절 — 싣지 못한 모듈은 Error로 남기고 계속한다). allocator는 이 함수 안에서만
// 쓴다. 모듈마다 시작 진행 문구를 단다(SplashScreen 7.2a절 — 구간은 이 함수 안에서
// 닫혀 셸 시작 전에 끝난다). 성공이면 0, 실패면 호스트 종료 코드다(원인은 Error 로그).
int LoadStrataModules(ModuleLoader& modules, graphics::Backend backend,
                      graphics::GraphicsBackendRegistry& registry, Allocator& allocator) noexcept;

// 그래픽 backend 모듈만 싣는다(장면을 그리는 명령 — 55.3절). 결과는 같다.
int LoadStrataGraphicsBackend(ModuleLoader& modules, graphics::Backend backend,
                              graphics::GraphicsBackendRegistry& registry) noexcept;

// LoadStrataModules에서 그래픽 backend만 뺀 것이다(창 없는 명령 — 55.3절). 결과는 같다.
int LoadStrataEditorModules(ModuleLoader& modules, Allocator& allocator) noexcept;

} // namespace rocks::editor
