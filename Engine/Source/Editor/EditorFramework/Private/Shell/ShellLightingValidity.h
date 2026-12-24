#pragma once

#include <Core/Memory/UniquePtr.h>

namespace rocks {

class Allocator;
class IgnisValidityProvider;
class LightingValidityProvider;
class World;

} // namespace rocks

namespace rocks::editor {

class EditorAssetSession;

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
//   validity.Start(assets.Session());
//   ... 프레임 갱신마다 validity.Tick() ...
//   ... 편집 World의 프레임 끝 갱신 뒤, 장면 프레임 앞에 validity.UpdateWorld(world) ...
//
// 수명: allocator와 Start에 준 세션은 이 객체보다 오래 산다. 스레드: UI 스레드 전용이다.
class ShellLightingValidity {
public:
    explicit ShellLightingValidity(Allocator& allocator) noexcept;
    // 걸었으면 이전 hook으로 되돌린다.
    ~ShellLightingValidity();

    ShellLightingValidity(const ShellLightingValidity&) = delete;
    ShellLightingValidity& operator=(const ShellLightingValidity&) = delete;

    // hook을 건다. 세션이 열리지 않았거나 이미 걸었으면 아무 일도 하지 않는다. 할당에 실패하면
    // Error를 남기고 판정 없이 계속한다(구운 결과를 모두 유효로 본다).
    void Start(EditorAssetSession& session) noexcept;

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

    // 건 판정이다. 걸지 않았으면 null이다.
    IgnisValidityProvider* Provider() const noexcept {
        return provider_.Get();
    }

    bool IsStarted() const noexcept {
        return static_cast<bool>(provider_);
    }

private:
    Allocator& allocator_;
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
