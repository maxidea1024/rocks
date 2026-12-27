#pragma once

#include <Core/Result.h>
#include <Object/ObjectRegistryOptions.h>

namespace rocks::editor {

class EditorAssetSession;

// 닫은 에셋의 메모리를 프레임마다 조금씩 돌려준다(Docs/Design/AssetSystem 7.1절 30). 닫은 것이
// 생기고 DelaySeconds가 지나면 시작한다.
//
// 예(셸 프레임 갱신):
//   ShellPackageReclaim reclaim(assets.Session());
//   reclaim.Tick(seconds);
//
// 수명: assets가 이 객체보다 오래 산다. UI 스레드 전용이다.
class ShellPackageReclaim {
public:
    // 닫은 뒤 기다리는 시간이다(UE gc.TimeBetweenPurgingPendingKillObjects 기본값).
    static constexpr double DelaySeconds = 60.0;

    // budget은 프레임마다 쓸 예산이다.
    explicit ShellPackageReclaim(EditorAssetSession& assets, GcBudget budget = {}) noexcept
        : assets_(assets), budget_(budget) {
    }

    ShellPackageReclaim(const ShellPackageReclaim&) = delete;
    ShellPackageReclaim& operator=(const ShellPackageReclaim&) = delete;

    // seconds는 되돌아가지 않는 시각이다. 세션이 닫혀 있으면 아무것도 하지 않는다.
    void Tick(double seconds) noexcept;

    // 시작한 회수가 남아 프레임이 더 필요한가다(셸 유휴 대기 판정).
    bool HasPendingWork() const noexcept {
        return active_;
    }

private:
    EditorAssetSession& assets_;
    GcBudget budget_;
    bool waiting_ = false;
    bool active_ = false;
    double startSeconds_ = 0.0;
    // 마지막으로 알린 오류다.
    ErrorCode reported_ = ErrorCode::None;
};

} // namespace rocks::editor
