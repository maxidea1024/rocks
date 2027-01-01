#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <StaticLighting/Volume/VolumeLightmapView.h>

namespace rocks {

// 굽는 중에 보이는 볼륨 라이트맵이다(Docs/Design/Ignis 14.20.6절). 게시한 볼륨과 달리 에셋이 아니라
// 메모리에 있고, 색인이 있는 바탕 하나다. 만든 뒤에는 고치지 않는다. 렌더 lane이 읽는다.
//
// 사용 예:
//   auto volume = SharedPtr<LightmapPreviewVolume>::TryMake(allocator, allocator);
//   ... volume.Value()->bytes를 채우고 view의 조각들이 그것을 가리키게 한다 ...
//   preview->CompleteInitial(Move(volume.Value()));
struct LightmapPreviewVolume {
    explicit LightmapPreviewVolume(Allocator& allocator) noexcept : bytes(allocator) {
    }

    LightmapPreviewVolume(const LightmapPreviewVolume&) = delete;
    LightmapPreviewVolume& operator=(const LightmapPreviewVolume&) = delete;

    // view의 색인과 층을 모두 이은 것이다.
    Array<uint8> bytes;
    VolumeLightmapView view;
};

} // namespace rocks
