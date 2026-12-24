#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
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
// 수명: index·types·settings는 이 객체보다 오래 산다. 만든 스레드(쿠킹 주 스레드) 전용이다.
class ROCKS_SCRIPTLEVELHOOKS_API ScriptCookScripts final {
public:
    explicit ScriptCookScripts(Allocator& allocator) noexcept;
    ~ScriptCookScripts();

    ScriptCookScripts(const ScriptCookScripts&) = delete;
    ScriptCookScripts& operator=(const ScriptCookScripts&) = delete;

    // 사전 → host Open(programFile, 목록 없음은 실패) → anchor 묶기 → binder 걸기 → 키 공급
    // 순이다. 사전 실패는 Error이고 그 사전 없이 잇는다(그 리터럴을 쓰는 모듈은 링크가 거부된다).
    // 에셋 리터럴의 경로와 타입은 index가 답한다. host 열기·anchor 묶기 실패는 원인 Error이고
    // binder는 host 없이 건다 — 그 프로그램의 Sparks 클래스가 든 레벨·prefab만 모르는 형으로
    // 쿠킹에 실패한다. 오류(명령 실패): 두 번째 Start WrongContext, 할당 실패, types에 다른
    // binder가 걸려 있음 AlreadyExists — 그때는 만든 것을 되돌린다.
    Result<void> Start(StringView programFile, StringView engineDirectory,
                       StringView projectConfigDirectory, const AssetIndex& index,
                       TypeRegistry& types, config::ConfigContext* settings) noexcept;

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
    Result<void> BuildDictionaries(StringView engineDirectory,
                                   StringView projectConfigDirectory) noexcept;
    // host를 열고 anchor에 묶는다(실패는 Error 뒤 host 없음). 오류: 할당 실패.
    Result<void> OpenProgram(StringView programFile, TypeRegistry& types,
                             config::ConfigContext* settings) noexcept;
    // 만든 것을 소멸 순서로 놓는다.
    void Stop() noexcept;

    Allocator& allocator_;
    bool started_ = false;
    // host의 bridge가 빌리므로 host_보다 먼저 만들어 나중에 놓는다.
    UniquePtr<ScriptAssetIndexLookup> assets_;
    UniquePtr<tags::TagDictionary> tags_;
    UniquePtr<input::ActionNameDictionary> actions_;
    UniquePtr<ObjectRegistry> anchor_;
    UniquePtr<ScriptProgramHost> host_;
    // host_가 anchor에 묶여 링크됐는지다(거짓이면 묶기 실패를 되돌리지 못해 쥐고만 있는 host —
    // binder·키에 주지 않는다).
    bool linked_ = false;
    UniquePtr<ScriptRegistryBinder> binder_;
    UniquePtr<ScriptClassKeys> keys_;
    // 실을 프로그램마다의 쓰임이다(keys_가 가리킨다).
    Array<UniquePtr<ScriptAssetUses>> programUses_;
    Array<AssetId> programAssets_;
};

} // namespace rocks
