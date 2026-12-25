#pragma once

#include "SettingsCatalog.h"
#include "SettingsDocument.h"
#include "SettingsTarget.h"

#include <Config/ConfigContext.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/Json.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/Transactions/TransactionListener.h>
#include <EditorBackend/InspectorDefaultsProvider.h>
#include <Inspector/InspectorEditGate.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Platform/File.h>
#include <SettingsEditor/SettingsSections.h>

namespace rocks::editor {

// 마지막 층 쓰기의 결과다(시험·알림용). error는 쓰기 실패(None이면 썼다 — 대리 값은 다음 Flush가
// config 값으로 되돌린다), shadowed는 더 강한 층에 가려진 필드 수, saveError는 사용자 파일 저장
// 실패(메모리 값은 남는다), writes는 세션이 한 층 쓰기 수(누적)다.
//
// 알림(31장 세부 14 c3)용 칸: type·container·branch·section은 쓴 절(branch·section은 config 등록을
// 빌린다 — 문맥 수명), shadowField·shadowLayer·shadowSource는 첫 가린 필드의 도구 이름·이긴 층·출처
// (shadowSource는 세션이 쥔 사본 — 다음 쓰기까지 유효), pendingRestarts는 쓰기 뒤 재시작 대기 수,
// restartAdded는 그 수가 이 쓰기로 늘었는지다. cleared는 지우기(되돌리기)였는지다.
struct SettingsWriteReport {
    ErrorCode error = ErrorCode::None;
    uint32 shadowed = 0;
    ErrorCode saveError = ErrorCode::None;
    uint32 writes = 0;
    TypeId type{};
    SettingsContainer container = SettingsContainer::ProjectSettings;
    StringView branch{};
    StringView section{};
    StringView shadowField{};
    config::ConfigLayer shadowLayer = config::ConfigLayer::CodeDefault;
    StringView shadowSource{};
    uint32 pendingRestarts = 0;
    bool restartAdded = false;
    bool cleared = false;
};

// 설정 화면 세션이다(Docs/Design/RocksStrata 31장 STD130·STD132·STD135·STD138·STD139, 31.4 세부
// 3·4·7·9·10). 설정 패널들이 함께 쓰는 대리 객체 Registry·설정 문서·자기 EditDocuments·EditCommands
// (레벨 편집 기록과 따로)와 카탈로그·층 쓰기를 가진다.
//
// 흐름:
//   - Open이 절의 대리 객체를 config 값 사본으로 만든다(늦게 만들기).
//   - Inspector 편집은 Commands()로 대리 객체에 쓰이고, 기록부 통지(Finalized·UndoApplied·
//     RedoApplied, 내용이 바뀐 Canceled)마다 대리 값과 기준 값의 맨 위 멤버를 compact JSON으로
//     견줘 다른 멤버를 대상 층(Editor Preferences: 사용자 층, Project Settings: 프로젝트 파일)에
//     쓴다. 기준은 그 절에 마지막으로 쓴 대리 값이고, 아직 쓰지 않았거나 다시 읽은 뒤면 config
//     값이다 — 더 강한 층에 가려지거나 재시작 대기인 멤버도 한 번만 쓰인다.
//   - 쓰기 실패·바깥 변경(OnSynced — 자기 쓰기 Sync 제외)은 다시 읽기 대기로 두고 Flush가 대리
//     값을 config 값으로 다시 읽고 편집 기록을 비운다(통지 중 Reset은 Busy라 Flush로 미룬다). 다시
//     읽기 대기 중의 확정 통지는 쓰지 않는다(바깥 값이 이긴다 — Warning).
//   - Differs·Reset(InspectorDefaultsProvider)은 대상 층의 그 멤버 값 유무·지우기다.
//
// 수명: config·types·files·overrides는 세션보다 오래 산다. types에는 SettingsSectionObject와 설정
// struct가 등록돼 있어야 한다(Strata는 로더 등록기, 시험은 자기 등록부). 소유 스레드 전용이다.
//
// 사용 예:
//   SettingsSession session(allocator, config, types, files, sections);
//   REQUIRE(session.Start());
//   auto proxy = session.Open(GeneratedType<PhysicsSettings>::Id());
//   ... Inspector가 session.Commands()·session.Document()로 편집, 프레임마다 session.Flush()
class SettingsSession final : public TransactionListener,
                              public InspectorDefaultsProvider,
                              public InspectorEditGate {
public:
    SettingsSession(Allocator& allocator, config::ConfigContext& config, TypeRegistry& types,
                    platform::FileSystem& files, const SettingsSections& overrides) noexcept;
    ~SettingsSession() noexcept override;

    SettingsSession(const SettingsSession&) = delete;
    SettingsSession& operator=(const SettingsSession&) = delete;

    // 대리 Registry·문서·명령을 만들고 쓸 층을 정하고 카탈로그를 짓는다. 오류: config Name pool
    // 없음 InvalidArgument, 이미 시작함 AlreadyExists, 할당·등록·구독 실패,
    // SettingsTarget::Prepare· SettingsCatalog::Build의 오류(그때 세션은 시작하지 않은 상태다 —
    // 다시 불러도 된다).
    Result<void> Start() noexcept;

    bool IsStarted() const noexcept {
        return document_ != nullptr;
    }

    // type 절의 대리 객체를 찾거나 만든다. 오류: 시작 전 InvalidArgument, 카탈로그에 없거나
    // available이 아님·config 값 없음 NotFound, SettingsDocument::Open의 오류(Warning을 남긴다).
    Result<ObjectHandle> Open(TypeId type) noexcept;

    // 연 type 절(대리 객체가 있는 절)의 지금 config 값을 Edit 용도 JSON으로 out에 읽는다(쓰기
    // 비교와 같은 내보내기 — self-test가 행 값과 견준다). 오류: 시작 전 NotReady, 열지 않은
    // 절·config 값 없음 NotFound, 내보내기 오류.
    Result<void> ExportConfigValue(TypeId type, JsonDocument& out) noexcept;

    // 다시 읽기 대기를 처리한다: 대기한 절의 대리 값을 config 값으로 다시 읽고 편집 기록을 비운 뒤
    // NoteUnrecorded로 문서 revision을 올린다. 기록부가 쉬지 않거나(통지 중·열린 Transaction)
    // 끌기가 열려 있으면 대기를 둔다(다음 Flush). 패널이 프레임마다 부른다.
    void Flush() noexcept;

    // 처리하지 않은 다시 읽기·기록 비우기가 남았는지다.
    bool HasPending() const noexcept {
        return !pendingReload_.IsEmpty() || clearHistory_;
    }

    // type 절의 필드를 모두 대상 층에서 지운다(Reset to Defaults — 기록 밖, 편집 기록을 비운다).
    // Editor Preferences는 UserConfig 멤버만 지운다. 오류: 열리지 않은 절 NotFound, 쓸 수 없는 절
    // PermissionDenied, SettingsTarget::Clear의 오류.
    Result<void> ResetSection(TypeId type) noexcept;

    // InspectorDefaultsProvider: target의 맨 위 멤버(path 두 번째 단계)가 대상 층에 값을
    // 가지는지다.
    bool Differs(ObjectHandle target, const PropertyPath& path) noexcept override;

    // InspectorDefaultsProvider: targets의 맨 위 멤버를 대상 층에서 지우고 다시 읽는다(기록 밖).
    Result<void> Reset(Span<const ObjectHandle> targets,
                       const PropertyPath& path) noexcept override;

    // InspectorEditGate(31.4 세부 6·14 c1): Editor Preferences의 UserConfig 아닌 맨 위 멤버(안쪽
    // 행 포함)는 읽기 전용과 "Not a user setting"이다. 출처 맨 위 층이 대상 층보다 강하면 쓸 수
    // 있고 안내는 "Overridden by {Layer} ({Source})"다.
    InspectorEditState EditState(ObjectHandle target, const PropertyPath& path) noexcept override;

    SettingsDocument& Document() const noexcept {
        return *document_;
    }

    EditDocuments& Documents() const noexcept {
        return *documents_;
    }

    EditCommands& Commands() const noexcept {
        return *commands_;
    }

    const SettingsCatalog& Catalog() const noexcept {
        return catalog_;
    }

    const SettingsTarget& Target() const noexcept {
        return target_;
    }

    const SettingsWriteReport& LastWrite() const noexcept {
        return last_;
    }

    // 층 쓰기·지우기 한 번이 끝날 때마다 부른다(31장 세부 14 c3 — 알림). 보고서는 LastWrite와 같다.
    using WrittenHandler = Delegate<void(const SettingsWriteReport&)>;

    // config 재시작 대기 수다(GetPendingRestarts — 읽기 실패는 Warning과 0, 절 머리가 보인다).
    uint32 CountPendingRestarts() noexcept;

    // 쓰기 결과 대리자를 단다(빈 대리자면 뗀다). 세션 수명 객체(SettingsNotices)가 단다.
    void SetOnWritten(WrittenHandler&& handler) noexcept {
        onWritten_ = Move(handler);
    }

private:
    void OnTransactionEvent(const TransactionEvent& event) noexcept override;
    void OnConfigSynced(const config::SyncChanges& changes) noexcept;
    // 열린 대리 객체마다 config 값과 다른 맨 위 멤버를 대상 층에 쓴다.
    void WriteChanged() noexcept;
    void WriteProxy(const SettingsDocument::Proxy& proxy) noexcept;
    // 쓰지 못한 편집을 버린다(31.4 세부 3): 대리 값을 다시 읽기 대기에 두고 실패를 보고한다
    // (FinishWrite — Fail 알림). 원인은 부른 쪽이 기록했다.
    void AbandonWrite(const SettingsDocument::Proxy& proxy, ErrorCode error) noexcept;
    // 자기 쓰기의 Sync에 같은 절의 바깥 변경이 함께 들어왔는지 본다: 이 편집이 고치지 않은 멤버의
    // config 값이 쓰기 전(configBefore)과 달라졌으면 그 절을 다시 읽기 대기에 둔다(31.4 세부 10).
    // written은 편집이 쓰거나 지우는 멤버 모두다(쓰기와 지우기가 나뉘어도 같다).
    void CheckOutsideChanges(const SettingsDocument::Proxy& proxy, const JsonDocument& configBefore,
                             Span<const StringView> written) noexcept;
    // proxy의 멤버 하나(tool 이름)를 대상 층에서 지우고 다시 읽기 대기에 둔다.
    Result<void> ClearMember(const SettingsDocument::Proxy& proxy, Guid member) noexcept;
    void QueueReload(TypeId type) noexcept;
    void Stop() noexcept;
    // 층 쓰기·지우기 한 번을 마무리한다: 보고서를 채우고(가린 필드는 fields 중 첫 것) OnWritten을
    // 부른다. restartsBefore는 쓰기 전 재시작 대기 수다.
    void FinishWrite(const SettingsDocument::Proxy& proxy, ErrorCode error,
                     const SettingsWriteResult& result, Span<const StringView> fields,
                     uint32 restartsBefore, bool cleared) noexcept;

    Allocator& allocator_;
    config::ConfigContext& config_;
    TypeRegistry& types_;
    const SettingsSections& overrides_;
    SettingsTarget target_;
    SettingsCatalog catalog_;
    UniquePtr<ObjectRegistry> objects_;
    UniquePtr<SettingsDocument> document_;
    UniquePtr<EditDocuments> documents_;
    UniquePtr<EditCommands> commands_;
    DelegateHandle synced_{};
    bool listening_ = false;
    // 층 쓰기 중이다(그 Sync의 자기 절 변경은 바깥 변경이 아니다).
    bool writing_ = false;
    TypeId writingType_{};
    Array<TypeId> pendingReload_;
    bool clearHistory_ = false;
    SettingsWriteReport last_{};
    // last_.shadowSource의 사본이다(config 출처 view는 다음 Sync까지라 쥔다).
    String shadowSource_;
    // 절마다 마지막으로 층에 반영한 대리 값의 compact JSON이다(31.4 세부 14 c3). 다음 쓰기는 config
    // 값이 아니라 이것과 견준다 — 가려진 필드·재시작 대기 필드는 config 값이 그대로라 config와
    // 견주면 다른 필드를 쓸 때마다 다시 쓰고 다시 알린다. 다시 읽기(Flush)가 그 절의 것을 지운다
    // (그때부터 config 값이 기준이다).
    struct Baseline {
        TypeId type{};
        String json;
    };

    const String* FindBaseline(TypeId type) const noexcept;
    void SetBaseline(TypeId type, const JsonDocument& value) noexcept;
    void DropBaseline(TypeId type) noexcept;

    Array<Baseline> baselines_;
    WrittenHandler onWritten_{};
};

} // namespace rocks::editor
