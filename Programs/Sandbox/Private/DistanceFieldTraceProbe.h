#pragma once

#include "DistanceFieldTestMesh.h"
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Graphics/Device.h>
#include <RenderBase/RenderHandle.h>
#include <RenderData/RenderIds.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/DistanceFieldGpu.h>
#include <Renderer/GlobalDistanceFieldGpu.h>
#include <Renderer/GlobalDistanceFieldSampling.h>
#include <Renderer/MeshDistanceFieldShadow.h>
#include <Renderer/MeshDistanceFieldTrace.h>
#include <Renderer/RendererDistanceFields.h>
#include <ShaderCore/ShaderParameterTypes.h>

namespace sandbox {

// 광선 묶음 하나를 GPU로 추적하고 CPU 짝과 견준다(Docs/Design/Renderer 37.5d절 4). 한 프레임에
// 기록 함수 하나를 부르고, 그 그래프가 끝난 뒤 Read와 비교 함수를 부른다.
//
// 사용 예:
//   DistanceFieldTraceProbe probe(allocator);
//   ok = probe.RecordGlobal(gpu.GlobalDistanceFields(), frame, scene, view, layout);
//   ... graph.Execute(); device.WaitIdle(); ...
//   if (probe.Read(device, handles, retired)) {
//       failures += probe.CompareGlobal("full build", data, settings);
//   }
class DistanceFieldTraceProbe {
public:
    explicit DistanceFieldTraceProbe(rocks::Allocator& allocator) noexcept;

    // 장면의 객체마다 고루 광선을 쏜다. 기대값은 지금의 CPU 표로 바로 계산한다.
    bool RecordObjects(rocks::render::DistanceFieldGpu& gpu,
                       const rocks::render::SceneGpuFrame& frame,
                       const rocks::render::RendererDistanceFields& fields,
                       rocks::render::RenderSceneId scene,
                       rocks::Span<const rocks::UniquePtr<FieldMesh>> meshes) noexcept;

    // view의 전역 거리장에 clipmap마다 고루 놓은 광선을 쏜다.
    bool RecordGlobal(rocks::render::GlobalDistanceFieldGpu& gpu,
                      const rocks::render::SceneGpuFrame& frame, rocks::render::RenderSceneId scene,
                      const rocks::render::ViewDesc& view,
                      const rocks::render::GlobalDistanceFieldLayout& layout) noexcept;

    // 결과를 되읽고 버퍼를 retired에 넘긴다. GPU 완료를 기다린 뒤 부른다.
    bool Read(rocks::graphics::Device& device, const rocks::render::RenderHandleTable& handles,
              rocks::Array<rocks::render::RenderHandle>& retired) noexcept;

    // 틀린 항목마다 이유를 찍고 그 수를 돌려준다.
    rocks::uint32 CompareObjects(const char* label) const noexcept;
    rocks::uint32
    CompareGlobal(const char* label, const rocks::render::GlobalDistanceFieldData& data,
                  const rocks::render::GlobalDistanceFieldSettings& settings) const noexcept;

private:
    struct ExpectedHit {
        rocks::render::DistanceFieldObjectHit hit;
        rocks::Vec3d normal;
        // 거리의 허용 오차(cm)다.
        double tolerance = 0.0;
        // 같은 광선에 닿는 빛의 몫이다(그림자 추적).
        double visibility = 1.0;
    };

    // 입력을 올리고 결과 버퍼를 내보낸다. record는 (입력 view, 결과 view)로 추적 CS를 넣는다.
    template <typename Record>
    bool AddPass(rocks::render::RenderGraph& graph, const Record& record) noexcept;

    rocks::Array<rocks::shader::ShaderFloat4> inputs_;
    rocks::Array<rocks::shader::ShaderFloat4> results_;
    rocks::Array<ExpectedHit> expected_;
    rocks::Vec3d camera_;
    rocks::render::RenderHandle output_;
    rocks::uint32 random_ = 20261224;
};

} // namespace sandbox
