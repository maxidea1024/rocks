#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Graphics/Device.h>
#include <RenderBase/RenderLane.h>
#include <UiRender/LaneUiRenderer.h>

namespace rocks {

class ModuleLoader;

} // namespace rocks

namespace rocks::editor {

class EditorLaneProcessor;

// 셸의 렌더 lane 한 벌이다: 에디터 lane 처리기(UI, 장면, 텍스처 미리보기), lane, UI 렌더러
// (Docs/Design/RocksStrata 37장 STD190). 창을 띄우는 셸과 장면을 그리는 명령(55.3.1절)이 함께 쓴다.
//
// 사용 예:
//   auto device = CreateShellDevice(allocator, modules, backend, {});
//   ShellRenderLane lane(allocator, *device.Value());
//   if (auto started = lane.Start(modules); !started) { return ...; }   // 까닭은 로그에 있다
//   ShellSceneRendering scenes(allocator, lane.Lane(), *device.Value(), lane.Processor().Scenes(),
//                              lane.Ui());
//
// 수명: device보다 먼저 부수고, lane의 자원을 쓰는 것(장면 렌더 서비스, 캐시)보다 나중에 부순다.
class ShellRenderLane {
public:
    ShellRenderLane(Allocator& allocator, graphics::Device& device) noexcept;
    // lane을 닫는다. 남은 자원이 있어 닫지 못하면 그 수를 Error로 남긴다.
    ~ShellRenderLane() noexcept;

    ShellRenderLane(const ShellRenderLane&) = delete;
    ShellRenderLane& operator=(const ShellRenderLane&) = delete;

    // lane을 시작하고 엔진 셰이더가 준비될 때까지 기다린다. 셰이더 캐시가 비었으면 오래 걸린다.
    // 한 번만 부른다. 실패의 까닭은 Error로 남긴다. 오류: 엔진 셰이더 호스트가 없으면 NotReady,
    // 그 밖은 할당 실패와 lane, 처리기의 오류. 아래 함수는 성공한 뒤에 부른다.
    Result<void> Start(ModuleLoader& modules) noexcept;

    render::RenderLane& Lane() noexcept {
        return lane_;
    }

    EditorLaneProcessor& Processor() noexcept {
        return *processor_;
    }

    ui::LaneUiRenderer& Ui() noexcept {
        return *ui_;
    }

private:
    Allocator& allocator_;
    // lane이 끝날 때까지 산다.
    UniquePtr<EditorLaneProcessor> processor_;
    render::RenderLane lane_;
    UniquePtr<ui::LaneUiRenderer> ui_;
    bool isStarted_ = false;
};

} // namespace rocks::editor
