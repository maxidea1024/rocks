#pragma once

#include <Base/Guid.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>

namespace rocks {

class NamePool;

} // namespace rocks

namespace rocks::nodegraph {

class GraphReadView;
struct Graph;
struct GraphNode;

} // namespace rocks::nodegraph

namespace rocks::material {

class MaterialNodeCatalog;

} // namespace rocks::material

namespace rocks::editor {

class GraphViewModel;
class MaterialAssetTitles;

// 뷰포트로 보는 노드를 고른다(Docs/Design/MaterialEditor 12.5b절 MED51 — UE SetPreviewExpression).
// 창마다 하나다. 제목의 눈 단추, 노드 메뉴와 단축키가 모두 Toggle을 부른다. 문서를 바꾸지 않는다.
//
// 사용 예(창 짓기):
//   auto viewing = SharedPtr<MaterialNodeViewing>::TryMake(
//       allocator, allocator,
//       MaterialNodeViewing::Args{.model = model, .catalog = catalog, .readRevision = revision,
//                                 .isAvailable = available, .show = show});
//   viewing.Value()->Toggle(node);   // 보인다. 한 번 더 부르면 멈춘다
//   viewing.Value()->Update();       // 프레임마다
//   viewing.Value()->Release();      // 문서를 닫기 전
//
// 수명: 명령과 메뉴는 이 객체를 약하게 잡는다(창보다 오래 산다). Release 뒤에는 아무것도 하지
// 않는다. catalog는 Release까지 산다. 스레드: UI 스레드 전용이다.
class MaterialNodeViewing final {
public:
    struct Args {
        SharedPtr<GraphViewModel> model{};
        const material::MaterialNodeCatalog& catalog;
        // 문서의 revision이다. 바뀌었을 때만 노드가 남아 있는지 본다.
        Delegate<uint64()> readRevision{};
        // 노드를 볼 수 있는 창인가다(읽기 전용 에셋에는 미리보기 사본이 없다).
        Delegate<bool()> isAvailable{};
        // 볼 노드를 바꾼다. 둘째 인자는 뷰포트의 띠에 쓸 글이다. 멈추면 0과 빈 글이다. 거짓이면
        // 바꾸지 못했고 앞에 보던 대로다. 멈추기는 늘 된다.
        Delegate<bool(Guid, const Text&)> show{};
        // 고른 노드가 없을 때 보일 노드다(함수의 출력 — 15.6절). 앞에 준 노드를 받아, 아직 있으면
        // 그대로 돌려준다. 0이면 그래프 전체다. 없으면 늘 그래프 전체다(머티리얼).
        Delegate<Guid(Guid)> readDefault{};
        // 띠의 노드 이름에 에셋 이름을 넣는다(없으면 문서의 이름만 쓴다).
        SharedPtr<MaterialAssetTitles> titles{};
    };

    MaterialNodeViewing(Allocator& allocator, Args&& args) noexcept;

    MaterialNodeViewing(const MaterialNodeViewing&) = delete;
    MaterialNodeViewing& operator=(const MaterialNodeViewing&) = delete;

    // 볼 수 있는 노드인가다: 출력이 있는 머티리얼 노드와 재경유 점이다. 결과 노드, 접힌 그래프와
    // 그 경계, 그래프에 없는 노드는 거짓이다.
    bool CanView(Guid node) const noexcept;
    // 노드 메뉴에 항목을 두는가다. UE처럼 Static Bool과 Static Bool Parameter에는 두지
    // 않는다(단축키는 된다).
    bool HasMenuEntry(Guid node) const noexcept;
    // 지금 고를 수 있는가다. 거짓이면 Toggle은 아무것도 하지 않는다.
    bool IsAvailable() const noexcept;

    // node를 보이거나, 이미 보이고 있으면 멈춘다(처음 보이던 노드나 그래프 전체로 돌아간다). 볼 수
    // 없는 노드와 0이면 멈춘다. Break Material
    // Attributes는 그 입력에 이어진 노드를 대신 본다.
    void Toggle(Guid node) noexcept;
    // node를 고르면 멈추는가다(메뉴가 Start와 Stop을 가른다).
    bool IsViewing(Guid node) const noexcept;

    // 고른 노드가 없어 처음 노드(readDefault)를 보이는가다. 멈출 것이 없다.
    bool IsViewingDefault() const noexcept {
        return !(viewed_ == Guid{}) && viewed_ == default_;
    }

    // 고른 노드가 없을 때 보이는 노드다(없으면 0 — 머티리얼 창은 늘 0이다).
    Guid DefaultNode() const noexcept {
        return default_;
    }

    // 지금 보이는 노드다(처음 노드도 센다. 없으면 0).
    Guid ViewedNode() const noexcept {
        return viewed_;
    }

    // 보이는 노드가 사라졌거나 볼 수 없는 창이 되었으면 멈추고, 제목이 바뀌었으면 띠를 고친다
    // (에셋의 이름만 바뀐 때도). 처음 노드가 사라지면 다음 것을 보인다. 그래프를 읽어도 되는
    // 프레임에 부른다.
    void Update() noexcept;
    // 멈추고 모델을 놓는다(여러 번 불러도 된다). show를 부르지 않는다.
    void Release() noexcept;

private:
    // 띠의 이름이 바뀌었을 수 있으면 달라지는 번호다.
    uint64 NamesRevision() const noexcept;
    bool IsViewable(const NamePool& names, const nodegraph::GraphNode& node) const noexcept;
    // node가 있는 그래프다(없으면 null).
    static const nodegraph::Graph* GraphOf(const nodegraph::GraphReadView& view,
                                           Guid node) noexcept;
    // node를 고르면 보일 노드와 그 제목이다. 볼 수 없으면 비어 있다. followsBreak가 거짓이면
    // Break Material Attributes도 그대로 본다. 오류: 읽지 못함.
    Result<Optional<Guid>> Find(Guid node, bool followsBreak, String& title) const noexcept;
    // node를 보인다. 0이면 그래프 전체다. 처음 노드에는 띠가 없다. 보이지 못했으면 거짓이다.
    bool Show(Guid node, String&& title) noexcept;
    // 고른 노드 보기를 멈춘다.
    void Stop() noexcept;
    // 문서가 바뀌었으면 처음 노드를 다시 정하고, 고른 노드가 없으면 보인다.
    void FollowDefault() noexcept;

    Allocator& allocator_;
    Args args_;
    Guid viewed_{};
    // 고른 노드가 없을 때 보일 노드다(없으면 0).
    Guid default_{};
    uint64 defaultRevision_ = 0;
    // 마지막으로 보이려 한 처음 노드다(보이지 못한 노드를 프레임마다 다시 하지 않는다).
    Guid offeredDefault_{};
    String title_;
    uint64 seenRevision_ = 0;
    // 띠를 만들 때 본 에셋 이름의 번호다.
    uint64 seenNames_ = 0;
    // 읽지 못한 revision이다(같은 까닭을 프레임마다 남기지 않는다).
    uint64 failedRevision_ = 0;
};

} // namespace rocks::editor
