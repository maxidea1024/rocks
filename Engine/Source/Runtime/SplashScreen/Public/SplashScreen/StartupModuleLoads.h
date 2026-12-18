#pragma once

#include <Core/Text/StringView.h>
#include <Progress/ProgressScope.h>
#include <SplashScreen/SplashTypes.h>

namespace rocks::splash {

// 문구에 넣는 모듈 이름의 상한(byte)이다(Engine ModuleStartProgress와 같은 한도 — 진행 문구 한 줄).
inline constexpr usize MaxStartupModuleNameBytes = 176;

// 모듈을 이름으로 하나씩 싣는 시작 경로를 현재 단계 안의 구간으로 보고한다(Docs/Design/SplashScreen
// 7.2a절). 모듈 수만큼의 구간을 열고, Loading(이름)마다 한 칸 들어가며 문구 "Loading module
// <이름>"을 단다. StartPhase로 시작하는 모듈은 Engine ModuleStartProgress가 보고한다 — 이 객체는
// ModuleLoader::Load(이름)를 직접 부르는 호스트(Strata)의 몫이다. 이 스레드에 Primary 바인딩이
// 없으면(시작 진행이 없거나 끝났으면) 아무 일도 하지 않고 문구도 만들지 않는다.
//
// 사용 예(호스트 스레드, StartupProgress의 단계 안):
//   startup.Enter(StartupStep::Content);
//   {
//       StartupModuleLoads loads(moduleCount);
//       for (const StringView name : modules) {
//           loads.Loading(name);
//           const ModuleLoadReport loaded = loader.Load(name);
//       }
//   }
//
// 규칙: 호스트 스레드의 스택 객체로 쓰고, 다음 StartupProgress::Enter·Finish 전에 없앤다(구간은 연
// 역순으로 닫힌다). Loading을 moduleCount보다 많이 부르면 넘친 칸은 문구만 바꾼다.
class ROCKS_SPLASHSCREEN_API StartupModuleLoads {
public:
    explicit StartupModuleLoads(usize moduleCount) noexcept;
    ~StartupModuleLoads() noexcept = default;
    StartupModuleLoads(const StartupModuleLoads&) = delete;
    StartupModuleLoads& operator=(const StartupModuleLoads&) = delete;

    // 다음 모듈 칸에 들어간다. 이름은 MaxStartupModuleNameBytes에서 code point 경계로 자른다.
    void Loading(StringView moduleName) noexcept;

private:
    ProgressScope scope_;
    usize total_ = 0;
    usize entered_ = 0;
};

} // namespace rocks::splash
