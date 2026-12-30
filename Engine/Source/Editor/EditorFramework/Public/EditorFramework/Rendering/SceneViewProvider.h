#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <RenderData/EditorPicking.h>
#include <RenderData/RenderIds.h>
#include <RenderData/ViewDesc.h>
#include <World/PostProcess/PostProcessVolumeBlending.h>

namespace rocks::editor {

// 장면 view 하나를 채우는 쪽이다(Docs/Design/RocksStrata 37장 37.12절 2 — STD192). viewport 패널이
// 구현하고 SceneViewRegistry::Add로 World에 건다. 같은 World의 공급자 여럿은 view 여럿이다(장면
// 프레임 하나에 함께 그린다). 셸 UI 스레드에서 부른다.
//
// 수명: 등록 토큰(SceneViewRegistration)을 놓을 때까지 산다.
//
// 사용 예(레벨 viewport 패널):
//   bool FillSceneView(render::ViewDesc& view, render::ViewId id) noexcept override {
//       return viewport_->FillView(view, id, true);
//   }
//   void OnSceneViewDrawn() noexcept override { viewport_->NotifySceneFrame(); }
//   void OnSceneChanged() noexcept override { viewport_->RequestRedraw(); }
class SceneViewProvider {
public:
    // 이번 장면 프레임의 view를 채운다. id는 등록 슬롯이다(다시 쓴 슬롯은 generation이 다르다 —
    // 렌더러가 옛 view history를 이어 쓰지 않는다). view에는 월드 시계 시간이 이미 들어 있다.
    // 거짓이면 이번 프레임에 이 공급자의 view가 없다(크기 0·렌더 타깃 없음 — STD198).
    virtual bool FillSceneView(render::ViewDesc& view, render::ViewId id) noexcept = 0;

    // 채운 view의 카메라 후처리 층이다(53.4절 — 게임 카메라). 등록부가 World의 볼륨 뒤에 섞는다.
    // FillSceneView가 참인 직후에 읽고 쥐지 않는다. 기본은 없다(편집 카메라).
    virtual Span<const PostProcessLayer> CameraPostProcessLayers() const noexcept {
        return {};
    }

    // 이 공급자의 view를 실은 장면 프레임이 받아들여진 뒤 부른다(STD197 — 요소가 다시 그린다).
    virtual void OnSceneViewDrawn() noexcept = 0;

    // 모든 창의 배치와 그리기 기록이 끝나고 World 프레임을 갱신하기 직전에 프레임마다
    // 부른다(37.19절 STD377 — 이번에 보인 것을 World의 다음 시각 전에 적는다). 기본은 아무 일도
    // 없다. 안에서 등록 토큰을 놓지 않는다.
    virtual void OnWorldFrameStarting() noexcept {
    }

    // 이 공급자 World의 장면이 바뀐 프레임이 받아들여진 뒤 부른다(37.13절 4 바뀜 마커 — 메시·
    // 머티리얼 Ready, 변환·광원 변경 등). Realtime이 꺼진 viewport가 다시 그리기를 요청한다. 안에서
    // 등록 토큰을 놓지 않는다.
    virtual void OnSceneChanged() noexcept = 0;

    // 이번 프레임에 채운 view의 편집 단순 요소(격자 등 — 37.14절 2 STD222, UE
    // FEditorViewportClient::Draw)를 out에 더한다. 셸이 FillSceneView가 참이고 editorView인
    // view마다 같은 프레임에 부른다(view는 채운 값이다). 기본은 아무것도 더하지 않는다. 오류면 그
    // view의 선은 빠진다(셸이 Warning 한 번 — 프레임은 보낸다).
    virtual Result<void> DrawSceneViewElements(const render::ViewDesc& view,
                                               SceneViewElements& out) noexcept {
        (void)view;
        (void)out;
        return Result<void>::Success();
    }

    // 이번 프레임에 채운 view에 실을 편집 picking 요청을 out 끝에 더한다(Docs/Design/RocksStrata
    // 42.9절 3 — Renderer 49.4절 SP-RN2a). 셸이 DrawSceneViewElements와 같은 자리에서 editorView인
    // view마다 부른다. 요청의 view 칸은 등록부가 채운다(공급자는 비워 둔다). 기본은 아무것도 더하지
    // 않는다. 오류면 그 view의 요청은 이번 프레임에 빠진다(셸이 Warning 한 번 — 프레임은 보낸다).
    //
    // 사용 예(레벨 viewport — 대기 중인 클릭):
    //   render::EditorPickRequest pick;
    //   pick.request = 7;
    //   pick.point = IntVec2(120, 80);
    //   return out.TryPushBack(pick);
    virtual Result<void> CollectEditorPicks(const render::ViewDesc& view,
                                            Array<render::EditorPickRequest>& out) noexcept {
        (void)view;
        (void)out;
        return Result<void>::Success();
    }

    // 이 공급자 view의 picking 결과 하나다(결과의 view가 이 등록 슬롯 — 42.9절 3). 렌더러가 거부한
    // 요청도 Rejected 결과로 온다. 기본은 아무 일도 없다.
    virtual void OnEditorPickResult(const render::EditorPickResult& result) noexcept {
        (void)result;
    }

    // picking 결과 하나를 꺼내거나 풀지 못해 잃었다(42.9절 3). 어느 요청이었는지 알 수 없으므로
    // 모든 공급자가 받는다 — 결과를 기다리는 요청을 버리고 기다림을 끝낸다. 안에서 등록 토큰을
    // 놓지 않는다. 기본은 아무 일도 없다.
    virtual void OnEditorPickResultLost() noexcept {
    }

protected:
    ~SceneViewProvider() = default;
};

} // namespace rocks::editor
