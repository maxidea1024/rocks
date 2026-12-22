#pragma once

#include <Core/Containers/Array.h>
#include <RenderBase/RenderHandle.h>
#include <RenderData/PostSettings.h>
#include <RenderData/RenderIds.h>
#include <Renderer/Upscaler.h>

// 외부 temporal 업스케일러 어댑터다(Docs/Design/Renderer 50.5절 UP1 — UE ITemporalUpscaler를 바꾸는
// 공급자 plugin 자리). FSR(UP2)·DLSS(UP3)·XeSS(UP4)가 이것을 잇고 RendererGpu에 방식마다 하나
// 등록한다. 사슬은 AA가 TemporalAA이고 그 view가 이 방식을 고르면 내장 TAA 대신 AddPasses를
// 부른다(입력은 HDR 장면 색 render 사각형, 출력은 출력 크기 HDR 장면 색 — 원점 사각형).
//
// 사용 예(Open 뒤 — UP2):
//   auto fsr = UniquePtr<FsrUpscaler>::TryMake(allocator, ...);
//   (void)gpu.SetTemporalUpscalerAdapter(device.Caps(), Move(fsr.Value()));
//
// 수명: history(SDK context·내부 자원)는 어댑터가 (UpscaleInputs::scene, view)마다 가진다.
// RendererGpu가 view·장면이 사라지거나 그 view의 방식이 바뀌면 RetireSceneView, Close에서
// ReleaseAll을 부른다. 상속한 RetireView(view)는 모든 장면의 그 view를 놓는다. 놓은 렌더 handle은
// 어댑터가 모아 두고 RendererGpu가 TakeRetiredHandles로 받아 그 프레임 retired에 붙인다(50.6절
// UP2c). 객체는 렌더러 스레드 하나에서 쓴다.
namespace rocks::render {

class ROCKS_RENDERER_API TemporalUpscalerAdapter : public Upscaler {
public:
    // 이 어댑터의 방식이다(Builtin이 아니다).
    virtual TemporalUpscalerMethod Method() const noexcept = 0;

    // 장면 하나의 view history를 놓는다(없으면 아무것도 하지 않는다).
    virtual void RetireSceneView(RenderSceneId scene, ViewId view) noexcept = 0;

    // 모든 view의 history와 장치 자원을 놓는다(렌더러 Close·장치 잃음).
    virtual void ReleaseAll() noexcept = 0;

    // 놓은 렌더 handle(RetireSceneView·RetireView·ReleaseAll·크기가 바뀌어 다시 만든 자원)을
    // retired 뒤에 붙이고 비운다. 붙이지 못한(할당 실패) handle은 남겨 다음 호출에 다시 넘긴다
    // (Log Error 한 번).
    virtual void TakeRetiredHandles(Array<RenderHandle>& retired) noexcept = 0;
};

} // namespace rocks::render
