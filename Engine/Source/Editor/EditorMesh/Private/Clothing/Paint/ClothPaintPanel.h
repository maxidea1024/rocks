#pragma once

#include "ClothBrushStep.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <SettingsEditor/SettingsSectionEditing.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class CommandList;
class TextShaper;
class UiTimer;

} // namespace rocks::ui

namespace rocks::editor {

class ClothPaintLayout;
class ClothPaintMode;
class InspectorView;
struct ClothPaintPanelSetup;

// Clothing 탭 맨 아래의 천 칠하기 설정이다(Docs/Design/MeshEditor 14.6절 4·5 — UE
// SClothPaintWidget). 도구를 고르고 그 도구와 브러시·보기 값을 고친다. 값은 ClothPaintSettings의
// 사용자 층에 저장되고 설정 화면과 같은 실행 취소 기록을 쓴다. 설정 모듈이 없으면 안내 글만
// 보인다. 소유 스레드 전용이다.
//
// 수명: Release 뒤에는 요소를 트리에 두어도 된다(아무것도 고치지 않는다).
class ClothPaintPanel final : public ui::Element {
    ROCKS_UI_ELEMENT(ClothPaintPanel, ui::Element)

public:
    ClothPaintPanel(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                    ui::Platform platform) noexcept;
    ~ClothPaintPanel() noexcept override;

    // 한 번 부른다(두 번째는 AlreadyExists). 오류: 셰이퍼·state·mode 없음 InvalidArgument, 부품
    // 만들기 오류, 할당 실패.
    Result<void> Initialize(ClothPaintPanelSetup&& setup) noexcept;
    // 편집 창구를 놓는다(여러 번 불러도 된다).
    void Release() noexcept;

    // 고칠 설정이 있는가다(거짓이면 안내 글이거나 Release 뒤다).
    bool HasSettings() const noexcept {
        return static_cast<bool>(editing_);
    }

    // 칠하기 상태나 고른 마스크가 바뀌면 부른다. 칠하기가 꺼지면 프레임 일을 멈춘다.
    void Sync() noexcept;
    // 바깥 변경을 받고 행을 지금 값에 맞춘다. 보이는 동안 프레임마다 불린다(시험은 직접 부른다).
    void Refresh() noexcept;

    // 브러시를 한 걸음 바꿀 수 있는가다(고칠 설정이 있고 사용자 층에 쓸 수 있다).
    bool CanStepBrush() const noexcept;
    // 브러시를 한 걸음 바꾼다(viewport 단축키). 실행 취소는 이 칸의 설정 기록에 남는다. 실패하면
    // Warning을 남긴다.
    void StepBrush(ClothBrushStep step) noexcept;

    // 안쪽 요소다(시험·self-test, 안내 글이면 null).
    InspectorView* Details() const noexcept {
        return inspector_.Get();
    }

    ClothPaintLayout* Layout() const noexcept {
        return layout_.Get();
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;

private:
    Result<void> BuildMessage() noexcept;
    Result<void> BuildDetails(ClothPaintPanelSetup& setup) noexcept;
    // 트리에 붙은 뒤 프레임 타이머를 건다(실패는 다음 배치에 다시 한다).
    void StartFrameWork() noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    ui::Platform platform_;
    UniquePtr<SettingsSectionEditing> editing_;
    ClothPaintMode* mode_ = nullptr;
    // Inspector 보기가 빌리므로 보기보다 오래 산다.
    UniquePtr<ClothPaintLayout> layout_;
    SharedPtr<ui::Element> content_;
    SharedPtr<InspectorView> inspector_;
    SharedPtr<ui::CommandList> commands_;
    SharedPtr<ui::UiTimer> frameTimer_;
    bool writable_ = false;
    bool showingRows_ = false;
    // 행을 보이려고 한 때의 설정 문서 revision이다(실패하면 다음 변경에서 다시 한다).
    uint64 triedRevision_ = 0;
    bool initialized_ = false;
};

} // namespace rocks::editor
