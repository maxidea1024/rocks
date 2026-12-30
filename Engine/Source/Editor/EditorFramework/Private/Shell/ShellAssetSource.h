#pragma once

#include "ShellTryoutSparks.h"

#include <Core/Text/StringBuilder.h>
#include <EditorAssetSourceHost/EditorAssetSourceHost.h>
#include <GraphicsTypes/GraphicsBackend.h>

namespace rocks {

class Allocator;
class EditorAssetSource;
class ModuleLoader;
class NamePool;
class ProjectPluginSet;
class TypeRegistry;

namespace config {
class ConfigContext;
} // namespace config

} // namespace rocks

namespace rocks::editor {

class EditorAssetSession;
class EditorNotifications;

// 셸의 에디터 에셋 원천이다(Docs/Design/RocksStrata/39-EditorAssetSourceHost.ko.md 39.3절 4 ES4a,
// STD215·STD216). 원천 호스트(EditorAssetSourceHost)를 쥐고 셸 에셋 세션 재료로 시작한다. Tryout
// Engine의 EngineAssets가 이 원천의 준비 서비스로 에셋을 읽는다(ES4b).
// RunWindows가 셸 에셋 재료(ShellAssets)를 연 바로 뒤, 레벨 재료보다 먼저 만든다 — 편집 World·
// Tryout Engine이 먼저 부서지고 원천이 뒤에 부서진다(에셋 재료보다는 먼저).
//
// 사용 예:
//   ShellAssetSource source(allocator, modules, assets.Session(), assets.Types(), assets.Names(),
//                           notifications);
//   source.Start(args.settings, args.graphicsBackend, plugins, scripts);   // 실패해도 셸은 계속
//   뜬다
//   ... 프레임 갱신마다 source.Tick() ...
//
// 수명: 생성자 인자와 Start에 준 설정 문맥·plugins는 이 객체보다 오래 산다. 스레드: UI 스레드
// 전용이다.
class ShellAssetSource {
public:
    ShellAssetSource(Allocator& allocator, ModuleLoader& modules, EditorAssetSession& session,
                     TypeRegistry& types, NamePool& names,
                     EditorNotifications& notifications) noexcept;
    ShellAssetSource(const ShellAssetSource&) = delete;
    ShellAssetSource& operator=(const ShellAssetSource&) = delete;

    // 원천을 시작한다. 프로젝트(Game 마운트)가 없거나 settings가 null이면 Info("The editor asset
    // source is off: {Reason}") 뒤 끝이다(STD216). 장치 backend는 셸 창 장치의 것이고 그 엔진
    // 셰이더 형식으로 쿠킹한다. 셰이더 타입 등록부는 서비스의 엔진 셰이더 호스트 것이다(셸 실행
    // 전에 Freeze됨 — 머티리얼 묶음 구독자가 붙는다, STD214·37.13절 2). 실패하면 호스트가 단계와
    // 오류를 Error로 남기고 이 객체가 알림(오류 이름은 부가 글)을 띄운다(STD215 — 셸은 계속 뜨고
    // Tryout은 에셋 없이 돈다).
    // scripts는 쿠킹에 쓸 Sparks 프로그램의 프로젝트 재료다(Tryout과 같다. 비면 스크립트 없음). 그
    // 프로그램의 목록은 원천이 넘길 때마다 다시 읽는다(ScriptRuntime 54.6절). 목록 경로를 만들지
    // 못하면 Error 뒤 스크립트 없이 시작한다.
    // plugins는 켜진 플러그인이다(셸의 목록 하나).
    void Start(config::ConfigContext* settings, graphics::Backend backend,
               const ProjectPluginSet& plugins, const ShellTryoutScripts& scripts) noexcept;

    // 원천 준비를 거둔다(실행 중이 아니면 무동작 — 셸 프레임 갱신, Tryout 프레임 앞).
    void Tick() noexcept;

    // 원천에 쿠킹할 준비 기록이 있는지다(셸 background update가 유휴 대기를 줄인다).
    bool HasPendingWork() const noexcept;

    bool IsRunning() const noexcept;

    // 실행 중인 원천이다(아니면 null — 저장하지 않은 편집본을 읽게 한다, 50.3절).
    EditorAssetSource* Source() noexcept;

private:
    // 시작 실패 알림을 띄운다(오류 이름은 부가 글).
    void NotifyStartFailed(ErrorCode error) noexcept;
    // scripts의 목록 경로를 scriptProgram_에 쓴다. 재료가 비었거나 실패하면 비운다.
    void NameScriptProgram(const ShellTryoutScripts& scripts) noexcept;

    Allocator& allocator_;
    ModuleLoader& modules_;
    EditorAssetSession& session_;
    TypeRegistry& types_;
    NamePool& names_;
    EditorNotifications& notifications_;
    StringBuilder<TryoutProgramFileBytes> scriptProgram_;
    EditorAssetSourceHost host_;
};

} // namespace rocks::editor
