#pragma once

#include <AssetCooker/CookProcessor.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <LevelAssetsEditor/TryoutLevelHlod.h>

#include "LevelHlodCook.h"

// Tryout이 구운 HLOD를 쿠킹과 같은 코드로 셀로 나눈다(Docs/Design/Hlod 7.8절).
namespace rocks::level_detail {

// 레벨 asset의 구운 HLOD를 패키지에서 읽어 out에 둔다. 저장한 적 없는 레벨과 굽지 않은 레벨은
// 성공하고 빈 채로 둔다. 자료나 HLOD 레벨을 읽지 못하면 Warning을 남기고 HLOD 없이 성공한다. 그림이
// 없을 뿐이라 플레이를 막지 않는다. 새로 연 패키지는 부른 쪽이 닫는다. 오류: 할당 실패.
Result<void> ReadTryoutHlod(Allocator& allocator, EditorPackageSet& packages,
                            const AssetTypeHookTable& hooks, AssetId asset,
                            TryoutLevelHlod& out) noexcept;

// 떠 둔 HLOD 하나를 나누는 입력이다. 나누기에는 쿠킹 문맥이 있어야 하므로 레벨의 id와 진단 자리만
// 든 문맥을 만든다. hlod와 streaming은 이 객체보다 오래 산다.
struct TryoutHlodSplit {
    TryoutHlodSplit(Allocator& allocator, AssetId asset, const TryoutLevelHlod& hlod,
                    LevelStreamingSplitState& streaming) noexcept;
    TryoutHlodSplit(const TryoutHlodSplit&) = delete;
    TryoutHlodSplit& operator=(const TryoutHlodSplit&) = delete;

    // 격자 이름을 names에 등록하고 split을 채운다. 나누기 전에 한 번 부른다. 오류: 이름 등록 실패,
    // 할당 실패.
    Result<void> Open(NamePool& names) noexcept;

    const TryoutLevelHlod& source;
    AssetIndexEntry outerEntry;
    AssetIndexEntry levelEntry;
    AssetDiagnostic failure;
    CookContext outer;
    CookContext level;
    Array<HlodGridRecord> grids;
    LevelHlodSplitState split;
};

} // namespace rocks::level_detail
