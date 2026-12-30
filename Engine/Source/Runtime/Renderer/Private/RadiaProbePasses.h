#pragma once

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Graphics/PipelineState.h>
#include <RenderBase/ComputeDispatch.h>
#include <Renderer/RadiaProbeGpu.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SceneGpuFrame.h>

#include "EngineComputeDispatch.h"
#include "PostPassHelpers.h"

// 화면 probe와 world probe의 CS들이 함께 쓰는 열기와 기록이다(Renderer 내부, Docs/Design/Renderer
// 37.5m·37.5n절).
namespace rocks::render::radia_probe {

// 공유 상수를 읽는 CS 하나를 연다. out은 성공했을 때만 바꾼다. 오류: 집합에 없으면 NotFound, 그
// 밖에는 자원 map 오류다.
template <typename Parameters>
Result<void> OpenPass(Allocator& allocator, ShaderSet& shaders,
                      const SharedConstantSlotTable& slots, const shader::ShaderTypeName& type,
                      uint32 permutation, const graphics::PipelineBindingNames& names,
                      RadiaProbeShaderPass& out) noexcept {
    auto made = post_pass::OpenPass(allocator, shaders, type, permutation,
                                    shader::ShaderParameterLayoutOf<Parameters>(), names);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    const char* reason = nullptr;
    const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(made.Value().entry)};
    auto slotMap = SharedConstantSlotMap::Build(slots, stages, &reason);
    if (!slotMap) {
        Log::Error(LogRenderer, "Renderer {Type} shared constant map failed: {Reason}", type.name,
                   reason != nullptr ? reason : "no reason");
        return Result<void>::Failure(slotMap.Error());
    }

    out.shader = Move(made.Value());
    out.slots = slotMap.Value();
    return Result<void>::Success();
}

// 같은 상수와 이름표로 CS들을 잇달아 부른다. 처음 난 오류에서 멈춘다. 넘긴 참조는 기록이 끝날
// 때까지 살아 있어야 한다.
//
// 사용 예:
//   Recorder<RadiaProbeParameters, RadiaProbeConstants> recorder(frame, parameters, constants,
//                                                                bindings);
//   recorder.Add(shaders.place, names, RadiaProbePlacePassName, groups);
//   return recorder.Status();
template <typename Parameters, typename Constants>
class Recorder {
public:
    Recorder(const SceneGpuFrame& frame, const Parameters* parameters, const Constants& constants,
             const SharedConstantBindings& bindings) noexcept
        : frame_(frame), parameters_(parameters), constants_(constants), bindings_(bindings) {
    }

    // 상수는 참조로 두므로 임시 값을 받지 않는다. Add가 읽을 때는 이미 사라진 뒤다.
    Recorder(const SceneGpuFrame& frame, const Parameters* parameters, const Constants&& constants,
             const SharedConstantBindings& bindings) noexcept = delete;

    // 뒤의 Add가 쓸 자원을 바꾼다.
    void SetParameters(const Parameters* parameters) noexcept {
        parameters_ = parameters;
    }

    void Add(const RadiaProbeShaderPass& pass, const graphics::PipelineBindingNames& names,
             TraceScopeName& name, ComputeGroupCount groups,
             const engine_compute::IndirectGroups& indirect = {}) noexcept {
        if (error_ != ErrorCode::None) {
            return;
        }

        auto added = engine_compute::AddSharedDispatch(
            frame_.graph, frame_.cache, frame_.shaders, pass.shader.entry, *pass.shader.map, names,
            parameters_, constants_, bindings_, pass.slots, groups, name, indirect);
        if (!added) {
            error_ = added.Error();
        }
    }

    Result<void> Status() const noexcept {
        return error_ == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error_);
    }

private:
    const SceneGpuFrame& frame_;
    const Parameters* parameters_;
    const Constants& constants_;
    const SharedConstantBindings& bindings_;
    ErrorCode error_ = ErrorCode::None;
};

} // namespace rocks::render::radia_probe
