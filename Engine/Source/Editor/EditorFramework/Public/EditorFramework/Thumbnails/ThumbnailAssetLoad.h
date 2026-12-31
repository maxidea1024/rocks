#pragma once

#include <AssetRuntime/AssetManager.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>

namespace rocks::editor {

// 썸네일 일감이 그릴 에셋 하나를 기다리지 않고 로드한다(Docs/Design/RocksStrata 52.4절 7). 이
// 객체가 사는 동안 에셋이 남는다. 로드가 끝나기 전에 부숴도 된다.
//
// 사용 예(일감):
//   Result<void> Start() { return load_.Start(allocator, assets, asset, type); }
//   Result<bool> Prepare(IntVec2& size) { ... return load_.IsLoaded(); }
//   ... manager.With(load_.Lease(), [&](ObjectHandle object) noexcept { ... }) ...
//
// 스레드: AssetManager의 스레드(UI 스레드) 전용이다.
class ROCKS_EDITORFRAMEWORK_API ThumbnailAssetLoad {
public:
    ThumbnailAssetLoad() noexcept = default;
    ThumbnailAssetLoad(const ThumbnailAssetLoad&) = delete;
    ThumbnailAssetLoad& operator=(const ThumbnailAssetLoad&) = delete;

    // 로드를 건다. assets는 이 객체보다 오래 산다. 오류: 두 번째 호출 AlreadyExists,
    // AssetManager::RequestAsset의 오류, 할당 실패.
    Result<void> Start(Allocator& allocator, AssetManager& assets, AssetId asset,
                       TypeId type) noexcept;

    // 다 올라왔는가다. 오류: 로드 실패의 오류, Start 전 NotReady.
    Result<bool> IsLoaded() const noexcept;

    // 올라온 에셋이다(IsLoaded가 참일 때).
    const AssetLease& Lease() const noexcept {
        return state_->lease;
    }

private:
    // 콜백이 이 객체보다 늦게 올 수 있어(놓은 요청의 Cancelled) 나누어 쥔다.
    struct State {
        AssetLease lease;
        ErrorCode error = ErrorCode::None;
    };

    SharedPtr<State> state_;
    LoadTicket ticket_;
};

} // namespace rocks::editor
