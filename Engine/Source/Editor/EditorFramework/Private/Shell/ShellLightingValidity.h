#pragma once

#include <Base/Types.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>

namespace rocks {

class Allocator;
class IgnisValidityProvider;
class LightingValidityProvider;
class World;
struct TargetProfile;

} // namespace rocks

namespace rocks::editor {

class EditorAssetSession;
class ShellHostProfile;

// 셸의 구운 조명 유효성 판정이다(Docs/Design/Ignis 14.9.10절 IG4b3). 셸 에셋 세션의 패키지 집합으로
// IgnisValidityProvider를 만들어 프로세스 hook에 걸고, 프레임마다 갱신해 편집 World의 조명
// 등록부가 낡은 라이트맵을 알아보게 한다. 에셋 원천(ShellAssetSource)이 돌지 않아도 건다. Tryout
// World는 시작할 때의 답을 끝까지 쓰므로 갱신하지 않는다(결정 IGD76).
//
// RunWindows가 에셋 재료(ShellAssets) 뒤, 레벨 재료보다 먼저 만든다 — 편집 World·Tryout Engine이
// 먼저 부서지고, hook은 에셋 세션이 닫히기 전에 풀린다.
//
// 사용 예:
//   ShellLightingValidity validity(allocator);
//   validity.Start(assets.Session(), &hostProfile);
//   ... 프레임 갱신마다 validity.Tick() ...
//   ... 편집 World의 프레임 끝 갱신 뒤, 장면 프레임 앞에 validity.UpdateWorld(world) ...
//
// 수명: allocator와 Start에 준 세션과 호스트 프로필은 이 객체보다 오래 산다. 스레드: UI 스레드
// 전용이다.
class ShellLightingValidity {
public:
    explicit ShellLightingValidity(Allocator& allocator) noexcept;
    // 걸었으면 이전 hook으로 되돌린다.
    ~ShellLightingValidity();

    ShellLightingValidity(const ShellLightingValidity&) = delete;
    ShellLightingValidity& operator=(const ShellLightingValidity&) = delete;

    // hook을 건다. 세션이 열리지 않았거나 이미 걸었으면 아무 일도 하지 않는다. 할당에 실패하면
    // Error를 남기고 판정 없이 계속한다(구운 결과를 모두 유효로 본다).
    //
    // LOD 그룹이 있는 메시를 처음 볼 때 hostProfile로 프로필을 한 번 읽어 둔다(보정이 굽기 LOD의
    // 모양을 바꾼다). 화면의 메시도 편집기가 시작할 때의 프로필로 쿠킹하므로 설정 파일을 고친
    // 뒤에는 편집기를 다시 시작해야 둘이 함께 바뀐다. 조명 굽기는 그때의 파일을 읽으므로, 파일을
    // 고치고 다시 시작하지 않은 채 구우면 보정이 달라진 메시의 결과가 낡은 것으로 보인다. null이면
    // 보정이 없는 것으로 본다.
    void Start(EditorAssetSession& session, ShellHostProfile* hostProfile) noexcept;

    // 달라진 에셋을 정한 수만큼 다시 읽는다(걸지 않았으면 무동작).
    void Tick() noexcept;

    // 편집 World 등록부의 UpdateValidity를 부른다. editingWorld가 null이거나 등록부가 없거나 hook을
    // 걸지 않았으면 할 일이 없다. 실패하면 Warning을 남기고 다음 프레임에 다시 본다(연속 실패는 한
    // 번만 알린다).
    void UpdateWorld(World* editingWorld) noexcept;

    // 읽을 에셋이 남았거나, 마지막 UpdateWorld 때 등록부가 조명 자료를 기다렸는지다(셸 background
    // update가 유휴 대기를 줄인다). 옛 판을 쥔 곳이 놓지 않으면 끝없이 기다리므로
    // MaxDrainingUpdates번을 넘긴 기다림은 세지 않는다.
    bool HasPendingWork() const noexcept;

    // 다시 구운 자료의 옛 판이 내려가기를 기다리며 유휴를 미루는 최대 UpdateWorld 수다.
    static constexpr uint32 MaxDrainingUpdates = 600;

    // 판정이 쓰는 호스트 프로필이다. 처음 부를 때 읽고, 읽은 뒤에는 늘 같은 값이다. 설정이 잘못되어
    // 읽지 못하면 그 오류를 계속 돌려준다. 잠깐의 실패(IgnisValidityProvider::IsPassingFailure)면
    // ProfileRetryTicks번의 Tick 뒤에 부를 때 다시 읽고, MaxProfileReads번 실패하면 NotReady로
    // 굳는다. Start에 null을 주었으면 NotReady다.
    Result<const TargetProfile*> HostProfile() noexcept;

    static constexpr uint32 ProfileRetryTicks = 30;
    static constexpr uint32 MaxProfileReads = 10;

    // 건 판정이다. 걸지 않았으면 null이다.
    IgnisValidityProvider* Provider() const noexcept {
        return provider_.Get();
    }

    bool IsStarted() const noexcept {
        return static_cast<bool>(provider_);
    }

private:
    // 호스트 프로필을 읽어 profile_에 둔다.
    Result<void> ReadProfile() noexcept;

    Allocator& allocator_;
    ShellHostProfile* hostProfile_ = nullptr;
    UniquePtr<TargetProfile> profile_;
    // 마지막 읽기의 오류다. 읽지 않았거나 읽었으면 None이다.
    ErrorCode profileError_ = ErrorCode::None;
    // 다시 읽어도 되는 Tick 번호와 지금까지의 Tick·읽기 수다.
    uint64 profileRetryAt_ = 0;
    uint64 ticks_ = 0;
    uint32 profileReads_ = 0;
    UniquePtr<IgnisValidityProvider> provider_;
    LightingValidityProvider* previous_ = nullptr;
    // 앞선 프레임의 갱신이 실패했다(연속 실패는 첫 번째만 알린다).
    bool failing_ = false;
    // 마지막 UpdateWorld 때 등록부에 읽는 중인 자료가 있었다.
    bool isLoading_ = false;
    // 등록부가 옛 판을 기다린 이어진 UpdateWorld 수다.
    uint32 drainingUpdates_ = 0;
};

} // namespace rocks::editor
