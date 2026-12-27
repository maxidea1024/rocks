#pragma once

#include "MaterialNodeReveal.h"
#include "MaterialNodeValue.h"

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EditorBackend/GraphEditing/GraphNodeEditing.h>
#include <Object/AssetId.h>

namespace rocks {

class AssetIndex;

} // namespace rocks

namespace rocks::material {

class MaterialNodeCatalog;

} // namespace rocks::material

namespace rocks::nodegraph {

class GraphCommandList;

} // namespace rocks::nodegraph

namespace rocks::ui {

class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class AssetKindRegistry;
class EditorNotifications;
class GraphCanvas;
class MaterialNodeActions;
class ShellAssetBrowsing;
struct MaterialGraphEditContext;

// 노드를 두 번 누르면 할 일을 한다(Docs/Design/MaterialEditor 13.4절 MED70 — UE
// FMaterialEditor::OnNodeDoubleClicked).
//   - 색을 담는 노드(Constant3, Constant4, 벡터 파라미터, 함수 입력의 미리보기 값): 노드 아래에 색
//     선택기를 연다. 색을 놓을 때마다 undo 하나이고, 취소하면 처음 색으로 돌아간다. 이름이 같은
//     파라미터 노드의 색도 함께 바뀐다(adjust — MED71).
//   - 텍스처를 담는 노드: Asset Browser에서 그 텍스처를 보인다.
//   - 함수나 파라미터 컬렉션을 담는 노드: 그 에셋의 편집기를 연다.
//   - 이름 있는 재경유: 선언이면 사용들을, 사용이면 선언을 찾는다.
//   - 접힌 그래프: 그 안을 보인다. 안의 입력·출력 노드는 밖의 접힌 노드로 돌아간다.
// 그 밖의 노드에는 아무것도 하지 않는다. 실패는 Error 로그이고, 에셋이면 알림도 띄운다.
//
// 사용 예:
//   auto opener = SharedPtr<MaterialNodeOpener>::TryMake(allocator, allocator);
//   (void)opener.Value()->Start({.canvas = canvas, .actions = actions, .catalog = &catalog,
//                                .index = &index, .browsing = browsing, .kinds = &kinds,
//                                .notifications = notifications, .shaper = shaper});
//   ... 노드를 두 번 누르면 스스로 한다 ...
//   opener.Value()->Stop();   // 모델을 놓기 전
//
// 스레드: UI 스레드 전용이다. SharedPtr로 만든다(열린 선택기가 이 객체를 약하게 잡는다).
class MaterialNodeOpener final : public EnableSharedFromThis<MaterialNodeOpener> {
public:
    // 포인터는 Stop까지 산다. canvas와 catalog 말고는 없으면 그 일을 하지 않는다.
    struct Args {
        WeakPtr<GraphCanvas> canvas;
        WeakPtr<MaterialNodeActions> actions{};
        const material::MaterialNodeCatalog* catalog = nullptr;
        // 색을 쓰기 전에 편집을 맞춘다(Details와 같은 처리기). 없으면 그 노드만 고친다.
        GraphNodeEditing::PropertyChangeHandler adjust{};
        const AssetIndex* index = nullptr;
        ShellAssetBrowsing* browsing = nullptr;
        AssetKindRegistry* kinds = nullptr;
        EditorNotifications* notifications = nullptr;
        // 열린 편집기에서 함수의 노드를 보인다. 창보다 오래 산다.
        const MaterialNodeReveal* reveal = nullptr;
        SharedPtr<ui::TextShaper> shaper{};
    };

    explicit MaterialNodeOpener(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    MaterialNodeOpener(const MaterialNodeOpener&) = delete;
    MaterialNodeOpener& operator=(const MaterialNodeOpener&) = delete;

    // 캔버스에 처리기를 건다. 한 번만 부른다. 오류: 빠진 재료 InvalidArgument, 이미 시작함
    // AlreadyExists.
    Result<void> Start(Args&& args) noexcept;
    // 처리기를 떼고 열린 선택기를 닫는다.
    void Stop() noexcept;

    // 보이는 그래프의 node를 두 번 누른 것처럼 한다. 할 일이 없는 노드면 거짓이다.
    bool Open(Guid node) noexcept;

    // 함수 function의 편집기를 열고 node를 보인다(0이면 열기만 한다). 실패는 Open과 같이 알린다.
    // 함수를 열지 못하면 거짓이다. 그 사이 사라진 노드면 함수만 열고 참이다.
    bool OpenFunctionNode(AssetId function, Guid node) noexcept;

private:
    struct Target;

    // node에 할 일을 정한다.
    Result<Target> FindTarget(Guid node) const noexcept;
    bool OpenColorPicker(Guid node, const LinearColor& color, bool usesAlpha) noexcept;
    // node의 색을 바꾼다. 같은 색이면 아무것도 하지 않는다.
    void ApplyColor(Guid node, const LinearColor& color) noexcept;
    // node의 속성을 properties로 바꾸는 명령과 adjust가 더한 명령을 commands에 붙인다.
    Result<void> AppendColorEdit(const MaterialGraphEditContext& context, Guid node,
                                 Array<uint8>&& properties,
                                 nodegraph::GraphCommandList& commands) noexcept;
    bool OpenAsset(AssetId asset, bool showsInBrowser) noexcept;
    // 재경유 명령은 고른 노드에 하므로 node를 고르고 실행한다.
    bool FollowReroute(Guid node, bool isDeclaration) noexcept;
    void NotifyFailed(AssetId asset, StringView path, bool showsInBrowser,
                      ErrorCode error) noexcept;

    Allocator& allocator_;
    Args args_;
    // 열린 선택기가 받은 색이다(선택기는 한 번에 하나다).
    LinearColor initialColor_{};
    bool started_ = false;
};

} // namespace rocks::editor
