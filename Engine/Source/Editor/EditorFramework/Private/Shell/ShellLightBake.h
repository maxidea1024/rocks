#pragma once

#include "ShellBakeEditWatch.h"
#include "ShellLightBakeInputs.h"
#include "ShellPreviewPriority.h"

#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/AssetEditing/AssetWriteScope.h>
#include <Ignis/LightBakeRequest.h>
#include <Ignis/LightBakeSession.h>
#include <Progress/ProgressTypes.h>

namespace rocks {

namespace config {

class ConfigContext;

} // namespace config

} // namespace rocks

namespace rocks::editor {

class AssetEditing;
class EditorAssetSession;
class EditorLevelSession;
class EditorNotifications;
class ShellExtensions;
class ShellHostProfile;
class ShellLightingPreferences;
class ShellLightingResults;
class ShellTryoutState;

// Build Lighting을 지금 할 수 없는 까닭이다(메뉴 툴팁).
enum class LightBakeOffReason : uint8 {
    None,
    NoLevel,
    // 레벨을 저장할 수 없어서 결과를 연결할 수 없다.
    ReadOnlyLevel,
    Building,
    Tryout
};

// ShellLightBake가 쓰는 셸 재료다. 모두 ShellLightBake보다 오래 산다.
struct ShellLightBakeDesc {
    // 쓰기 잠금을 다른 프로세스가 쥐고 있을 때 다시 해 보는 간격이다.
    static constexpr uint32 DefaultLockRetryMilliseconds = 1000;

    ShellHostProfile* hostProfile = nullptr;
    EditorAssetSession* assets = nullptr;
    EditorLevelSession* levels = nullptr;
    const ShellTryoutState* tryout = nullptr;
    ShellLightingPreferences* preferences = nullptr;
    ShellLightingResults* results = nullptr;
    EditorNotifications* notifications = nullptr;
    // 지금 viewport의 카메라를 읽는다. 없으면 화면에 보이는 물체를 먼저 굽지 않는다.
    const ShellExtensions* extensions = nullptr;
    // 없으면(시험 셸) 설정 기본값으로 굽는다.
    config::ConfigContext* settings = nullptr;
    uint32 lockRetryMilliseconds = DefaultLockRetryMilliseconds;
    // 고친 뒤 이만큼 더 고치지 않으면 장면을 다시 읽는다.
    uint32 editDelayMilliseconds = DefaultLightBakeEditDelayMilliseconds;
    // worker의 명령줄 끝에 더 붙일 인자다(시험용).
    Span<const StringView> extraWorkerArguments{};
};

// 셸의 조명 굽기다(Docs/Design/Ignis 14.16.7절 — UE FStaticLightingManager). 열린 레벨을
// LightBakeSession으로 굽고, 끝나면 결과 목록과 알림에 옮긴다. 계산하는 동안에는 프로젝트의 쓰기
// 잠금을 쥐지 않고, 저장할 차례에 받는다. Tryout 중에는 저장을 미룬다. 굽는 중의 조명을 viewport에
// 보이고, 화면에 보이는 물체부터 굽게 한다(14.20.8절). 굽는 동안 레벨이나 에셋을 고치면 고친
// 장면으로 다시 굽는다(14.20.9절).
//
// 예(셸 RunWindows):
//   ShellLightBake lightBake(allocator, {...});
//   ... 메뉴: lightBake.Build();
//   ... 프레임마다: lightBake.Tick();
//   ... 레벨을 닫기 전: if (lightBake.WarnIfBuilding()) { return; }
//
// 부수면 돌던 굽기를 취소하고 worker가 끝나기를 기다린다. UI 스레드 전용이다.
class ShellLightBake {
public:
    ShellLightBake(Allocator& allocator, const ShellLightBakeDesc& desc) noexcept;
    ~ShellLightBake();

    ShellLightBake(const ShellLightBake&) = delete;
    ShellLightBake& operator=(const ShellLightBake&) = delete;

    // 에셋 창에서 끝나지 않은 편집이 있는 동안에는 고친 장면을 읽지 않는다. editing을 부수기 전에
    // null로 뗀다.
    void SetAssetEditing(const AssetEditing* editing) noexcept {
        edits_.SetAssetEditing(editing);
    }

    // 레벨 문서를 거치지 않고 편집 World를 바꿨다고 알린다(Sparks 스크립트를 다시 읽음). 굽는
    // 중이면 다음 Tick이 고친 장면을 읽는다.
    void NoteEdited() noexcept {
        edits_.NoteEdited();
    }

    LightBakeOffReason OffReason() const noexcept;

    // 열린 레벨의 조명을 굽는다. 고친 것을 따라가는 설정이면 검사만 하고 돌아오고, 아니면 장면을
    // 모으는 동안 막는다(진행 창이 보인다). OffReason이 None이 아니면 아무것도 하지 않는다. 실패는
    // 결과 목록과 알림에 나온다.
    void Build() noexcept;

    // 취소를 요청한다. 굽고 있지 않으면 아무것도 하지 않는다.
    void Cancel() noexcept;

    bool IsBuilding() const noexcept {
        return session_.IsRunning();
    }

    // 굽기의 상태와 마지막 보고를 본다.
    const LightBakeSession& Session() const noexcept {
        return session_;
    }

    // 굽는 중이면 레벨을 닫을 수 없다고 알리고 참을 돌려준다(UE
    // WarnIfLightingBuildIsCurrentlyRunning).
    bool WarnIfBuilding() noexcept;

    // 프레임마다 한 번 부른다. 고친 것을 알리고, 장면을 조금씩 읽거나 만든 결과를 조금씩 저장한다.
    void Tick() noexcept;

    // 끝난 굽기의 수다. 바뀌면 다시 구워야 할 물체를 다시 센다.
    uint32 FinishedCount() const noexcept {
        return finished_;
    }

    // 지금 굽기에서 먼저 굽게 한 물체다. 크게 보이는 것부터다.
    Span<const LightBakeKey> PreviewPriority() const noexcept {
        return priority_.Keys();
    }

    // 이번 굽기에서 그 목록을 보낸 횟수다. 고친 장면으로 다시 띄우면 목록이 같아도 다시 보낸다.
    uint32 PreviewPrioritySent() const noexcept {
        return prioritySent_;
    }

    // 마지막 굽기를 실패로 끝낸 진행 작업이다. 그 실패의 알림은 진행 표시가 낸다. 없으면
    // NoProgressTask다.
    ProgressTaskId FailedTask() const noexcept {
        return failedTask_;
    }

private:
    Result<void> StartSession() noexcept;
    // 저장할 차례에 쓰기 잠금을 받는다. 다른 프로세스가 쥐고 있으면 다음에 다시 하고, 그 밖의
    // 오류면 굽기를 실패로 끝낸다.
    void AcquireLock() noexcept;
    void FailToSave(ErrorCode error) noexcept;
    void Finish(const LightBakeOutcome& outcome) noexcept;
    void NotifyResult(const LightBakeOutcome& outcome) noexcept;
    // 고친 것을 따라갈지다.
    bool FollowsEdits() const noexcept;
    // 고친 것과 끝나지 않은 편집을 세션에 알린다.
    void NoteEdits() noexcept;
    // 다시 띄운 굽기의 우선순위를 처음부터 고르고, 고친 장면을 구울 수 없는 까닭을 보이거나 지운다.
    void ShowEditStatus() noexcept;
    void NotifyBlocked() noexcept;
    // 미리보기의 설정과 먼저 구울 물체를 세션에 옮긴다.
    void UpdatePreview() noexcept;

    Allocator& allocator_;
    ShellLightBakeDesc desc_;
    UniquePtr<ShellLightBakeInputs> inputs_;
    AssetWriteScope scope_;
    // 위의 둘을 가리키므로 먼저 부서진다.
    LightBakeSession session_;
    ShellPreviewPriority priority_;
    uint32 prioritySent_ = 0;
    ShellBakeEditWatch edits_;
    // 이 굽기에서 마지막으로 보인 편집의 상태다.
    LightBakeEditStatus editStatus_;
    uint64 nextLockAttempt_ = 0;
    uint32 finished_ = 0;
    ProgressTaskId failedTask_ = NoProgressTask;
    bool isLockWaitShown_ = false;
};

} // namespace rocks::editor
