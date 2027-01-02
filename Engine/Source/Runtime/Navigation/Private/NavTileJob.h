#pragma once

// worker tile job이다(Docs/Design/Navigation 4.10절 NV4b). job은 입력 전부(문맥 사본·형상)를
// 소유하고 몸체는 형상이나 저장한 표면에서 tile 하나를
// 짓기만 한다.
#include <Base/Types.h>
#include <Core/Error.h>
#include <Navigation/NavGeometry.h>
#include <Navigation/NavTileBuildContext.h>
#include <Navigation/NavTileCoord.h>
#include <Navigation/NavTileData.h>
#include <Navigation/NavTileJobTestHooks.h>
#include <Task/WorkerScheduler.h>

#include "NavTileLayers.h"

namespace rocks::navigation {

// 짓는 중 job 하나다. subsystem이 UniquePtr로 쥐고 task가 끝나기(terminal) 전에는 풀지 않는다.
// 몸체(worker)는 built·failedLayer·error만 쓰고, 게임 스레드는 task가 끝난 뒤에만 읽는다(scheduler
// 완료 상태가 순서를 맺는다).
struct NavTileJob {
    usize agent = 0;
    NavTileCoord coord{};
    NavTileBuildContext context;
    // 표면에서 지으면 modifier와 link만 있다.
    NavGeometry geometry;
    NavTileSource source = NavTileSource::Geometry;
    NavTileLayers layers;
    // 표면에서 지으면 그 결과의 항목도 담는다.
    NavLayerTile built;
    // 실패한 표면의 쌓기 항목 번호다.
    usize failedLayer = NavNoLayer;
    ErrorCode error = ErrorCode::None;
    WorkerTaskHandle handle;
    // 낼 때의 붙이기 세대다(Docs/Design/Navigation 5.5절 NV5d — 다르면 결과를 버린다).
    uint64 attachStamp = 0;
    // 낸 뒤 스트리밍 셀이 이 좌표의 tile을 붙이거나 뗐다(8.6절 — 결과를 버린다). 게임 스레드만 쓰고
    // 읽는다.
    bool stale = false;
    // 낼 때 잡은 시험 접점이다(없으면 nullptr — 몸체가 읽는다).
    const NavTileJobTestHooks* hooks = nullptr;
};

} // namespace rocks::navigation
