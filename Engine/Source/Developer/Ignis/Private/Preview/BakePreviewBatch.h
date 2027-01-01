#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <IgnisCore/Preview/BakePreviewTile.h>
#include <StaticLightingWorld/Preview/LightmapPreviewVolume.h>

namespace rocks::bake_preview {

// 받는 스레드가 모아 게임 스레드에 넘기는 미리보기다(BakePreviewReceiver::Take).
struct BakePreviewBatch {
    BakePreviewBatch() noexcept;

    // tile마다 단위의 번호(BakePreviewLayout::units)는 units의 같은 자리에 있다. 단위마다 가장
    // 나중에 온 것 하나다.
    Array<ignis::BakePreviewTile> tiles;
    Array<uint32> units;
    // 새로 온 볼륨이다. 없으면 null이다.
    SharedPtr<const LightmapPreviewVolume> volume;
    // 초벌이 끝났다는 사건이 왔다. 한 번 참이 되면 계속 참이다.
    bool hasInitialEnded = false;
    // worker가 미리보기를 멈췄거나 받는 쪽이 이어 갈 수 없다(error).
    bool hasStopped = false;
    ErrorCode error = ErrorCode::None;
};

} // namespace rocks::bake_preview
