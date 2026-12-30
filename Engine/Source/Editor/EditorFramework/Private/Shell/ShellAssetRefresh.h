#pragma once

#include <AssetRuntime/PackageFormat.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

class AssetIndex;

} // namespace rocks

namespace rocks::editor {

class ShellAssetEvents;

// 내용이 바뀐 에셋을 viewport AssetManager에 알린다(Docs/Design/RocksStrata 49.6절 — 저장,
// 재임포트, 에디터 밖의 파일 변경). 색인 revision이 오를 때마다 항목의 패키지 지문을 지난번 값과
// 비교하므로 어느 길로 바뀌었는지 구별하지 않는다. 색인 갱신이 끝난 뒤에 알리므로 원천은 늘 새
// 파일을 쿠킹한다.
//
// 처음 보는 id는 알리지 않는다(아직 아무도 그 옛 판을 쥐지 않는다). 지워진 id의 지문은 남겨 두어,
// 지웠다 다른 내용으로 되살린 에셋도 바뀐 것으로 본다.
//
// 사용 예(RunWindows — viewport 장면 재료가 선 뒤):
//   ShellAssetRefresh assetRefresh(allocator, session.Service().Index(), assets.Events(),
//       ShellAssetRefresh::Refresh::CreateLambda([manager](Span<const AssetId> changed) noexcept {
//           return manager->RefreshAssets(changed);
//       }));
//   assetRefresh.Start();
//
// 수명: index·events와 refresh가 쥔 것은 이 객체보다 오래 산다. 스레드: UI 스레드 전용이다.
class ShellAssetRefresh {
public:
    using Refresh = Delegate<Result<void>(Span<const AssetId>)>;

    ShellAssetRefresh(Allocator& allocator, const AssetIndex& index, ShellAssetEvents& events,
                      Refresh&& refresh) noexcept;
    ~ShellAssetRefresh() noexcept;

    ShellAssetRefresh(const ShellAssetRefresh&) = delete;
    ShellAssetRefresh& operator=(const ShellAssetRefresh&) = delete;

    // 지금 색인을 기준으로 삼고 바뀜을 받기 시작한다. 실패하면 Error를 남기고 꺼진 채다(에셋을
    // 저장해도 viewport가 바뀌지 않는다). 두 번째 호출은 무동작이다.
    void Start() noexcept;

    // 색인이 마지막으로 본 뒤로 바뀌었으면 이벤트를 기다리지 않고 지금 알린다(프레임 밖에서 장면을
    // 진행할 때 — 55.3.1절). Start 전에는 무동작이다.
    void Update() noexcept;

    // 바뀌었는데 아직 알리지 못한 것이 있는가다.
    bool IsPending() const noexcept;

    // 파일이 fingerprint인 id가 viewport가 아는 판인가다. 색인이 아직 그 파일을 보지 않았거나
    // 알리기에 실패했으면 거짓이다(다음 바뀜에 다시 알린다). 시작하지 않았으면 언제나 거짓이다.
    bool HasSent(AssetId id, const PackageFingerprint& fingerprint) const noexcept;

private:
    struct AssetIdHash {
        uint64 operator()(const AssetId& id) const noexcept {
            return Hash<Guid>{}(id.value);
        }
    };

    // 색인과 지문 표를 비교해 바뀐 id를 changed_에 더하고 표를 새 값으로 둔다. 할당에 실패한 항목은
    // 표를 바꾸지 않아 다음 revision에 다시 본다. 오류: 할당 실패.
    Result<void> Compare() noexcept;
    void OnIndexChanged() noexcept;

    const AssetIndex& index_;
    ShellAssetEvents& events_;
    Refresh refresh_;
    HashMap<AssetId, PackageFingerprint, AssetIdHash> fingerprints_;
    // 아직 알리지 못한 바뀐 id다(알리기에 실패하면 다음 revision에 다시 알린다).
    Array<AssetId> changed_;
    uint64 subscription_ = 0;
    // 마지막으로 비교한 색인 revision이다.
    uint64 seenRevision_ = 0;
    // 마지막 비교를 끝내지 못했다(할당 실패).
    bool compareFailed_ = false;
};

} // namespace rocks::editor
