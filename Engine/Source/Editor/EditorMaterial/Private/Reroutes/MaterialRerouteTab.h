#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../GraphTools/MaterialReroutes.h"
#include "MaterialRerouteEntries.h"

#include <Base/Guid.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks::ui {

class MenuBuilder;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class EditDocument;
class GraphPalette;
class GraphSessionModel;

// Named Reroutes 탭의 재료다. document는 머티리얼의 문서이고 Stop까지 산다.
struct MaterialRerouteTabArgs {
    const EditDocument* document = nullptr;
    SharedPtr<GraphSessionModel> model;
    SharedPtr<ui::TextShaper> shaper;
    // 두 번 누른 선언을 보인다.
    Delegate<void(const MaterialNodePlace&)> showDeclaration{};
    // 메뉴에서 고른 선언의 사용 노드를 찾아 보인다.
    Delegate<void(Guid)> showUsages{};
};

// 머티리얼의 이름 있는 재경유를 보이는 탭이다(Docs/Design/MaterialEditor 13.6절 MED81 — UE
// SMaterialNamedReroutesPanel). 끌어 놓으면 사용 노드를 만들고, 두 번 누르면 선언으로 간다. 오른쪽
// 버튼 메뉴는 사용 노드를 찾는다. 그래프가 바뀌면 보일 때 다시 모은다.
//
// 수명: 목록은 탭 생성기가 쥐어 이 객체보다 오래 살 수 있다. 소유 스레드 전용이다.
//
// 사용 예:
//   if (auto started = tab.Start(Move(args)); !started) { return started; }
//   ... 프레임마다 tab.Update(canReadGraph, isTabShown);
//   tab.Stop();   // 모델과 문서를 놓기 전에
class MaterialRerouteTab final {
public:
    explicit MaterialRerouteTab(Allocator& allocator) noexcept;
    ~MaterialRerouteTab() noexcept;

    MaterialRerouteTab(const MaterialRerouteTab&) = delete;
    MaterialRerouteTab& operator=(const MaterialRerouteTab&) = delete;

    // 빈 목록을 만든다. 줄은 첫 Update가 채운다. 오류: 재료가 모자라거나 이미 시작함
    // InvalidArgument, 할당 실패. 실패하면 시작하지 않은 상태다.
    Result<void> Start(MaterialRerouteTabArgs&& args) noexcept;

    // 문서와 모델에서 손을 떼고 목록을 비운다(여러 번 불러도 된다).
    void Stop() noexcept;

    // 목록이다(시작하지 않았으면 null).
    const SharedPtr<GraphPalette>& List() const noexcept {
        return list_;
    }

    // 프레임마다 부른다. 탭이 보이고(isShown) 그래프를 읽어도 되면(canRead) 바뀐 선언을 다시
    // 모은다.
    void Update(bool canRead, bool isShown) noexcept;

    // 다음 Update가 할 일이 있는지다.
    bool NeedsFrames(bool canRead, bool isShown) const noexcept;

private:
    Result<void> Refresh() noexcept;
    void ExtendMenu(const nodegraph::GraphActionEntry& entry, ui::MenuBuilder& menu) noexcept;

    Allocator& allocator_;
    const EditDocument* document_ = nullptr;
    SharedPtr<GraphSessionModel> model_;
    SharedPtr<GraphPalette> list_;
    // 목록이 글을 빌린다.
    MaterialRerouteEntries entries_;
    Delegate<void(const MaterialNodePlace&)> showDeclaration_;
    Delegate<void(Guid)> showUsages_;
    // 마지막으로 모은 문서 revision이다(0은 아직 모으지 않았다).
    uint64 readRevision_ = 0;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
