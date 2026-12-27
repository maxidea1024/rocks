#pragma once

#include <AssetDatabase/EditorPackageStamp.h>
#include <AudioAssets/Modulation/ControlMixData.h>
#include <AudioAssets/Modulation/ControlModulatorData.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>
#include <Object/EditObjects.h>

namespace rocks {

class AudioEngineSubsystem;
class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

class EditorAssetSession;
class EditorNotifications;
class ShellExtensions;
class SoundPreviewPlayer;
class TryoutAudio;

// 에디터에서 컨트롤 믹스를 켜고 끈다(Docs/Design/AudioSystem 3.60c.4절 — UE USoundControlBusMix의
// CallInEditor 함수). 미리듣기 엔진과 도는 Tryout 엔진에 함께 건다. 켠 믹스, 버스, 생성기, Patch를
// 고치면 도는 값도 바뀐다. 편집기 창을 닫아도 켠 믹스는 남는다.
//
// 사용 예(기능 모듈):
//   EditorControlMixes mixes(allocator);
//   mixes.Attach({.extensions = extensions, .notifications = notifications,
//                 .player = player, .tryout = tryout});
//   mixes.Activate(mixId);    // 편집기 창의 Activate Mix
//   mixes.Tick();             // 셸 프레임마다, player.Tick()보다 먼저
//   mixes.CloseSession();     // 셸이 떨어지기 직전, player.CloseSession()보다 먼저
//
// 명령의 실패는 이 클래스가 셸 알림으로도 띄운다. UI 스레드 전용이다.
class EditorControlMixes final : private EditObserver {
public:
    // 셸 재료다(Detach까지 산다).
    struct Shell {
        ShellExtensions& extensions;
        EditorNotifications& notifications;
        SoundPreviewPlayer& player;
        TryoutAudio& tryout;
    };

    explicit EditorControlMixes(Allocator& allocator) noexcept;
    ~EditorControlMixes() noexcept;

    EditorControlMixes(const EditorControlMixes&) = delete;
    EditorControlMixes& operator=(const EditorControlMixes&) = delete;

    void Attach(const Shell& shell) noexcept;
    void Detach() noexcept;

    // 지금 값(저장하지 않은 편집 포함)으로 켠다. 이미 켜져 있으면 값을 다시 읽는다. 미리듣기
    // 엔진이 없으면 만든다. 한쪽 엔진에서 실패해도 다른 쪽에는 건다. 오류: 열린 에셋 세션이나
    // 출력 장치가 없음 NotReady, 스냅숏 만들기의 오류, CapacityExceeded.
    Result<void> Activate(AssetId mix) noexcept;
    // 단계의 release로 끈다.
    void Deactivate(AssetId mix) noexcept;
    // 게임이 켠 믹스와 전역 버스 값까지 모두 끈다.
    void DeactivateAll() noexcept;
    // 다른 믹스를 모두 끄고 이것을 켠다.
    Result<void> Solo(AssetId mix) noexcept;

    // 어느 엔진에서든 켜져 있는지다.
    bool IsActive(AssetId mix) const noexcept;
    // 믹스의 이름이다(SoundPreviewPlayer::NameOf와 같다).
    Text NameOf(AssetId mix) const noexcept;

    // 밀린 편집을 두 엔진에 반영한다.
    void Tick() noexcept;
    // 반영할 편집이 남았는지다.
    bool NeedsFrames() const noexcept {
        return !edited_.IsEmpty();
    }

    // 에셋 세션이 부서지기 전에 부른다. 관찰을 그만두고 반영 기록을 버린다. 켠 믹스는 엔진과 함께
    // 사라진다.
    void CloseSession() noexcept;

private:
    using Command = Delegate<Result<void>(AudioEngineSubsystem&)>;

    // 엔진에 값을 넣은 에셋 하나다.
    struct Applied {
        // 넣을 때의 패키지 상태다. 저장하지 않은 편집을 버리거나 디스크에서 다시 읽으면 달라진다.
        EditorPackageStamp stamp{};
        // ControlMix인지다(아니면 모듈레이터).
        bool mix = false;
        // 반영 실패를 기록했다. 성공하면 지운다.
        bool warned = false;
        // 엔진이 잠깐 명령을 받지 못해 이어서 실패한 횟수다. 0이 아니고 MaxRetries보다 작으면 다음
        // Tick이 다시 한다.
        uint32 retries = 0;
    };

    // 이만큼 이어서 실패하면 잠깐이 아니다(바꿔 둘 자리가 다 찬 Tryout 등).
    static constexpr uint32 MaxRetries = 8;

    void OnBeforeEdit(const EditBatch& batch) noexcept override;
    void OnAfterEdit(const EditBatch& batch) noexcept override;
    void OnEditCancelled(const EditBatch& batch) noexcept override;
    void OnUndoApplied(const EditBatch& batch) noexcept override;

    // 열린 에셋 세션이다(없으면 null).
    EditorAssetSession* Session() const noexcept;
    // 세션의 편집을 듣는다. 이미 듣고 있으면 할 일이 없다.
    void Observe(EditorPackageSet& packages) noexcept;
    void NoteEdited(AssetId id) noexcept;
    void NoteEdited(const EditBatch& batch) noexcept;

    Result<void> Start(AssetId mix, bool solo) noexcept;
    // 도는 Tryout 엔진에 명령을 낸다. 도는 세션이 없으면 성공이다.
    Result<void> RunInTryout(const Command& command) noexcept;
    // Tryout이 시작하면 저장하지 않은 모듈레이터 값을 건다. 쿠킹은 저장된 파일을 읽는다.
    void OnTryoutStarted(AudioEngineSubsystem& audio) noexcept;

    void Reflect(EditorPackageSet& packages, AssetId id) noexcept;
    // retry는 엔진이 명령을 받지 못한 실패인지다. 스냅숏을 만들지 못한 실패는 다시 해도 같다.
    Result<void> ReflectMix(EditorPackageSet& packages, AssetId id, bool& retry) noexcept;
    Result<void> ReflectModulator(EditorPackageSet& packages, AssetId id, bool& retry) noexcept;
    // 에셋이 없어졌다. 믹스는 끄고 바꿔 둔 모듈레이터는 푼다.
    void HandleRemoved(AssetId id, bool mix) noexcept;

    Applied* FindApplied(AssetId id) noexcept;
    void Remember(const EditorPackageSet& packages, AssetId id, const Applied& state) noexcept;
    void Forget(AssetId id) noexcept;
    // title은 {Name}(에셋 이름) 하나를 쓰는 제목이다.
    void NotifyFailed(AssetId mix, TextLiteral title, ErrorCode error) noexcept;

    Allocator& allocator_;
    ShellExtensions* extensions_ = nullptr;
    EditorNotifications* notifications_ = nullptr;
    SoundPreviewPlayer* player_ = nullptr;
    TryoutAudio* tryout_ = nullptr;
    ObjectRegistry* registry_ = nullptr;
    EditorPackageSet* packages_ = nullptr;
    EditObservers* observers_ = nullptr;
    // 지난 Tick 뒤에 고친 패키지다(겹치지 않는다).
    Array<AssetId> edited_;
    Array<Applied> applied_;
};

} // namespace rocks::editor
