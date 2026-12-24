#pragma once

#include <Core/Delegate.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Text/StringView.h>
#include <Engine/Engine.h>

namespace rocks::editor {

// 기능 모듈이 Tryout 세션마다 할 일이다(Docs/Design/AudioSystem 3.60c.3절). 셸은 이 모듈들을 모른
// 채 Tryout Engine에 그 EngineSubsystem을 넣는다.
//
// - owner: 등록한 쪽 이름이다(등록을 놓을 때까지 산다 — 모듈 상수).
// - subsystem: 세션 Engine에 넣을 EngineSubsystem이다. key가 비면 넣지 않는다. 셸이 넣는 것
//   (EngineAssets, SaveGame, ScriptGame) 뒤에 등록 순서로 넣는다.
// - started: 세션 Engine의 초기화(기본 맵과 BeginPlay 포함) 뒤, 첫 프레임 전에 한 번 부른다.
//   시작에 실패한 세션은 부르지 않는다.
// - ending: started가 온 세션의 Engine을 끝내기 직전에 한 번 부른다. 받은 Engine과 그 Subsystem의
//   포인터를 여기서 버린다.
// - lease: 등록한 모듈의 코드 lease다. 세션은 사본을 쥔다.
//
// 두 함수는 세션의 설정 문맥 안, 엔진 프레임 밖에서 온다. 그 안에서 놓은
// 확장은 뒤의 알림을 받지 않는다. 도는 세션에는 그 뒤에 등록한 확장이 들어가지 않는다. 소유
// 스레드 전용이다.
//
// 사용 예(기능 모듈 Startup):
//   auto token = shell->Extensions().RegisterTryoutExtension(
//       {.owner = "EditorAudio",
//        .subsystem = AudioEngineSubsystemType(),
//        .started = Delegate<void(Engine&)>::CreateLambda(
//            [this](Engine& engine) noexcept { audio_ =
//            engine.GetSubsystem<AudioEngineSubsystem>(); }),
//        .ending = Delegate<void(Engine&)>::CreateLambda(
//            [this](Engine&) noexcept { audio_ = nullptr; }),
//        .lease = context.Lease()});
struct TryoutExtension {
    StringView owner{};
    EngineSubsystemType subsystem{};
    Delegate<void(Engine&)> started{};
    Delegate<void(Engine&)> ending{};
    ModuleLease lease{};
};

} // namespace rocks::editor
