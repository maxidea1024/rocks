#pragma once

#include "../Home/HomeTile.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <EditorBackend/ProjectBuild/NewProjectCheck.h>
#include <EditorBackend/ProjectBuild/ProjectTemplate.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class ActionButton;
class ActivityIndicator;
class Button;
class EditableTextBox;
class Frame;
class HorizontalStack;
class ListView;
class NoticeBox;
class TextLabel;
class TextShaper;
class TileView;
class VectorImageAtlas;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::editor {

class CreatedProjectPaths;
class ProjectCategorySource;
class ProjectTemplateSource;

// 화면이 처음 보일 때의 값이다. 글은 Initialize 동안만 빌린다.
struct NewProjectViewArgs {
    // 엔진 폴더(FindEngineDirectory)와 문서 폴더(StandardDirectory::Documents)다. 엔진 폴더가 비면
    // 템플릿이 없고, 문서 폴더가 비면 처음 위치가 빌 수 있다.
    StringView engineDirectory{};
    StringView documentsDirectory{};
    // 설치 SDK의 뿌리다. 비었으면 위치가 그 안인지 보지 않는다.
    StringView sdkRoot{};
    // 설치 SDK의 빌드 도구가 있는지다. 없으면 만들 수 없다는 오류를 보인다.
    bool hasBuildTool = false;
    Delegate<void()> onCreate{};
    Delegate<void()> onCancel{};
    // 위치 칸의 폴더 단추다.
    Delegate<void()> onBrowse{};
};

// 새 프로젝트 창의 본체다(Docs/Design/RocksStrata 43.4.3절 2·4·5 — UE SProjectDialog 만들기 모드).
// 왼쪽부터 분류, 템플릿 타일, 고른 템플릿의 세부이고 아래는 위치와 이름, 오류, Create·Cancel이다.
// 템플릿을 찾고 이름과 위치를 검사하는 데까지 맡는다. 만들기와 대화상자는 창(ProjectsWindow)의
// 일이다.
//
// 사용 예:
//   auto view = SharedPtr<NewProjectView>::TryMake(allocator, allocator, shaper, created, icons);
//   (void)view.Value()->Initialize({.engineDirectory = engine, .hasBuildTool = true, ...});
//   ... 1초마다: view->Validate();
//   ... onCreate에서: view->Location(), view->Name(), view->SelectedTemplate()
//
// 수명: created·images는 본체보다 오래 산다. UI 스레드 전용이다.
class NewProjectView final : public ui::Element {
    ROCKS_UI_ELEMENT(NewProjectView, ui::Element)

public:
    NewProjectView(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                   const CreatedProjectPaths& created, ui::VectorImageAtlas& images) noexcept;
    ~NewProjectView() noexcept override;

    // 템플릿을 찾아 화면을 짓고 첫 분류와 첫 템플릿, 처음 위치와 이름을 고른다. 오류: 두 번 부르면
    // AlreadyExists, 빈 shaper InvalidArgument, 할당·셰이핑 오류.
    Result<void> Initialize(NewProjectViewArgs&& args) noexcept;

    // 콜백을 모두 끊는다(부르는 쪽이 본체보다 먼저 사라질 때).
    void ClearCallbacks() noexcept;

    // 이름과 위치를 다시 본다(그사이 폴더가 생기거나 없어졌을 수 있다). 창이 1초마다 부른다.
    void Validate() noexcept;

    // 위치 칸을 바꾼다(폴더 대화상자의 결과). 칸에는 플랫폼의 구분자로 보인다. 오류: Initialize 전
    // NotReady, 틀린 UTF-8 등 경로가 아닌 글 InvalidArgument, 할당·셰이핑 오류.
    Result<void> SetLocation(StringView location) noexcept;
    Result<void> SetName(StringView name) noexcept;
    // 칸의 위치다. 앞뒤 빈칸은 뺀다.
    StringView Location() const noexcept;
    StringView Name() const noexcept;
    // 고른 템플릿이다(없으면 null). 다시 찾기 전까지 산다.
    const ProjectTemplate* SelectedTemplate() const noexcept;

    // 만드는 동안 목록과 입력 칸, Create를 끄고 진행 표시와 status를 보인다. 다시 false면 되돌린다.
    void SetBusy(bool busy) noexcept;
    void SetStatus(const Text& status) noexcept;

    bool IsBusy() const noexcept {
        return busy_;
    }

    NewProjectProblem Problem() const noexcept {
        return problem_;
    }

    bool CanCreate() const noexcept;

    // 분류와, 고른 분류의 템플릿이다(행 원본·self-test).
    usize CategoryCount() const noexcept {
        return categories_.Size();
    }

    Text CategoryName(usize index) const noexcept;
    ui::VectorImageKey CategoryPicture(usize index) const noexcept;
    Result<void> SelectCategory(usize index) noexcept;

    usize TemplateCount() const noexcept {
        return shown_.Size();
    }

    HomeTile::Content TemplateContent(usize index) const noexcept;
    Result<void> SelectTemplate(usize index) noexcept;

    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return shaper_;
    }

    // 처음 키 초점 대상과 부품이다(self-test).
    ui::TileView* Templates() const noexcept {
        return templateList_.Get();
    }

    ui::EditableTextBox* LocationBox() const noexcept {
        return locationBox_.Get();
    }

    ui::EditableTextBox* NameBox() const noexcept {
        return nameBox_.Get();
    }

    ui::NoticeBox* PlaceError() const noexcept {
        return placeError_.Get();
    }

    ui::NoticeBox* GlobalError() const noexcept {
        return globalError_.Get();
    }

    ui::ActionButton* CreateButton() const noexcept {
        return createButton_.Get();
    }

    ui::Button* CancelButton() const noexcept {
        return cancelButton_.Get();
    }

    ui::TextLabel* StatusLabel() const noexcept {
        return status_.Get();
    }

    // 행 키와 자리의 변환이다(키 0은 행 없음).
    static uint64 KeyOf(usize index) noexcept {
        return static_cast<uint64>(index) + 1;
    }

    static usize IndexOf(uint64 key) noexcept {
        return key == 0 ? NumericLimits<usize>::Max() : static_cast<usize>(key - 1);
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;

private:
    // 템플릿 하나의 등록한 그림이다(비면 없음).
    struct Pictures {
        ui::VectorImageKey icon{};
        ui::VectorImageKey preview{};
    };

    Result<void> CollectTemplates() noexcept;
    ui::VectorImageKey RegisterPicture(StringView templateName, StringView suffix,
                                       StringView path) noexcept;
    bool HasImage(ui::VectorImageKey key) const noexcept;
    Result<void> ChooseFirstPlace(StringView documentsDirectory) noexcept;
    Result<void> ShowLocation(StringView location) noexcept;

    // 화면 구획이다.
    Result<SharedPtr<ui::Element>> BuildTemplateArea() noexcept;
    Result<SharedPtr<ui::Element>> BuildCategories() noexcept;
    Result<SharedPtr<ui::Element>> BuildDetails() noexcept;
    Result<SharedPtr<ui::Element>> BuildPlaceArea() noexcept;
    Result<void> AddPlaceRow(ui::VerticalStack& area) noexcept;
    Result<void> AddButtonRow(ui::VerticalStack& area) noexcept;
    Result<SharedPtr<ui::TextLabel>> MakeLabel(const Text& text) noexcept;
    Result<SharedPtr<ui::NoticeBox>> MakeErrorBox() noexcept;
    Result<SharedPtr<ui::EditableTextBox>> MakeTextBox() noexcept;

    void OnCategoryChanged() noexcept;
    void OnTemplateChanged() noexcept;
    void ShowDetails() noexcept;
    // 이름과 위치를 보고 오류 상자를 맞춘다. inputChanged면 같은 문제라도 문구를 다시 만든다.
    void Check(bool inputChanged) noexcept;
    NewProjectPlace Place() const noexcept;
    Text ProblemText(NewProjectProblem problem) const noexcept;
    void ShowError(ui::NoticeBox& box, const Text& message) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    const CreatedProjectPaths& created_;
    ui::VectorImageAtlas& images_;
    String engineDirectory_;
    String sdkRoot_;
    Array<ProjectTemplate> templates_;
    Array<Pictures> pictures_;
    // 분류 이름(이름 순)과, 고른 분류에 보이는 templates_ 자리다.
    Array<String> categories_;
    Array<usize> shown_;
    Delegate<void()> onCreate_;
    Delegate<void()> onCancel_;
    Delegate<void()> onBrowse_;
    SharedPtr<ProjectCategorySource> categorySource_;
    SharedPtr<ProjectTemplateSource> templateSource_;
    SharedPtr<ui::VerticalStack> root_;
    SharedPtr<ui::ListView> categoryList_;
    SharedPtr<ui::TileView> templateList_;
    SharedPtr<ui::Frame> preview_;
    SharedPtr<ui::TextLabel> detailName_;
    SharedPtr<ui::TextLabel> description_;
    SharedPtr<ui::EditableTextBox> locationBox_;
    SharedPtr<ui::EditableTextBox> nameBox_;
    SharedPtr<ui::Button> browseButton_;
    SharedPtr<ui::NoticeBox> placeError_;
    SharedPtr<ui::NoticeBox> globalError_;
    SharedPtr<ui::HorizontalStack> statusRow_;
    SharedPtr<ui::ActivityIndicator> indicator_;
    SharedPtr<ui::TextLabel> status_;
    SharedPtr<ui::ActionButton> createButton_;
    SharedPtr<ui::Button> cancelButton_;
    // 고른 분류와 템플릿(shown_ 자리)이다.
    usize category_ = 0;
    usize template_ = 0;
    NewProjectProblem problem_ = NewProjectProblem::None;
    // 폴더를 읽지 못해 검사하지 못했다.
    bool checkFailed_ = false;
    bool hasBuildTool_ = false;
    bool busy_ = false;
    bool initialized_ = false;
};

} // namespace rocks::editor
