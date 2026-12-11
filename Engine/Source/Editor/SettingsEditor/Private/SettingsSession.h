#pragma once

#include "SettingsCatalog.h"
#include "SettingsDocument.h"
#include "SettingsTarget.h"

#include <Config/ConfigContext.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/Transactions/TransactionListener.h>
#include <Inspector/InspectorDefaultsProvider.h>
#include <Inspector/InspectorEditGate.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Platform/File.h>
#include <SettingsEditor/SettingsSections.h>

namespace rocks::editor {

// 마지막 층 쓰기의 결과다(시험·알림용). error는 쓰기 실패(None이면 썼다 — 대리 값은 다음 Flush가
// config 값으로 되돌린다), shadowed는 더 강한 층에 가려진 필드 수, saveError는 사용자 파일 저장
// 실패(메모리 값은 남는다), writes는 세션이 한 층 쓰기 수(누적)다.
struct SettingsWriteReport {
    ErrorCode error = ErrorCode::None;
    uint32 shadowed = 0;
    ErrorCode saveError = ErrorCode::None;
    uint32 writes = 0;
};

// 설정 화면 세션이다(Docs/Design/RocksStrata 31장 STD130·STD132·STD135·STD138·STD139, 31.4 세부
// 3·4·7·9·10). 설정 패널들이 함께 쓰는 대리 객체 Registry·설정 문서·자기 EditDocuments·EditCommands
// (레벨 편집 기록과 따로)와 카탈로그·층 쓰기를 가진다.
//
// 흐름:
//   - Open이 절의 대리 객체를 config 값 사본으로 만든다(늦게 만들기).
//   - Inspector 편집은 Commands()로 대리 객체에 쓰이고, 기록부 통지(Finalized·UndoApplied·
//     RedoApplied, 내용이 바뀐 Canceled)마다 대리 값과 config 값의 맨 위 멤버를 compact JSON으로
//     견줘 다른 멤버를 대상 층(Editor Preferences: 사용자 층, Project Settings: 프로젝트 파일)에
//     쓴다. 비교 기반이라 같은 값은 다시 쓰지 않는다.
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

private:
    void OnTransactionEvent(const TransactionEvent& event) noexcept override;
    void OnConfigSynced(const config::SyncChanges& changes) noexcept;
    // 열린 대리 객체마다 config 값과 다른 맨 위 멤버를 대상 층에 쓴다.
    void WriteChanged() noexcept;
    void WriteProxy(const SettingsDocument::Proxy& proxy) noexcept;
    // proxy의 멤버 하나(tool 이름)를 대상 층에서 지우고 다시 읽기 대기에 둔다.
    Result<void> ClearMember(const SettingsDocument::Proxy& proxy, Guid member) noexcept;
    void QueueReload(TypeId type) noexcept;
    void Stop() noexcept;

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
};

} // namespace rocks::editor
