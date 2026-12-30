#pragma once

#include <AssetRuntime/AssetManager.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>

namespace rocks::detail {

// 기능 한 단계가 기다리는 로드의 결과다(Docs/Design/ModularGameplay 6.4절). 준비 callback이 함께
// 갖는다. 그래서 단계를 취소한 뒤 늦게 오는 callback은 버린 이 객체에만 쓴다.
class GameFeatureLoad {
public:
    explicit GameFeatureLoad(Allocator& allocator) noexcept : assets(allocator), extras(allocator) {
    }

    // 에셋 하나를 기다리는 callback이다. 받은 lease는 target이 가리키는 칸에 둔다(null이면 extras에
    // 더한다 — 자리는 미리 잡아 둔다). 오류: 할당 실패.
    static Result<AssetReadyCallback> Expect(const SharedPtr<GameFeatureLoad>& load,
                                             Allocator& allocator,
                                             AssetLease GameFeatureLoad::* target) noexcept;
    // 묶음을 기다리는 callback이다. 오류: 할당 실패.
    static Result<PrimaryReadyCallback> ExpectAssets(const SharedPtr<GameFeatureLoad>& load,
                                                     Allocator& allocator) noexcept;

    bool IsFinished() const noexcept {
        return remaining == 0;
    }

    // 아직 오지 않은 callback 수다.
    uint32 remaining = 0;
    // 처음 실패한 로드의 오류와 진단이다.
    ErrorCode error = ErrorCode::None;
    AssetDiagnostic diagnostic;
    AssetLease data;
    PrimaryAssetLease assets;
    Array<AssetLease> extras;

private:
    void NoteFailure(ErrorCode failure, const AssetDiagnostic& reason) noexcept;
};

} // namespace rocks::detail
