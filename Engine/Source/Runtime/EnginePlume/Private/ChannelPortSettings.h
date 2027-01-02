#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <EnginePlume/PlumeChannelAllocationMode.h>
#include <Object/AssetId.h>
#include <Plume/PlumeChannelVisibility.h>

namespace rocks {

// 효과 채널 쓰기 포트 실행 객체의 칸 사본이다(Docs/Design/Plume/12-GameplayIntegration/
// 12.15-Pu11c1ChannelPorts.ko.md 12.15.5절). 문맥 owner는 실행 때 효과 컴포넌트다.
struct ChannelWritePortSettings {
    PlumeChannelAllocationMode allocationMode = PlumeChannelAllocationMode::Static;
    uint32 allocationCount = 0;
    PlumeChannelVisibility visibility = PlumeChannelVisibility::None;
    bool updateDestinationDataEveryTick = true;
    bool onlyWriteOnceOnSubticks = true;
    AssetId channel{};
    Vec3d location;
    bool overrideLocation = false;
};

// 효과 채널 읽기 포트 실행 객체의 칸 사본이다(12.15.6절).
struct ChannelReadPortSettings {
    AssetId channel{};
    Vec3d location;
    bool overrideLocation = false;
    bool autoLinkToSpawningChannel = true;
    bool readCurrentFrame = false;
    bool updateSourceDataEveryTick = true;
    bool overrideSpawnGroupToChannelIndex = false;
    bool onlySpawnOnceOnSubticks = true;
};

} // namespace rocks
