#pragma once

#include "InspectorGalleryScene.h"
#include "InspectorPreferencesUse.h"

#include <Core/Memory/SharedPtr.h>
#include <Inspector/InspectorPreferences.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class SizeBox;
class TextComboBox;
class TextShaper;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::editor {

class EditorNotifications;
class InspectorClassLayouts;
class InspectorSinglePropertyView;
class InspectorValueEditors;
class InspectorView;
struct PanelSelfCheckContext;

// 부품 갤러리의 Inspector 쪽 내용이다(Docs/Design/RocksStrata 29장 ST6e3 — UE TestProps 창): 갤러리
// 장면(InspectorGalleryScene)을 쥐고, 위 줄 대상 고르기(한 객체·두 객체), 왼쪽
// InspectorView(lockable 아님·보기 기억 없음, viewId "InspectorGallery"), 오른쪽 고정 폭 열에
// InspectorSinglePropertyView 셋(Vec3 location — 이름 왼쪽, LinearColor glow — 이름 덮어쓰기
// "Glow", float speed — 이름 오른쪽· 되돌리기 끔)이 첫 컴포넌트를 보인다. 편집은 장면 문서의
// Transaction이고 Edit 메뉴 Undo는 레벨 문서 것이라 되돌리지 않는다(되돌리기 화살표는 쓴다 — 한계).
// 소유 스레드 전용이다.
class InspectorGalleryPage final : public ui::Element {
    ROCKS_UI_ELEMENT(InspectorGalleryPage, ui::Element)

public:
    // editors·layouts·preferences는 이 쪽보다 오래 산다(Inspector 모듈).
    InspectorGalleryPage(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                         ui::Platform platform, const InspectorValueEditors& editors,
                         const InspectorClassLayouts& layouts,
                         InspectorPreferences& preferences) noexcept;
    // 보기들의 문서 구독을 장면보다 먼저 푼다.
    ~InspectorGalleryPage() noexcept override;

    InspectorGalleryPage(const InspectorGalleryPage&) = delete;
    InspectorGalleryPage& operator=(const InspectorGalleryPage&) = delete;

    // 장면을 세우고 부품을 만들어 한 객체를 보인다. 한 번만 부른다(AlreadyExists). 오류: 장면·부품
    // 오류, 할당 실패.
    Result<void> Initialize() noexcept;

    // 사용자 설정을 셸 설정 문맥에 붙인다(31장 세부 12 — 이 내용이 부서질 때 놓는다). settings가
    // null이면 설정의 자기 값을 쓴다. Initialize 앞에 부른다.
    void AttachSettings(config::ConfigContext* settings) noexcept {
        preferencesUse_.Attach(preferences_, settings);
    }

    // 버튼 함수의 실패를 보일 셸 알림이다(null이면 로그만 남는다). Initialize 앞에 부른다.
    void SetNotifications(EditorNotifications* notifications) noexcept {
        notifications_ = notifications;
    }

    // 보기 대상을 앞에서 count개(1·2) 컴포넌트로 바꾼다(고르기도 맞춘다). 범위 밖은
    // InvalidArgument, 초기화 전은 NotReady다.
    Result<void> ShowObjects(usize count) noexcept;

    InspectorView* View() const noexcept {
        return view_.Get();
    }

    // index번째 단일 속성 보기다(범위 밖이면 null).
    InspectorSinglePropertyView* SingleAt(usize index) const noexcept;
    ui::TextComboBox* TargetChoice() const noexcept {
        return choice_.Get();
    }

    InspectorGalleryScene& Scene() noexcept {
        return scene_;
    }

    // 셸 self-test(29장 ST6e3): Basic 행과 단일 속성 셋, 두 객체의 Multiple Values, 캡처
    // (GalleryInspector.ppm)를 본다. 실패마다 Error다. 끝나면 한 객체로 돌아간다.
    bool SelfCheck(const PanelSelfCheckContext& context) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    // 고르기 칸 index의 표시 문구다(한 객체·두 객체).
    Text ChoiceLabel(usize index) noexcept;
    Result<void> BuildSingles(ui::VerticalStack& column) noexcept;
    // 버튼 줄을 넓은 폭과 좁은 폭으로, 실패 알림과 함께 찍는다(SelfCheck — 캡처가 있을 때).
    bool CaptureButtons(const PanelSelfCheckContext& context) noexcept;

    static constexpr usize SingleCount = 3;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    ui::Platform platform_;
    const InspectorValueEditors& editors_;
    const InspectorClassLayouts& layouts_;
    InspectorPreferences& preferences_;
    InspectorPreferencesUse preferencesUse_;
    EditorNotifications* notifications_ = nullptr;
    InspectorGalleryScene scene_;
    SharedPtr<ui::VerticalStack> root_;
    SharedPtr<ui::TextComboBox> choice_;
    SharedPtr<InspectorView> view_;
    // 단일 속성 열의 폭이다(self-test가 넓혀 보기를 좁힌다).
    SharedPtr<ui::SizeBox> columnBox_;
    SharedPtr<InspectorSinglePropertyView> singles_[SingleCount];
    usize shown_ = 0;
    bool initialized_ = false;
};

} // namespace rocks::editor
