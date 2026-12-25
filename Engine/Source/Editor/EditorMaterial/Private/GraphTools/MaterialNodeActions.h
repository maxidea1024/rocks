#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphReadView.h>

namespace rocks::material {

class MaterialNodeCatalog;
struct MaterialNodeDefinition;

} // namespace rocks::material

namespace rocks::ui {

class CommandList;
class DockManager;
class MenuBuilder;

} // namespace rocks::ui

namespace rocks::editor {

class GraphCanvas;
class GraphFindResults;
class GraphViewModel;
class MaterialNodeAssets;
class MaterialNodeFavorites;
class MaterialNodeViewing;
class MaterialPinPresenter;
struct GraphContextMenuContext;
struct GraphPinRef;
struct MaterialGraphEditContext;
struct MaterialNodePlace;

// 노드 메뉴의 머티리얼 명령이다(Docs/Design/MaterialEditor 13.4절). 값은 메뉴 차례다.
enum class MaterialNodeAction : uint8 {
    UseCurrentTexture,
    ConvertToTextureObject,
    ConvertToTextureSample,
    ConvertToNamedReroute,
    SelectRerouteUsages,
    CreateRerouteUsage,
    SelectRerouteDeclaration,
    ConvertToReroute,
    ConvertToParameter,
    ConvertToConstant,
    PromoteToDouble,
    PromoteToFloat,
    // 메뉴에 없고 단축키만 있다.
    CreateComponentMask,
    // 메뉴 맨 아래에 둘 가운데 하나가 선다.
    AddToFavorites,
    RemoveFromFavorites,
    Count
};

// 명령 하나의 id와 글이다(글은 UE와 같다). label은 undo 이름이기도 하다.
struct MaterialNodeActionInfo {
    Guid command;
    TextLiteral label;
    TextLiteral toolTip;
};

const MaterialNodeActionInfo& MaterialNodeActionInfoOf(MaterialNodeAction action) noexcept;

// 노드 메뉴와 핀 메뉴의 머티리얼 명령을 실행한다. 노드 명령은 고른 노드에, 핀 명령은 메뉴를 연 핀에
// 한다. 편집은 undo 하나다. 실패는 Error 로그다.
//
// 사용 예:
//   auto actions = SharedPtr<MaterialNodeActions>::TryMake(allocator, allocator);
//   (void)actions.Value()->Start({.canvas = canvas, .docks = docks, .find = find,
//                                 .viewing = viewing, .pins = pins, .assets = nodeAssets,
//                                 .catalog = &catalog});
//   if (actions.Value()->CanRun(MaterialNodeAction::ConvertToParameter)) {
//       actions.Value()->Run(MaterialNodeAction::ConvertToParameter);
//   }
//   actions.Value()->Stop();   // 모델을 놓기 전
//
// 명령과 메뉴는 이 객체를 약하게 잡는다(창보다 오래 산다). 스레드: UI 스레드 전용이다.
class MaterialNodeActions final {
public:
    // assets와 catalog는 Stop까지 산다.
    struct Args {
        WeakPtr<GraphCanvas> canvas;
        // Select Named Reroute Usages가 여는 탭의 독 영역과 찾기 화면이다.
        WeakPtr<ui::DockManager> docks{};
        WeakPtr<GraphFindResults> find{};
        // 뷰포트로 보던 노드를 바꾸면 새 노드를 이어서 보인다(없으면 하지 않는다).
        WeakPtr<MaterialNodeViewing> viewing{};
        // 결과 노드의 보이는 핀과 그 이름이다(없으면 Connect To가 없다).
        WeakPtr<MaterialPinPresenter> pins{};
        MaterialNodeAssets* assets = nullptr;
        const material::MaterialNodeCatalog* catalog = nullptr;
        // 즐겨 찾는 노드다(없으면 그 두 명령이 없다). Stop까지 산다.
        MaterialNodeFavorites* favorites = nullptr;
    };

    explicit MaterialNodeActions(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    MaterialNodeActions(const MaterialNodeActions&) = delete;
    MaterialNodeActions& operator=(const MaterialNodeActions&) = delete;

    // 한 번만 부른다. 오류: 빠진 재료 InvalidArgument, 이미 시작함 AlreadyExists.
    Result<void> Start(Args&& args) noexcept;
    void Stop() noexcept;

    // node의 메뉴에 action을 두는가다. 노드의 종류만 본다.
    bool IsOffered(MaterialNodeAction action, Guid node) const noexcept;
    // 지금 고른 노드로 할 수 있는가다.
    bool CanRun(MaterialNodeAction action) const noexcept;
    void Run(MaterialNodeAction action) noexcept;

    // place의 노드를 고르고 보기 가운데로 옮긴다(다른 그래프면 그 그래프를 연다). 찾지 못하면
    // 거짓이다.
    bool ShowNode(const MaterialNodePlace& place) const noexcept;
    // declaration을 가리키는 노드들을 Find Results에 보인다(UE SelectNamedRerouteUsages). 하나도
    // 없으면 찾기 화면을 그대로 둔다. 실패는 Error 로그다.
    void ShowRerouteUsages(Guid declaration) const noexcept;

    // 입력 pin에 이어진 파라미터를 만들고 고른다. 만들 수 없는 핀이면 거짓이다.
    bool PromotePin(const GraphPinRef& pin) noexcept;
    bool DeletePin(const GraphPinRef& pin) noexcept;
    // from과 to를 잇는다(to의 옛 연결은 바뀐다). 이을 수 없으면 거짓이다.
    bool ConnectPins(const GraphPinRef& from, const GraphPinRef& to) noexcept;

    // 노드 메뉴의 "Node Actions" 맨 앞에 action들을 더한다. commands는 action들을 매핑한
    // 목록이고 메뉴보다 오래 산다.
    void AddNodeEntries(const GraphContextMenuContext& context, const ui::CommandList& commands,
                        ui::MenuBuilder& menu) const noexcept;
    // 노드 메뉴 맨 아래에 Add To Favorites나 Remove From Favorites를 더한다. commands는
    // AddNodeEntries와 같다.
    void AddFavoriteEntry(const GraphContextMenuContext& context, const ui::CommandList& commands,
                          ui::MenuBuilder& menu) const noexcept;
    // 핀 메뉴의 항목을 문맥이 가리키는 묶음에 더한다.
    static void AddPinEntries(const WeakPtr<MaterialNodeActions>& weak,
                              const GraphContextMenuContext& context,
                              ui::MenuBuilder& menu) noexcept;

private:
    // 지금 고칠 수 있는 모델이다(없거나 몸짓 중이면 null).
    SharedPtr<GraphViewModel> EditableModel() const noexcept;
    // 고른 노드가 하나면 그 노드다(아니면 0).
    Guid SingleSelection() const noexcept;
    // 보이는 그래프의 node의 카탈로그 정의다(없는 노드와 공통 종류는 null).
    const material::MaterialNodeDefinition* DefinitionOf(Guid node) const noexcept;
    // 고른 노드 가운데 action을 두는 노드가 있는지다.
    bool OffersToSelection(MaterialNodeAction action) const noexcept;
    // canvas가 보이는 그래프를 읽어 build(context)에 준다. 읽지 못하면 그 오류다.
    template <typename Build>
    Result<void> BuildEdit(Build&& build) const noexcept;
    // build(context, commands, selected)로 명령을 만들어 실행하고 selected를 고른다. build는
    // Result<void>를 준다. 만든 명령이 없으면 아무것도 하지 않고 거짓이다.
    template <typename Build>
    bool Edit(const Text& title, StringView what, Build&& build) noexcept;

    void Convert(MaterialNodeAction action) noexcept;
    void UseCurrentTexture() noexcept;
    void CreateComponentMask() noexcept;
    void SelectRerouteDeclaration() noexcept;
    void AddConnectEntries(const WeakPtr<MaterialNodeActions>& weak,
                           const GraphContextMenuContext& context,
                           ui::MenuBuilder& menu) const noexcept;
    // 핀의 화면 이름이다(이름 없는 핀은 빈 글).
    StringView ShownPinName(const GraphPinRef& pin) const noexcept;

    Allocator& allocator_;
    Args args_;
    bool started_ = false;
};

} // namespace rocks::editor
