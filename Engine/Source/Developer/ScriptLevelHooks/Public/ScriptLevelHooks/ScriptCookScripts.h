#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <ScriptGame/ScriptAssetUses.h>
#include <ScriptGame/ScriptProgramHost.h>
#include <ScriptGame/ScriptRegistryBinder.h>
#include <ScriptLevelHooks/ScriptAssetIndexLookup.h>
#include <ScriptLevelHooks/ScriptClassKeys.h>

// asset-cook의 Sparks 재료다(Docs/Design/ScriptRuntime/38-EI6f3b.ko.md 32.129절 b2-D7·R1 — 32.124절
// lp8-D2).
namespace rocks {

class AssetIndex;
class ObjectRegistry;
class ProjectPluginSet;
class ScriptProgram;
class TypeRegistry;

namespace config {
class ConfigContext;
} // namespace config

namespace input {
class ActionNameDictionary;
} // namespace input

namespace tags {
class TagDictionary;
} // namespace tags

// 쿠킹 동안 Sparks 프로그램을 "등록만, 실행 없음"으로 세운다: 셸과 같은 원천의 태그·액션 사전,
// 프로그램 host(에셋 manager 없이 저작 색인으로 답하는 편집 모드 — 51장 ea-D6), 그 session을 한 번
// 묶는 anchor Registry(클래스 등록은 여기서 한 번 — 본문마다의 합류는 등록하지 않는다), 쿠킹
// TypeRegistry에 건 임시 Registry binder(54-EI11.ko.md 54.3절), 클래스 키 공급.
//
// 사용 예(asset-cook 명령 호스트):
//   ScriptCookScripts scripts(allocator);
//   if (auto started = scripts.Start(programFile, layout.EngineDirectory(),
//                                    layout.ConfigDirectory(), index, types, settings);
//       !started) {
//       return started;                 // 할당·binder 걸기 실패
//   }
//   levelProcessor.SetScriptClassCookSource(scripts.KeySource());
//   prefabProcessor.SetScriptClassCookSource(scripts.KeySource());
//   ... CookProject ...
//   levelProcessor.SetScriptClassCookSource(nullptr);
//   prefabProcessor.SetScriptClassCookSource(nullptr);
//   // scripts 소멸: binder → 키 → anchor Shutdown → 묶음 해제 → host Close
//
// 수명: index·types·settings는 이 객체보다 오래 산다. 만든 스레드 전용이다. 다만 쿠킹이 다른
// 스레드에서 돌면(에디터 에셋 원천의 준비 스레드) 그 스레드를 SetBindThread로 정하고, 쿠킹하는 동안
// 만든 스레드는 이 객체를 만지지 않는다.
class ROCKS_SCRIPTLEVELHOOKS_API ScriptCookScripts final {
public:
    explicit ScriptCookScripts(Allocator& allocator) noexcept;
    ~ScriptCookScripts();

    ScriptCookScripts(const ScriptCookScripts&) = delete;
    ScriptCookScripts& operator=(const ScriptCookScripts&) = delete;

    // 플러그인 모듈이 올린 bridge 목록을 준다(ScriptRuntime 59장 — 모듈 로더의 호스트 서비스).
    // Start 전에 부르고, catalog는 이 객체보다 오래 산다. 주지 않으면 플러그인의 host 정의 함수를
    // 쓰는 프로그램의 링크가 거부된다.
    void SetBridgeCatalog(const ScriptBridgeCatalog* catalog) noexcept {
        catalog_ = catalog;
    }

    // 사전 → host Open(programFile, 목록 없음은 실패) → anchor 묶기 → binder 걸기 → 키 공급
    // 순이다. 사전 실패는 Error이고 그 사전 없이 잇는다(그 리터럴을 쓰는 모듈은 링크가 거부된다).
    // 에셋 리터럴의 경로와 타입은 index가 답한다. host 열기·anchor 묶기 실패는 원인 Error이고
    // binder는 host 없이 건다 — 그 프로그램의 Sparks 클래스가 든 레벨·prefab만 모르는 형으로
    // 쿠킹에 실패한다. 오류(명령 실패): 두 번째 Start WrongContext, 할당 실패, types에 다른
    // binder가 걸려 있음 AlreadyExists — 그때는 만든 것을 되돌린다.
    // plugins는 도구 문맥으로 해석한 켜진 플러그인이다(셸의 사전과 같은 소스 — 호출 동안만 쓴다).
    Result<void> Start(StringView programFile, StringView engineDirectory,
                       StringView projectConfigDirectory, const ProjectPluginSet& plugins,
                       const AssetIndex& index, TypeRegistry& types,
                       config::ConfigContext* settings) noexcept;

    // 이미 읽은 program으로 시작한다(에디터 에셋 원천 — 54.6절 11b-D3: 새 프로그램을 읽을 수 있는지
    // 먼저 보고 옛 것을 닫는다). programFile은 로그에 적는 경로다. 그 밖은 Start와 같다.
    Result<void> StartLoaded(UniquePtr<ScriptProgram> program, StringView programFile,
                             StringView engineDirectory, StringView projectConfigDirectory,
                             const ProjectPluginSet& plugins, const AssetIndex& index,
                             TypeRegistry& types, config::ConfigContext* settings) noexcept;

    // 임시 Registry를 묶을 스레드를 정한다(ScriptRegistryBinder::SetBindThread). 오류: Start 전
    // WrongContext, 묶인 Registry가 있으면 InvalidArgument.
    Result<void> SetBindThread(uint64 thread) noexcept;

    // 프로그램의 에셋 리터럴이 가리키는 에셋(id·타입)이 시작할 때와 달라졌는지다. 참이면 닫고 새로
    // 시작해야 새 답으로 링크된다. 링크가 거부된 프로그램도 답한다(에셋이 생기면 참이다). 열지
    // 못했으면 거짓이다. index를 읽는다. 오류: 할당 실패.
    Result<bool> AssetAnswersChanged() const noexcept;

    // 만든 것을 놓는다(소멸도 부른다). 먼저 KeySource를 처리기에서 뗀다. 성공한 뒤에는 다시
    // 시작하지 않는다. 오류: 묶인 임시 Registry가 있으면 Busy이고 아무것도 바꾸지 않는다. 등록
    // 해제 실패(Busy — 타입을 누가 쥐고 있다)는 binder와 키만 없어진 채 남으므로 다시 부른다. 닫지
    // 못한 채 소멸하면 Fatal이다.
    //
    // 사용 예:
    //   prefabProcessor.SetScriptClassCookSource(nullptr);
    //   if (auto closed = scripts.Close(); !closed) { /* 다음 일에서 다시 */ }
    Result<void> Close() noexcept;

    // 쿠킹 결과에 실을 프로그램들(뺀 코드마다 하나 — ScriptCookPrograms)이 쓰는 에셋을 모은다.
    // 성공한 Start 뒤 한 번 부른다. 레벨의 상주 에셋은 모든 프로그램을 합친 것이고(서버만 쓰는
    // 에셋도 서버 레벨에 있어야 한다), ProgramAssets는 모든 에셋 리터럴이다. programs는 이 객체보다
    // 오래 산다. 오류(명령 실패 — reason에 영어 한 줄): 리터럴의 경로가 색인에 없음 NotFound(모듈과
    // 경로를 적는다), Start 전이거나 두 번째 WrongContext. 할당 실패(reason 없음).
    //
    // 사용 예:
    //   const ScriptProgram* const shipped[] = {&programs.Program(0)};
    //   if (auto added = scripts.AddPrograms(shipped, reason); !added) { return added; }
    //   request.scriptProgramAssets = scripts.ProgramAssets();
    Result<void> AddPrograms(Span<const ScriptProgram* const> programs,
                             StringBuilderBase& reason) noexcept;

    // AddPrograms가 모은 에셋(Guid 순, 중복 없음)이다. 이 객체가 소유한다.
    Span<const AssetId> ProgramAssets() const noexcept {
        return programAssets_.View();
    }

    // 클래스 키 공급이다(프로그램이 열리지 않았으면 null).
    const ScriptClassCookSource* KeySource() const noexcept;

    // 건 binder다(Start 전이면 null — 시험·진단).
    const ScriptRegistryBinder* Binder() const noexcept {
        return binder_.Get();
    }

    // anchor에 묶인 프로그램 host다(열기·묶기에 실패했으면 null — 시험·진단).
    const ScriptProgramHost* Host() const noexcept {
        return host_.Get();
    }

private:
    // 사전 둘을 빌드한다(실패는 Error 뒤 그 사전 없음). 오류: 할당 실패.
    Result<void> BuildDictionaries(StringView engineDirectory, StringView projectConfigDirectory,
                                   const ProjectPluginSet& plugins) noexcept;
    // 두 시작의 본문이다(program이 비면 programFile을 읽는다).
    Result<void> Begin(UniquePtr<ScriptProgram> program, bool loaded, StringView programFile,
                       StringView engineDirectory, StringView projectConfigDirectory,
                       const ProjectPluginSet& plugins, const AssetIndex& index,
                       TypeRegistry& types, config::ConfigContext* settings) noexcept;
    // host를 열고 anchor에 묶는다(실패는 Error 뒤 host 없음). 오류: 할당 실패.
    Result<void> OpenProgram(UniquePtr<ScriptProgram> program, bool loaded, StringView programFile,
                             TypeRegistry& types, config::ConfigContext* settings) noexcept;

    // 에셋 리터럴 경로 하나의 답이다(찾지 못했으면 빈 id·타입).
    struct AssetAnswer {
        explicit AssetAnswer(Allocator& allocator) noexcept : path(allocator) {
        }

        String path;
        AssetId asset{};
        TypeId type{};
    };

    // path의 지금 답을 구한다. 오류: 할당 실패.
    Result<void> Ask(StringView path, AssetId& asset, TypeId& type) const noexcept;
    // program의 에셋 리터럴 경로와 지금 답을 모은다. 오류: 할당 실패.
    Result<void> CollectAnswers(const ScriptProgram& program) noexcept;

    Allocator& allocator_;
    bool started_ = false;
    // host의 bridge가 빌리므로 host_보다 먼저 만들어 나중에 놓는다.
    UniquePtr<ScriptAssetIndexLookup> assets_;
    UniquePtr<tags::TagDictionary> tags_;
    UniquePtr<input::ActionNameDictionary> actions_;
    UniquePtr<ObjectRegistry> anchor_;
    const ScriptBridgeCatalog* catalog_ = nullptr;
    UniquePtr<ScriptProgramHost> host_;
    // host_가 anchor에 묶여 링크됐는지다(거짓이면 묶기 실패를 되돌리지 못해 쥐고만 있는 host —
    // binder·키에 주지 않는다).
    bool linked_ = false;
    UniquePtr<ScriptRegistryBinder> binder_;
    UniquePtr<ScriptClassKeys> keys_;
    // 실을 프로그램마다의 쓰임이다(keys_가 가리킨다).
    Array<UniquePtr<ScriptAssetUses>> programUses_;
    Array<AssetId> programAssets_;
    // 연 프로그램의 에셋 리터럴 답이다(AssetAnswersChanged).
    Array<AssetAnswer> answers_;
};

} // namespace rocks
