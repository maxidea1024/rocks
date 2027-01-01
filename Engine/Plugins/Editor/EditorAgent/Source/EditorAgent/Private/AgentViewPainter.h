#pragma once

#include <Core/Math/IntVector.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <EditorFramework/Rendering/SceneViewCamera.h>
#include <EditorViewport/EditorViewportCamera.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::raster {

struct RasterImage;

} // namespace rocks::raster

namespace rocks::editor {

enum class AgentViewProgress : uint8 {
    Nothing, // 아직 한 번도 그리지 못했다
    Partial, // 그렸지만 읽는 중인 콘텐츠가 빠져 있다
    Ready
};

// 레벨과 게임 화면을 그림으로 만드는 쪽이다. 그림은 모두 불투명한 RGBA8이다.
//
// 게임 스레드 전용이다. 시험은 정한 그림을 준다.
class AgentViewPainter {
public:
    // 마지막으로 쓴 레벨 viewport의 시점이다. 열린 viewport가 없으면 빈 값이다.
    virtual Optional<SceneViewCamera> UserCamera() const noexcept = 0;

    // 사용자가 보는 화면을 지금 읽고 그 시점을 준다. 게임이 돌면 게임 화면(게임 UI까지)이고, 아니면
    // 마지막으로 쓴 레벨 viewport다. 오류: 보이는 화면이 없으면 NotReady, 화면 읽기의 오류.
    virtual Result<SceneViewCamera> ReadShown(raster::RasterImage& out) noexcept = 0;

    // 사용자의 화면과 따로 world를 camera로 그리기 시작한다. 앞의 그리기는 거둔다.
    virtual Result<void> Start(World& world, const EditorViewportCamera& camera,
                               IntVec2 size) noexcept = 0;
    virtual AgentViewProgress Progress() const noexcept = 0;
    // Start로 그린 것을 읽는다. Progress가 Nothing이면 NotReady다.
    virtual Result<void> Read(raster::RasterImage& out) noexcept = 0;
    // 그리기를 거둔다. world를 닫기 전에 부른다.
    virtual void Stop() noexcept = 0;

protected:
    ~AgentViewPainter() = default;
};

} // namespace rocks::editor
