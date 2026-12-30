#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/FrameArena.h>
#include <Graphics/Device.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PolyteCullView.h>
#include <Renderer/PolyteGpu.h>
#include <Renderer/PolyteRasterGpu.h>
#include <Renderer/RendererPolyte.h>
#include <Renderer/SceneGpuFrame.h>
#include <ShaderCore/ShaderParameterTypes.h>

#if SANDBOX_POLYTE_BUILD
#include "PolyteTestMesh.h"

namespace sandbox {

// Polyte GPU 시험들의 결과와 진행이다. 실패하면 이름과 프레임을 찍는다.
struct PolyteTestLog {
    const char* backend = "";
    const char* area = "";
    rocks::uint32 frame = 0;
    rocks::uint32 failures = 0;

    bool Check(bool condition, const char* what) noexcept;
};

inline constexpr rocks::IntVec2 PolyteTestScreen{1280, 720};
// PolytePlace(0, 0)의 카메라가 보는 방향과 오른쪽이다. 위는 +z다.
inline constexpr rocks::Vec3d PolyteTestForward{0.8, 0.6, 0.0};
inline constexpr rocks::Vec3d PolyteTestRight{-0.6, 0.8, 0.0};
inline constexpr float PolyteTestNear = 10.0f;

// 카메라는 큰 world 자리에서 (0.8, 0.6, 0)을 본다. 원근은 가로 90도이고 직교의 가로 반은 800
// cm다. HZB는 화면의 반이고 previous는 current와 같다.
rocks::render::PolyteCullView MakePolyteTestView(bool ortho) noexcept;

// 카메라에서 앞으로 ahead, 오른쪽으로 side cm인 자리다.
rocks::Vec3d PolytePlace(double ahead, double side) noexcept;

// 반지름 100 cm 구의 GPU Scene 항목 하나를 더한다. 이전 프레임도 같은 자리다. meshRow는 Polyte
// 메시 행 + 1이고 0이면 Polyte가 없다.
bool AppendPolyteInstance(rocks::Array<rocks::shader::ShaderFloat4>& scene,
                          const rocks::Mat4d& linear, const rocks::Vec3d& position,
                          rocks::uint32 meshRow, float worldPad = 0.0f) noexcept;

// 인스턴스 묶음도 스플라인 메시도 없는 장면의 값(0 하나)이다. instanceGroups와 instanceCustomData에
// 함께 준다.
rocks::Result<rocks::render::GraphBufferView>
UploadNoInstanceValues(rocks::render::RenderGraph& graph) noexcept;

// camera의 HZB와 크기가 같고 깊이가 모두 depth인 텍스처다.
rocks::Result<rocks::render::GraphTextureView>
MakePolyteTestHzb(rocks::render::RenderGraph& graph, const rocks::render::PolyteCullCamera& camera,
                  float depth) noexcept;

// 렌더러의 Polyte 자원을 그래프 하나씩으로 돌린다. 메시를 더하지 않으면 그래프만 돌린다.
//
// 사용 예:
//   PolyteTestRenderer renderer(log, device, allocator, shaders);
//   ok = renderer.Track(0, mesh);
//   ok = renderer.RunFrame([&](const render::SceneGpuFrame& frame) { return AddPasses(frame); });
//   ... ReadWords ...
//   ok = renderer.EndFrame() && ok;
//   renderer.Close();
class PolyteTestRenderer {
public:
    PolyteTestRenderer(PolyteTestLog& log, rocks::graphics::Device& device,
                       rocks::Allocator& allocator, rocks::render::ShaderSet& shaders) noexcept;

    // slot은 0부터 차례로 준다. 메시는 Close 뒤까지 살아야 한다.
    bool Track(rocks::uint32 slot, PolyteTestMesh& mesh) noexcept;

    // 스트리밍을 갱신하고, add가 pass를 넣은 그래프를 실행한 뒤 장치가 끝나기를 기다린다.
    template <typename Add>
    bool RunFrame(const Add& add) noexcept {
        if (!BeginFrame()) {
            return false;
        }

        bool ok = false;
        {
            rocks::render::RenderGraph graph(MakeGraphDesc());
            const rocks::render::SceneGpuFrame frame = MakeFrame(graph);
            ok = Prepare(frame) && add(frame) && Execute(graph);
        }

        return device_.WaitIdle().IsOk() && ok;
    }

    // 내보낸 버퍼의 word를 읽는다.
    bool ReadWords(rocks::render::RenderHandle handle, rocks::uint64 firstWord,
                   rocks::Span<rocks::uint32> out) noexcept;

    // 내보낸 텍스처의 mip 0 전체를 읽는다. plane 1은 스텐실이다.
    bool ReadTexture(rocks::render::RenderHandle handle, rocks::Span<rocks::uint8> out,
                     rocks::uint32 plane = 0) noexcept;

    // visibility buffer를 읽을 수 있는 텍스처로 옮기는 pass를 넣고, 실행한 뒤 그것을 읽는다.
    bool AddVisibilityRead(rocks::render::RenderGraph& graph,
                           const rocks::render::PolyteVisibilityTarget& target,
                           rocks::render::RenderHandle& out) noexcept;
    bool ReadVisibility(rocks::render::RenderHandle handle, rocks::IntVec2 size,
                        rocks::Array<rocks::uint64>& out) noexcept;

    // 다 쓴 handle을 회수 목록에 넣는다(null은 무동작).
    void Retire(rocks::render::RenderHandle handle) noexcept;
    bool EndFrame() noexcept;
    void Close() noexcept;

    bool IsStreaming() const noexcept;

    // 처음 값은 loadAllPages만 참이다.
    void SetSettings(const rocks::render::PolyteSettings& settings) noexcept {
        polyte_.SetSettings(settings);
    }

    // 올릴 수 있는 스트리밍 page 수를 바꾼다. SetSettings가 설정의 값으로 되돌린다.
    void SetStreamingPages(rocks::uint32 pages) noexcept;

    // words를 요청했다면 필요했을 page 수다(종속 page 포함). 다음 프레임의 요청이 덮어쓴다.
    rocks::uint32 PagesNeededFor(rocks::Span<const rocks::uint32> words) noexcept;

    // 모든 page가 올라올 때까지 빈 프레임을 돌린다.
    bool LoadEveryPage() noexcept;

    // slot의 메시 행 + 1이다.
    rocks::uint32 MeshRow(rocks::uint32 slot) const noexcept {
        return polyte_.RowOf(slot) + 1;
    }

    // scene의 항목마다 그 메시의 붙임 표를 잇는다. 조립 메시가 아니면 0이다. 메시를 모두 Track한
    // 뒤에 부른다.
    void LinkAttachments(rocks::Array<rocks::shader::ShaderFloat4>& scene) const noexcept;

    // 올린 page를 자리에 놓은 사본이다.
    rocks::Span<const rocks::uint32> Pages() const noexcept {
        return pages_.View();
    }

    const rocks::render::RendererPolyte& Polyte() const noexcept {
        return polyte_;
    }

    const rocks::render::PolyteBinding* Binding() const noexcept {
        return gpu_.Binding();
    }

    rocks::graphics::Device& Device() noexcept {
        return device_;
    }

    rocks::render::RenderHandleTable& Handles() noexcept {
        return handles_;
    }

    rocks::Array<rocks::render::RenderHandle>& Retired() noexcept {
        return retired_;
    }

private:
    bool BeginFrame() noexcept;
    bool MirrorPages() noexcept;
    rocks::render::RenderGraphDesc MakeGraphDesc() noexcept;
    rocks::render::SceneGpuFrame MakeFrame(rocks::render::RenderGraph& graph) noexcept;
    bool Prepare(const rocks::render::SceneGpuFrame& frame) noexcept;
    bool Execute(rocks::render::RenderGraph& graph) noexcept;
    void RetireAll() noexcept;

    PolyteTestLog& log_;
    rocks::Allocator& allocator_;
    rocks::graphics::Device& device_;
    rocks::render::ShaderSet& shaders_;
    rocks::render::RenderHandleTable handles_;
    rocks::render::GraphResourcePool pool_;
    rocks::FrameArena arena_;
    rocks::render::PipelineCache cache_;
    rocks::Array<rocks::render::RenderHandle> retired_;
    rocks::render::RendererPolyte polyte_;
    rocks::render::PolyteGpu gpu_;
    rocks::graphics::PipelineHandle readPipeline_;
    rocks::Array<rocks::uint32> pages_;
    rocks::uint32 meshCount_ = 0;
    rocks::uint32 pageCount_ = 0;
};

} // namespace sandbox
#endif
