#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::ui {

class Button;
class CommandList;
class HorizontalStack;
class MessageDialog;
class TextComboBox;
class TextShaper;
class UiTimer;

} // namespace rocks::ui

namespace rocks::editor {

class EditorCommands;
class EditorPreviewScene;
class InspectorView;
class PreviewProfileLayout;
class SettingsSectionEditing;
struct AssetPreviewSettings;
struct PreviewSceneSettingsSetup;

// Preview Scene Settings 탭을 만들 재료다(EditorViewportModuleApi::MakePreviewSceneSettings).
// settings·commands는 셸 재료이고(AssetEditorArgs::preview) 요소의 Release까지 산다.
struct PreviewSceneSettingsArgs {
    // 사용자 설정이다. null이면 탭이 안내 글만 보인다.
    config::ConfigContext* settings = nullptr;
    // 셸 명령이다. null이면 탭 안의 Undo·Redo 키가 창의 다른 기록으로 간다.
    const EditorCommands* commands = nullptr;
    SharedPtr<ui::TextShaper> shaper{};
    // 이 탭이 선 창의 미리보기 장면이다(값을 끄는 동안 바로 따라간다). 비었거나 null을 주면 놓을
    // 때 바뀐다.
    Delegate<EditorPreviewScene*()> scene{};
};

// 에셋 편집기의 Preview Scene Settings 탭 내용이다(Docs/Design/MeshEditor 13.7절 — UE
// SAdvancedPreviewDetailsTab). 위쪽 줄에서 프로필을 고르고 더하고 복제하고 지우고, 아래에서 고른
// 프로필의 값을 고친다. 값은 AssetPreviewSettings의 사용자 층에 저장되고, 실행 취소는 설정 화면과
// 같은 기록이다. 열린 미리보기는 EditorPreviewScene::FollowSettings로 따라온다.
//
// 만드는 길은 EditorViewportModuleApi::MakePreviewSceneSettings다.
//
// 사용 예(창이 탭을 놓을 때):
//   settings->Release();   // 미리보기 장면과 셸 재료보다 먼저
//
// 수명: Release 뒤에는 요소를 트리에 두어도 된다(아무것도 고치지 않는다). UI 스레드 전용이다.
class ROCKS_EDITORVIEWPORT_API PreviewSceneSettings final : public ui::Element {
    ROCKS_UI_ELEMENT(PreviewSceneSettings, ui::Element)

public:
    PreviewSceneSettings(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                         ui::Platform platform) noexcept;
    ~PreviewSceneSettings() noexcept override;

    PreviewSceneSettings(const PreviewSceneSettings&) = delete;
    PreviewSceneSettings& operator=(const PreviewSceneSettings&) = delete;

    // 모듈이 만들 때 한 번 부른다(두 번째는 AlreadyExists). setup에 편집 창구가 없으면 안내 글만
    // 만든다. 오류: 셰이퍼 없음 InvalidArgument, 부품 만들기 오류, 할당 실패.
    Result<void> Initialize(PreviewSceneSettingsSetup&& setup) noexcept;

    // 열린 물음을 닫고 편집 창구를 놓는다(여러 번 불러도 된다).
    void Release() noexcept;

    // 고칠 설정이 있는가다(거짓이면 안내 글이거나 Release 뒤다).
    bool HasSettings() const noexcept {
        return static_cast<bool>(editing_);
    }

    // 바깥 변경을 받고 콤보·단추·행을 지금 값에 맞춘다. 트리에 붙은 동안 프레임마다 불린다(시험은
    // 직접 부른다).
    void Refresh() noexcept;

    // 단추가 하는 일이다. 실패는 Warning도 남긴다. 오류: 지금 할 수 없음 PermissionDenied, 편집
    // 명령의 오류.
    Result<void> AddProfile() noexcept;
    Result<void> CloneProfile() noexcept;
    // 지울지 묻는다. 예를 누르면 지운다. 묻는 사이 프로필 목록이나 고름이 바뀌었으면 지우지 않고
    // Warning이다. 오류: 지금 할 수 없음 PermissionDenied, 이미 묻는 중 AlreadyExists, 대화상자의
    // 오류.
    Result<void> RequestRemoveProfile() noexcept;

    // 안쪽 요소다(시험·self-test, 안내 글이면 null).
    ui::TextComboBox* ProfileCombo() const noexcept {
        return combo_.Get();
    }

    ui::Button* AddButton() const noexcept {
        return add_.Get();
    }

    ui::Button* CloneButton() const noexcept {
        return clone_.Get();
    }

    ui::Button* RemoveButton() const noexcept {
        return remove_.Get();
    }

    InspectorView* Details() const noexcept {
        return inspector_.Get();
    }

    ui::MessageDialog* RemoveDialog() const noexcept {
        return dialog_.Get();
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;

private:
    Result<void> BuildMessage() noexcept;
    Result<void> BuildParts(const PreviewSceneSettingsSetup& setup) noexcept;
    Result<void> BuildToolRow(ui::HorizontalStack& row) noexcept;
    // 아이콘 단추를 row에 더한다. name은 접근성 이름, toolTip은 도움말, run은 누를 때 부르는
    // 동작이다.
    Result<SharedPtr<ui::Button>>
    AddToolButton(ui::HorizontalStack& row, ui::VectorImageKey icon, const Text& name,
                  const Text& toolTip,
                  Result<void> (PreviewSceneSettings::*run)() noexcept) noexcept;
    // 트리에 붙은 뒤 프레임 타이머를 건다(실패는 다음 배치에 다시 한다).
    void StartFrameWork() noexcept;
    void OnProfileChosen(int32 index) noexcept;
    // 값을 끄는 동안 이 창의 장면을 지금 값으로 맞춘다(놓거나 되돌린 뒤 한 번 더).
    void FollowDrag(const AssetPreviewSettings& settings) noexcept;
    Result<void> ShowProfiles(const AssetPreviewSettings& settings) noexcept;
    Result<void> ShowSelected() noexcept;
    void UpdateEnabled() noexcept;
    void RemoveAsked(usize index) noexcept;
    // 목록에 보이는 이름이다(빈 이름은 "Profile {번호}").
    Text ProfileLabel(usize index) const noexcept;
    bool NamesMatch(Span<const String> names) const noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    ui::Platform platform_;
    UniquePtr<SettingsSectionEditing> editing_;
    Delegate<EditorPreviewScene*()> scene_;
    // Inspector 보기가 빌리므로 보기보다 오래 산다.
    UniquePtr<PreviewProfileLayout> layout_;
    SharedPtr<ui::Element> content_;
    SharedPtr<ui::TextComboBox> combo_;
    SharedPtr<ui::Button> add_;
    SharedPtr<ui::Button> clone_;
    SharedPtr<ui::Button> remove_;
    SharedPtr<InspectorView> inspector_;
    SharedPtr<ui::CommandList> commands_;
    SharedPtr<ui::MessageDialog> dialog_;
    SharedPtr<ui::UiTimer> frameTimer_;
    // 지금 보이는 프로필 이름과 고른 번호다(목록이 비면 −1).
    Array<String> names_;
    // 지울지 물을 때의 이름이다.
    Array<String> askedNames_;
    int32 selected_ = -1;
    uint64 seenRevision_ = 0;
    bool stale_ = true;
    bool writable_ = false;
    // 콤보를 코드가 맞추는 중이다(사용자의 고름이 아니다).
    bool syncing_ = false;
    bool followingDrag_ = false;
    bool showingRows_ = false;
    bool initialized_ = false;
};

} // namespace rocks::editor
