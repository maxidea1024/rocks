#pragma once

#include <AssetRuntime/AssetManager.h>

// 에셋의 사본을 만들어 쥐는 쪽(렌더 캐시·컴포넌트 로더)이 새 판을 요청할 때를 정한다
// (Docs/Design/AssetSystem 22.9절). 요청할 때의 판 번호와 끝난 바꾸기 수를 적어 두고 비교한다.
//
// 사용 예(프레임마다):
//   const bool failed = !entry.next && entry.lastFailed;
//   if (entry.watch.NeedsRequest(manager, id, failed)) {
//       entry.watch.Note(manager, id);     // 요청 직전에 적는다
//       /* 새 판을 요청한다 — 지금 판은 새 판이 준비될 때까지 둔다 */
//   }
//
// 스레드: AssetManager 소유 스레드다.
namespace rocks {

struct AssetVersionWatch {
    // 지금부터 요청하는 판을 적는다.
    void Note(const AssetManager& manager, AssetId asset) noexcept {
        revision = manager.AssetRevision(asset);
        completed = manager.CompletedRefreshes();
    }

    // 새로 요청해야 하면 참이다. failed는 마지막 요청이 실패로 끝났고 진행 중인 요청이 없는지다.
    // 실패한 에셋은 상주하지 않아 판 번호가 오르지 않고, 까닭이 의존 에셋에 있을 수도 있다. 그래서
    // 어느 에셋이든 바꾸기가 끝나면 다시 시도한다.
    bool NeedsRequest(const AssetManager& manager, AssetId asset, bool failed) const noexcept {
        return manager.AssetRevision(asset) != revision ||
               (failed && manager.CompletedRefreshes() != completed);
    }

    uint32 revision = 0;
    uint64 completed = 0;
};

} // namespace rocks
