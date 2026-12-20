#pragma once

#include <Core/Result.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <RenderData/RenderIds.h>
#include <RenderData/ViewDesc.h>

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

    // 이 공급자의 view를 실은 장면 프레임이 받아들여진 뒤 부른다(STD197 — 요소가 다시 그린다).
    virtual void OnSceneViewDrawn() noexcept = 0;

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

protected:
    ~SceneViewProvider() = default;
};

} // namespace rocks::editor
