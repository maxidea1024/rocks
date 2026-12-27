#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialCalledParameters.h"
#include "MaterialParameterListing.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <EditorBackend/GraphEditing/GraphNodeEditing.h>
#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <EditorFramework/Shell/AssetDetailsLayout.h>
#include <Object/AssetId.h>

namespace rocks::ui {

class Element;
class StackPanel;

} // namespace rocks::ui

namespace rocks::editor {

class AssetEditorWindow;
class GraphCanvas;
class GraphCommands;
class GraphEditing;
class GraphSessionModel;
class InspectorLayoutBuilder;
class MaterialCalledParameterList;

// Parameters 탭의 재료다. details는 머티리얼의 Inspector 재료이고(object가 그 머티리얼이다),
// makeDetails는 셸 세부 공장이다. adjust와 rejected는 Details의 노드 편집과 같은 처리기다.
// readPath는 툴팁에 쓰는 에셋 경로다. called와 openCalled는 부르는 함수 안의 파라미터를 모으고 그
// 노드를 함수의 창에서 연다. window는 Save Child의 결과를 알리는 창이다. 포인터는 Stop까지 산다.
struct MaterialParametersTabArgs {
    AssetDetailsArgs details{};
    AssetDetailsFactory makeDetails{};
    // 머티리얼의 에셋 id다(묶음의 접힘을 머티리얼마다 따로 기억한다).
    AssetId asset{};
    GraphEditing* graphs = nullptr;
    GraphCommands* graphCommands = nullptr;
    const material::MaterialNodeCatalog* catalog = nullptr;
    // 노드 필드에 제안할 값이다(묶음 이름 — 없으면 null).
    const FieldSuggestions* suggestions = nullptr;
    SharedPtr<GraphSessionModel> model;
    WeakPtr<GraphCanvas> canvas;
    GraphNodeEditing::PropertyChangeHandler adjust{};
    GraphNodeEditing::RejectedHandler rejected{};
    Delegate<Result<void>(String&)> readPath{};
    UniquePtr<MaterialCalledParameters> called;
    Delegate<void(AssetId function, Guid node)> openCalled{};
    AssetEditorWindow* window = nullptr;
    // 함수를 고치는 창인지다(Save Child가 함수 인스턴스를 만든다).
    bool isFunction = false;
};

// 머티리얼의 파라미터를 묶음마다 모아 고치는 탭이다(Docs/Design/MaterialEditor 13.5절 MED72 — UE
// SMaterialParametersOverviewPanel). 보이는 것은 Inspector이고, 행마다 그 파라미터를 대표하는
// 노드의 값을 고친다. 이름이 같은 나머지 노드는 adjust가 맞춘다. 머티리얼이면 이름 붙은 묶음의
// 머리를 끌어 묶음의 차례를 바꾼다(MED115 — Material::parameterGroups).
//
// 줄 아래에는 부르는 함수 안의 파라미터를 고칠 수 없는 표로 보인다. 두 번 누르면 함수의 창에서 그
// 노드를 연다. 파라미터가 하나라도 있으면 위에 Save Child 단추가 있다: 이 에셋의 인스턴스를
// 만든다(15.9절).
//
// 수명: SharedPtr로 만든다(행이 약하게 잡는다). Element는 창이 쥐어 이 객체보다 오래 살 수 있다.
// 소유 스레드 전용이다.
//
// 사용 예:
//   auto tab = SharedPtr<MaterialParametersTab>::TryMake(allocator, allocator);
//   if (auto started = tab.Value()->Start(Move(args)); !started) { return started; }
//   ... 프레임마다 tab.Value()->Update(canReadGraph, isTabShown);
//   tab.Value()->Stop();   // 모델과 문서를 놓기 전에
class MaterialParametersTab final : public EnableSharedFromThis<MaterialParametersTab> {
public:
    explicit MaterialParametersTab(Allocator& allocator) noexcept;
    ~MaterialParametersTab() noexcept;

    MaterialParametersTab(const MaterialParametersTab&) = delete;
    MaterialParametersTab& operator=(const MaterialParametersTab&) = delete;

    // 내용을 짓는다. 행은 첫 Update가 채운다. 오류: 재료가 모자람 InvalidArgument, 세부 공장이 대상
    // 바꾸기를 못 함 Unsupported, 공장·노드 편집의 오류. 실패하면 시작하지 않은 상태다.
    Result<void> Start(MaterialParametersTabArgs&& args) noexcept;

    // 행을 비우고 문서와 모델에서 손을 뗀다(여러 번 불러도 된다).
    void Stop() noexcept;

    // 단추, Inspector, 함수 안의 파라미터를 담은 탭의 내용이다.
    SharedPtr<ui::Element> Element() const noexcept;

    // 부르는 함수 안의 파라미터를 보이는 표다(시험·self-check — 시작하지 않았거나 called가 없으면
    // null).
    MaterialCalledParameterList* Called() const noexcept {
        return calledList_.Get();
    }

    // 새 인스턴스의 경로를 묻고 만든다. 이미 묻는 중이거나 재료가 없으면 아무 일도 없다.
    void SaveChild() noexcept;

    const ModuleLease& Lease() const noexcept {
        return content_.lease;
    }

    // 프레임마다 부른다. 탭이 보이고(isShown) 그래프를 읽어도 되면(canRead) 바뀐 목록을 다시 짓고,
    // 미룬 노드 편집을 한다.
    void Update(bool canRead, bool isShown) noexcept;

    // 다음 Update가 할 일이 있는지다.
    bool NeedsFrames(bool canRead, bool isShown) const noexcept;

    // 지금 보이는 줄이다(시험·self-check).
    Span<const MaterialParameterRow> Rows() const noexcept {
        return rows_.View();
    }

    // 줄의 대리 객체를 고치는 편집이다(시험·self-check — 대상은 Rows와 같은 순서다).
    GraphNodeEditing* Nodes() const noexcept {
        return nodes_.Get();
    }

    // 묶음 moved를 target의 바로 위나 바로 아래로 옮긴다(undo 하나). 이미 그 자리이거나 없는
    // 묶음이면 아무 일도 없다. 줄은 다음 Update가 다시 놓는다. 오류: 읽기 전용 PermissionDenied,
    // 머티리얼이 아님 TypeMismatch, 편집의 오류.
    Result<void> MoveGroup(StringView moved, StringView target, bool isAbove) noexcept;

private:
    // 바뀐 목록을 보인다. 오류: 대리 값을 끄는 중이거나 문서를 다른 쪽이 잡음 Busy, 읽기·대상
    // 바꾸기의 오류.
    Result<void> Refresh() noexcept;
    // 위의 단추와 아래의 표를 만들고 Inspector를 사이에 놓는다.
    Result<void> MakePanel(const SharedPtr<ui::Element>& rows) noexcept;
    Result<SharedPtr<ui::Element>> MakeSaveRow() noexcept;
    // 바뀐 함수의 파라미터를 다시 모은다.
    void UpdateCalled(bool canRead) noexcept;
    bool NeedsCalled() const noexcept;
    Result<void> RefreshCalled() noexcept;
    // 줄이 없는 단추와 표를 접는다.
    void ShowParts() noexcept;
    Result<void> ShowRows(Array<MaterialParameterRow>&& rows) noexcept;
    // Inspector가 줄을 짓는다.
    Result<void> BuildLayout(InspectorLayoutBuilder& layout) noexcept;
    Result<void> AddRow(InspectorLayoutBuilder& layout, StringView category, usize index,
                        StringView path) noexcept;
    // 묶음의 차례를 바꿀 수 있으면 index 줄이 든 묶음의 머리에 끌기 손잡이를 단다.
    Result<void> AddGroupHandle(InspectorLayoutBuilder& layout, StringView category,
                                usize index) noexcept;
    Result<SharedPtr<ui::Element>> MakeGroupHandle(Allocator& allocator, usize index) noexcept;
    // 지금 보이는 묶음이다(이름 없는 묶음은 뺀다). 글은 rows_의 것이다.
    Result<void> ShownGroups(Array<StringView>& out) const noexcept;
    // field는 노드 속성의 필드다. isPage면 글꼴의 페이지 줄이다.
    Result<void> AddFieldRow(InspectorLayoutBuilder& layout, StringView category, usize index,
                             StringView path, StringView field, bool isPage) noexcept;
    // Static Component Mask의 체크 넷이다.
    Result<void> AddMaskRow(InspectorLayoutBuilder& layout, StringView category, usize index,
                            StringView path) noexcept;
    Result<SharedPtr<ui::Element>> MakeMaskCell(Allocator& allocator, usize index) noexcept;
    // index 줄의 노드를 그래프에서 보인다.
    void JumpTo(usize index) const noexcept;
    bool IsReadOnly() const noexcept;
    // index 줄의 대리 객체다(없으면 null).
    ObjectHandle Target(usize index) const noexcept;
    // index 줄의 channel(RGBA) 체크 값이다.
    bool ReadMask(usize index, usize channel) const noexcept;
    void WriteMask(usize index, usize channel, bool value) noexcept;
    bool MaskDiffers(usize index, usize channel) const noexcept;
    bool AnyMaskDiffers(usize index) const noexcept;
    // 새 노드의 값으로 되돌린다(undo 하나).
    void ResetMask(usize index) noexcept;

    Allocator& allocator_;
    MaterialParametersTabArgs args_{};
    InspectorInstanceLayout layouts_[1]{};
    // Inspector가 놓은 뒤 부순다.
    UniquePtr<GraphNodeEditing> nodes_;
    AssetDetailsContent content_{};
    Array<MaterialParameterRow> rows_;
    // 대상이 머티리얼이라 묶음의 차례를 적을 곳이 있는지다(함수에는 없다).
    bool ordersGroups_ = false;
    // 마지막으로 줄을 읽은 문서 revision이다(0은 아직 읽지 않았다).
    uint64 listedRevision_ = 0;
    // 함수의 파라미터를 마지막으로 모은 문서 revision이다.
    uint64 calledRevision_ = 0;
    SharedPtr<ui::StackPanel> panel_;
    SharedPtr<ui::Element> saveRow_;
    SharedPtr<MaterialCalledParameterList> calledList_;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
