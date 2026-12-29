#pragma once

#include "../Clothing/ClothCreatePanel.h"
#include "../Clothing/ClothEditing.h"
#include "../MeshEditTarget.h"
#include "MeshPreviewState.h"

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::ui {

class Element;
class MenuAnchor;
class MenuBuilder;

} // namespace rocks::ui

namespace rocks::editor {

class AssetEditorWindow;
class EditCommands;
class EditDocument;
class EditorPreviewViewport;
class MeshDetailsLayout;
struct EditorViewportClick;

// 스킨 메시 미리보기에서 섹션을 오른쪽 클릭하면 여는 메뉴다(Docs/Design/MeshEditor 13.6절 — UE
// FSkeletalMeshEditor의 MeshClickMenu). 섹션에 천을 입히거나 벗기고, 섹션으로 천이나 천 LOD를
// 만들고, 섹션을 쓸 마지막 LOD를 정한다.
//
// 메뉴는 연 순간의 섹션과 문서 revision을 갖는다. 고르기 전에 문서가 바뀌었으면 번호가 다른
// 섹션이나 천을 가리킬 수 있으므로 Warning을 남기고 아무것도 하지 않는다.
//
// 사용 예(스킨 메시 창):
//   (void)menu.Start({.document = document, .commands = commands, .mesh = mesh, .window = window,
//                     .layout = layout, .state = &state, .viewport = viewport});
//   preview.SetSectionMenu(...{ menu.Open(section, click); });
//   menu.Release();   // 문서를 닫기 전
//
// 소유 스레드 전용이다.
class MeshSectionMenu final {
public:
    // 모두 Release까지 산다. window는 없어도 된다(알림이 뜨지 않는다). packages는 천을 만들 때 굽는
    // pose의 클립을 여는 곳이고, settings는 천 정점 예산을 읽는 곳이다. 둘 다 없어도 된다.
    struct StartArgs {
        EditDocument* document = nullptr;
        EditCommands* commands = nullptr;
        ObjectHandle mesh{};
        AssetEditorWindow* window = nullptr;
        MeshDetailsLayout* layout = nullptr;
        MeshPreviewState* state = nullptr;
        EditorPreviewViewport* viewport = nullptr;
        EditorPackageSet* packages = nullptr;
        const config::ConfigContext* settings = nullptr;
    };

    explicit MeshSectionMenu(Allocator& allocator) noexcept;
    ~MeshSectionMenu() noexcept;

    MeshSectionMenu(const MeshSectionMenu&) = delete;
    MeshSectionMenu& operator=(const MeshSectionMenu&) = delete;

    // 오류: window·packages·settings 말고 빠진 재료가 있음 InvalidArgument, 두 번 AlreadyExists.
    Result<void> Start(const StartArgs& args) noexcept;
    // 열린 메뉴를 닫고 재료를 놓는다.
    void Release() noexcept;

    // 클릭한 자리에 section의 메뉴를 연다. 그 사이 다른 단추를 눌렀으면 열지 않는다. 열지 못하면
    // Warning을 남긴다.
    void Open(MeshSectionRef section, const EditorViewportClick& click) noexcept;

private:
    Result<SharedPtr<ui::Element>> MakeMenu(ui::MenuAnchor& root) noexcept;
    void AddClothEntries(ui::MenuBuilder& menu) noexcept;
    // 하위 메뉴를 채우지 못했으면 로그를 남긴다(메뉴는 까닭 없이 열리지 않을 뿐이다).
    Result<void> Reported(Result<void>&& filled) const noexcept;
    Result<void> FillApply(ui::MenuBuilder& menu) noexcept;
    Result<void> FillCreate(ui::MenuBuilder& menu, ClothCreatePanel::Kind kind) noexcept;
    // 새 천 판의 처음 값(이름·physics asset)이다.
    Result<void> ReadDefaults(ClothCreatePanel::Args& args) const noexcept;
    void Create(ClothCreatePanel::Kind kind, const ClothCreatePanel::Choice& choice) noexcept;

    // 섹션에 천이 묶였는지다(없는 섹션이면 거짓).
    bool IsBound() const noexcept;
    bool CanRemove() const noexcept;
    bool CanCreate() const noexcept;
    bool HasCloth() const noexcept;
    // 메뉴를 연 뒤로 문서가 그대로인지다. 아니면 Warning을 남긴다.
    bool IsCurrent() const noexcept;

    Allocator& allocator_;
    StartArgs args_{};
    MeshEditTarget target_;
    ClothEditing editing_;
    MeshSectionRef section_{};
    uint64 revision_ = 0;
    bool started_ = false;
};

} // namespace rocks::editor
