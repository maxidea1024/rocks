#pragma once

#include <Base/Types.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorAssetSource/EditorSourceTypeUpdater.h>
#include <ScriptLevelHooks/ScriptCookScripts.h>

namespace rocks {

class AssetIndex;
class ProjectLayout;
class ProjectPluginSet;
class ScriptBridgeCatalog;
class ScriptClassCookSource;
class ScriptProgram;
class TypeRegistry;

namespace config {
class ConfigContext;
} // namespace config

// 시작 재료다. 가리키는 것은 모두 빌림이고 EditorSourceScripts보다 오래 산다(문자열은 복사한다).
struct EditorSourceScriptsDesc {
    // 원천 전용 TypeRegistry다(Sparks 클래스와 임시 Registry binder가 여기 걸린다).
    TypeRegistry* types = nullptr;
    // 프로그램 목록 파일(`Program.sparkprogram.json`)의 경로다.
    StringView programFile{};
    // 태그·입력 액션 사전을 읽을 프로젝트 배치다(엔진·프로젝트·켜진 플러그인의 설정 폴더).
    const ProjectLayout* layout = nullptr;
    const ProjectPluginSet* plugins = nullptr;
    // 링크가 보는 설정 문맥이다.
    config::ConfigContext* settings = nullptr;
    // 플러그인 모듈이 올린 bridge 목록이다(ScriptRuntime 59장). null이면 엔진 bridge만 쓴다.
    const ScriptBridgeCatalog* catalog = nullptr;
    // 클래스 쿠킹 공급을 처리기에 걸고(null이면) 떼는 함수다.
    void (*setClassSource)(void* state, const ScriptClassCookSource* source) noexcept = nullptr;
    void* state = nullptr;
};

// 에디터 에셋 원천이 쓰는 Sparks 프로그램이다(Docs/Design/ScriptRuntime/54-EI11.ko.md 54.6절
// 11b-D3). 원천이 쿠킹 일을 넘기기 직전에 UpdateTypes를 부르면 목록 파일을 다시 읽어, 바뀌었으면
// 프로그램을 새로 세우고 원천 TypeRegistry의 Sparks 클래스와 binder를 바꾼다.
//
// 사용 예(EditorAssetSourceHost):
//   EditorSourceScripts scripts(allocator);
//   if (auto ready = scripts.Initialize(desc); !ready) { return ready; }
//   sourceConfig.typeUpdater = &scripts;
//   ... 원천을 놓은 뒤 ...
//   (void)scripts.Close();
//
// 스레드: 만든 스레드(원천 소유 스레드) 전용이다. 쿠킹이 도는 동안에는 부르지 않는다.
class EditorSourceScripts final : public EditorSourceTypeUpdater {
public:
    explicit EditorSourceScripts(Allocator& allocator) noexcept;
    // 연 프로그램이 있으면 닫는다. 닫지 못하면 Fatal이다(ScriptCookScripts 소멸 규칙).
    ~EditorSourceScripts();
    EditorSourceScripts(const EditorSourceScripts&) = delete;
    EditorSourceScripts& operator=(const EditorSourceScripts&) = delete;

    // 재료를 받는다(프로그램은 첫 UpdateTypes가 연다). 오류: 할당 실패.
    Result<void> Initialize(const EditorSourceScriptsDesc& desc) noexcept;

    // 목록이 없으면 프로그램 없이 성공이다. 목록이나 모듈을 읽을 수 없으면 Warning을 남기고 앞
    // 프로그램을 유지한다. 오류: 앞 프로그램을 닫지 못함(Busy), binder가 이미 걸려 있음
    // (AlreadyExists), 할당 실패.
    Result<bool> UpdateTypes(const AssetIndex& index, uint64 prepareThread) noexcept override;

    // 프로그램을 닫고 처리기에서 공급을 뗀다. 실패하면 다시 부를 수 있다(ScriptCookScripts::Close).
    Result<void> Close() noexcept;

    // 세운 재료다(프로그램이 없으면 null — 시험·진단).
    const ScriptCookScripts* Scripts() const noexcept {
        return scripts_.Get();
    }

private:
    // 목록 파일을 읽은 결과다.
    enum class ListRead : uint8 {
        Missing,
        Unreadable,
        Read
    };

    // 목록 파일을 읽어 hash를 채운다(읽을 수 없으면 Warning 한 번). 오류: 할당 실패.
    Result<ListRead> ReadList(ContentHash& hash) noexcept;
    // 프로그램을 읽는다. 읽을 수 없으면 Warning 뒤 null이다. 오류: 할당 실패.
    Result<UniquePtr<ScriptProgram>> LoadProgram(const ContentHash& hash) noexcept;
    // 앞 프로그램을 닫고 program을 세운다.
    Result<void> Replace(UniquePtr<ScriptProgram> program, const ContentHash& hash,
                         const AssetIndex& index) noexcept;

    Allocator& allocator_;
    EditorSourceScriptsDesc desc_{};
    String programFile_;
    UniquePtr<ScriptCookScripts> scripts_;
    // scripts_가 연 목록의 해시와, 에셋 답을 마지막으로 맞춘 색인 판이다(scripts_가 있을 때만).
    ContentHash openHash_{};
    uint64 indexRevision_ = 0;
    // scripts_를 닫다가 실패했다(다음 일에서 먼저 닫는다).
    bool closing_ = false;
    // 목록이 없다고 알렸는지, 읽을 수 없다고 알렸는지다(상태가 바뀔 때만 기록한다).
    bool missingReported_ = false;
    bool unreadableReported_ = false;
    // 읽을 수 없는 프로그램이라고 알린 목록의 해시다(refused_가 참일 때만). 내용이
    // 잘못된 것(CorruptData·Unsupported)이 아니면 refusedForGood_가 거짓이라 다음 일에서 다시
    // 읽는다.
    ContentHash refusedHash_{};
    bool refused_ = false;
    bool refusedForGood_ = false;
};

} // namespace rocks
