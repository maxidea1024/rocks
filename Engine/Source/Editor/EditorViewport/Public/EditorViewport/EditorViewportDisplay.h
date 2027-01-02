#pragma once

#include <Core/Delegate.h>
#include <Core/Result.h>
#include <EditorViewport/EditorViewportShowFlags.h>
#include <EditorViewport/EditorViewportVisualization.h>
#include <RenderData/ViewDesc.h>

namespace rocks::editor {

// 화면 하나를 무엇으로 보이는지다: 보기 모드, 시각화, 표시 항목. 툴바의 View Modes와 Show 콤보가
// 이것을 읽고 바꾼다(Docs/Design/RocksStrata 37.20절). 편집 viewport(EditorViewportView)와 Tryout
// 게임 화면(EditorViewportDisplayState)이 구현한다. UI 스레드 전용이다.
class EditorViewportDisplay {
public:
    virtual render::RenderViewMode ViewMode() const noexcept = 0;
    // 보기 모드를 바꾸고 시각화를 끈다. 렌더러 보기 모드 밖이면 InvalidArgument다(그대로 둔다).
    virtual Result<void> SetViewMode(render::RenderViewMode mode) noexcept = 0;

    virtual const EditorViewportVisualization& Visualization() const noexcept = 0;
    // 시각화를 바꾼다. 켜면 보기 모드가 Lit이 된다. 메뉴에 없는 값이면 InvalidArgument다(그대로
    // 둔다).
    virtual Result<void>
    SetVisualization(const EditorViewportVisualization& visualization) noexcept = 0;

    virtual const EditorViewportShowFlags& ShowFlags() const noexcept = 0;
    virtual void SetShowFlags(const EditorViewportShowFlags& flags) noexcept = 0;
    // 표시 항목을 모두 기본값으로 돌린다(UE Use Defaults).
    virtual void UseDefaultShowFlags() noexcept = 0;

protected:
    ~EditorViewportDisplay() = default;
};

// 보기 모드와 시각화 한 벌이다. 둘을 함께 정하는 규칙이 여기에만 있다.
struct EditorViewportDisplayMode {
    render::RenderViewMode viewMode = render::RenderViewMode::Lit;
    EditorViewportVisualization visualization{};

    // EditorViewportDisplay의 같은 이름과 규칙이 같다. 값이 바뀌었으면 참이다.
    ROCKS_EDITORVIEWPORT_API Result<bool> SetViewMode(render::RenderViewMode mode) noexcept;
    ROCKS_EDITORVIEWPORT_API Result<bool>
    SetVisualization(const EditorViewportVisualization& value) noexcept;

    // 조명 없이 그릴 값이다: 조명이 있는 보기 모드면 Unlit이고 시각화가 없다. 조명이 없는 모드
    // (Wireframe 등)면 그대로다.
    ROCKS_EDITORVIEWPORT_API EditorViewportDisplayMode WithoutLighting() const noexcept;
};

// 카메라 없이 표시 값만 쥐는 화면이다(Tryout 게임 화면 — 카메라는 게임의 것이다).
//
// 사용 예:
//   display.SetOnChanged(Delegate<void()>::CreateLambda([bar]() noexcept { bar->RequestRebuild();
//   })); display.Apply(view);   // view를 채운 뒤 프레임마다 display.Reset();       // 새 세션마다
class ROCKS_EDITORVIEWPORT_API EditorViewportDisplayState final : public EditorViewportDisplay {
public:
    render::RenderViewMode ViewMode() const noexcept override {
        return mode_.viewMode;
    }

    Result<void> SetViewMode(render::RenderViewMode mode) noexcept override;

    const EditorViewportVisualization& Visualization() const noexcept override {
        return mode_.visualization;
    }

    Result<void>
    SetVisualization(const EditorViewportVisualization& visualization) noexcept override;

    const EditorViewportShowFlags& ShowFlags() const noexcept override {
        return showFlags_;
    }

    void SetShowFlags(const EditorViewportShowFlags& flags) noexcept override;
    void UseDefaultShowFlags() noexcept override;

    // 모든 값을 처음으로 돌린다.
    void Reset() noexcept;

    // 값이 바뀔 때마다 부른다. 빈 처리기는 뗀다.
    void SetOnChanged(Delegate<void()>&& handler) noexcept;

    // view의 보기 모드와 시각화를 정하고 끈 효과를 끈다.
    void Apply(render::ViewDesc& view) const noexcept;

private:
    EditorViewportDisplayMode mode_{};
    EditorViewportShowFlags showFlags_{};
    Delegate<void()> onChanged_;
};

} // namespace rocks::editor
