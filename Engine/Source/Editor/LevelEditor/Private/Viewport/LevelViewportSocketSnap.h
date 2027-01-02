#pragma once

#include <Core/Math/Vector2.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class World;
}

namespace rocks::editor {

class EditorNotifications;
class SceneViewElements;
struct OutlinerEditTarget;

// 소켓 스냅이다(Docs/Design/RocksStrata 42.11절 9 — UE bEnableSocketSnapping). 켜져 있으면 보이는
// Actor의 소켓마다 마름모를 그리고, 누르면 고른 Actor들을 그 소켓에 붙인다. 본은 보이지 않는다.
//
// 사용 예(레벨 viewport 패널):
//   (void)AppendLevelSockets(allocator, *world, out);          // 장면을 그릴 때
//   auto socket = FindLevelSocket(allocator, *world, projection, click.pointer.pixel, reach);
//   if (socket && socket.Value()) {
//       (void)AttachSelectionToSocket(target, *socket.Value(), notifications);
//   }

// 마름모 하나가 가리키는 소켓이다.
struct LevelSocket {
    explicit LevelSocket(Allocator& allocator) noexcept : name(allocator) {
    }

    ObjectHandle actor{};
    ObjectHandle component{};
    String name;
};

// 보이는 Actor의 소켓마다 마름모를 더한다. 오류: 할당 실패.
Result<void> AppendLevelSockets(Allocator& allocator, World& world,
                                SceneViewElements& out) noexcept;

// pixel(물리 픽셀)에서 reach 픽셀 안에 선이 지나는 마름모 가운데 가장 가까운 것이다. 같은 거리면
// 카메라에 가까운 것이다. 없으면 비어 있다. 오류: 할당 실패.
Result<Optional<LevelSocket>> FindLevelSocket(Allocator& allocator, World& world,
                                              const EditorViewportProjection& projection,
                                              const Vec2d& pixel, double reach) noexcept;

// 고른 Actor들의 루트를 socket에 붙이고 그 위치와 회전에 맞춘다(기록 하나). 월드 크기는 그대로다.
// 붙일 수 없는 Actor는 빼고 까닭을 알림 하나로 알린다. 고른 Actor가 없으면 아무것도 하지 않는다.
CommandResult AttachSelectionToSocket(const OutlinerEditTarget& target, const LevelSocket& socket,
                                      EditorNotifications* notifications) noexcept;

} // namespace rocks::editor
