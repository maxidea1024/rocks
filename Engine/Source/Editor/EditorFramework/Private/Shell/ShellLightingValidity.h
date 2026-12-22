#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>

namespace rocks {

class Allocator;
class IgnisValidityProvider;
class LightingValidityProvider;
class World;

} // namespace rocks

namespace rocks::editor {

class EditorAssetSession;
class ShellTryout;

// 셸의 구운 조명 유효성 판정이다(Docs/Design/Ignis 14.9.10절 IG4b3). 셸 에셋 세션의 패키지 집합으로
// IgnisValidityProvider를 만들어 프로세스 hook에 걸고, 프레임마다 갱신해 편집 World와 Tryout
// World의 조명 등록부가 낡은 라이트맵을 알아보게 한다. 에셋 원천(ShellAssetSource)이 돌지 않아도
// 건다.
//
// RunWindows가 에셋 재료(ShellAssets) 뒤, 레벨 재료보다 먼저 만든다 — 편집 World·Tryout Engine이
// 먼저 부서지고, hook은 에셋 세션이 닫히기 전에 풀린다.
//
// 사용 예:
//   ShellLightingValidity validity(allocator);
//   validity.Start(assets.Session());
//   ... 프레임 갱신마다 validity.Tick() ...
//   ... 편집 World의 프레임 끝 갱신 뒤, 장면 프레임 앞에 validity.UpdateWorlds(world, tryout) ...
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

    // 편집 World(null이면 건너뜀)와 Tryout Engine의 World마다 등록부의 UpdateValidity를 부른다.
    // Tryout 프레임 안에서 셸이 다시 그리는 중이면 Tryout World는 건너뛴다(World가 갱신 중이다).
    void UpdateWorlds(World* editingWorld, const ShellTryout& tryout) noexcept;

    // 읽을 에셋이 남았는지다(셸 background update가 유휴 대기를 줄인다).
    bool HasPendingWork() const noexcept;

    bool IsStarted() const noexcept {
        return static_cast<bool>(provider_);
    }

private:
    // world에 등록부가 있으면 갱신한다. 없으면 할 일이 없다.
    static Result<void> UpdateWorld(World& world) noexcept;

    Allocator& allocator_;
    UniquePtr<IgnisValidityProvider> provider_;
    LightingValidityProvider* previous_ = nullptr;
    // 앞선 프레임의 갱신이 실패했다(연속 실패는 첫 번째만 알린다).
    bool failing_ = false;
};

} // namespace rocks::editor
