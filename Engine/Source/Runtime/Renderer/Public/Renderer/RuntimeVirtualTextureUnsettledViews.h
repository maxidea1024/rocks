#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderIds.h>
#include <Renderer/RuntimeVirtualTextureProgress.h>

namespace rocks::render {

struct ViewDesc;

// 바뀔 때만 그리는 view(ViewDesc::realtimeUpdate가 거짓 - Realtime을 끈 에디터 viewport)를 가상
// 텍스처가 자리 잡을 때까지 더 그리게 한다(Docs/Design/VirtualTexture 4.6절). 필요한 페이지는
// 그린 화면의 피드백으로만 알 수 있어서, 한 번만 그리면 흐린 페이지가 그대로 남는다.
//
// view가 바뀐 뒤 피드백 한 바퀴를 다 돌고 장면이 자리 잡으면 끝난다. 풀이 모자라거나 머티리얼이
// 준비되지 않아 페이지가 더 그려지지 않으면 두 바퀴 뒤에 그만둔다. 그 view를 다시 그리면 처음부터
// 센다.
//
// 사용 예(그래프를 실행한 뒤, 그린 view마다):
//   if (views.Note(view, HasSceneChanges(packet.changes), gpu.Progress(packet.scene), frame)) {
//       /* view.id를 다음 프레임에 다시 그린다 */
//   }
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API RuntimeVirtualTextureUnsettledViews {
public:
    explicit RuntimeVirtualTextureUnsettledViews(Allocator& allocator) noexcept
        : views_(allocator) {
    }

    // frame에 그린 view를 적고, 한 번 더 그려야 하는지를 돌려준다. 이어서 그리는 view와 id가 없는
    // view, 가상 텍스처가 없는 장면이면 늘 거짓이다. hasSceneChanges는 이 프레임에 장면이
    // 바뀌었는지다. 적을 자리를 만들지 못하면 거짓이다.
    bool Note(const ViewDesc& view, bool hasSceneChanges,
              const RuntimeVirtualTextureProgress& progress, uint64 frame) noexcept;

    // 더 그리기를 기다리는 view의 수다.
    usize Count() const noexcept {
        return views_.Size();
    }

    void Clear() noexcept {
        views_.Clear();
    }

private:
    // 화면에 보이는 페이지를 정하는 값이다.
    struct Camera {
        Vec3d location;
        Rotator<double> rotation;
        double fieldOfView = 0.0;
        double orthoWidth = 0.0;
        IntVec2 size;

        bool operator==(const Camera&) const noexcept = default;
    };

    struct UnsettledView {
        ViewId view;
        Camera camera;
        // 바뀐 뒤 그린 프레임 수와, 페이지가 하나도 그려지지 않은 채 이어진 프레임 수다.
        uint32 drawnFrames = 0;
        uint32 idleFrames = 0;
        uint64 drawnPages = 0;
        uint64 frame = 0;
    };

    void Remove(ViewId view) noexcept;

    Array<UnsettledView> views_;
};

} // namespace rocks::render
