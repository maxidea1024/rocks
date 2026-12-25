#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialTextureUsage.h"

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <EditorBackend/GraphEditing/GraphNodePlace.h>

namespace rocks::ui {

class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class EditDocument;
class GraphSessionModel;
class MaterialTextureList;

// Nodes Overview 탭의 재료다. document는 머티리얼의 문서다. showNode는 노드 하나를 Details에
// 보인다(그래프의 선택은 그대로다). 모두 Stop까지 산다.
struct MaterialOverviewTabArgs {
    MaterialTextureUsage::Sources sources;
    const EditDocument* document = nullptr;
    SharedPtr<GraphSessionModel> model;
    SharedPtr<ui::TextShaper> shaper;
    Delegate<void(const GraphNodePlace&)> showNode{};
};

// 머티리얼이 읽는 텍스처와 그 수를 보이는 탭이다(Docs/Design/MaterialEditor 13.5절 MED75 — UE
// Nodes Overview). 그래프, 부르는 함수, 텍스처의 이름이 바뀌면 보일 때 다시 센다.
//
// 수명: 표는 탭 생성기가 쥐어 이 객체보다 오래 살 수 있다. 소유 스레드 전용이다.
//
// 사용 예:
//   if (auto started = tab.Start(Move(args)); !started) { return started; }
//   ... 프레임마다 tab.Update(canReadGraph, isTabShown);
//   tab.Stop();   // 모델과 문서를 놓기 전에
class MaterialOverviewTab final {
public:
    explicit MaterialOverviewTab(Allocator& allocator) noexcept;
    ~MaterialOverviewTab() noexcept;

    MaterialOverviewTab(const MaterialOverviewTab&) = delete;
    MaterialOverviewTab& operator=(const MaterialOverviewTab&) = delete;

    // 표를 만든다. 줄은 첫 Update가 채운다. 오류: 재료가 모자람 InvalidArgument, 할당 실패.
    // 실패하면 시작하지 않은 상태다.
    Result<void> Start(MaterialOverviewTabArgs&& args) noexcept;

    // 문서와 모델에서 손을 뗀다(여러 번 불러도 된다).
    void Stop() noexcept;

    // 표다(시작하지 않았으면 null).
    const SharedPtr<MaterialTextureList>& List() const noexcept {
        return list_;
    }

    // 프레임마다 부른다. 탭이 보이고(isShown) 그래프를 읽어도 되면(canRead) 바뀐 수를 다시 센다.
    void Update(bool canRead, bool isShown) noexcept;

    // 다음 Update가 할 일이 있는지다.
    bool NeedsFrames(bool canRead, bool isShown) const noexcept;

private:
    Result<void> Refresh() noexcept;

    Allocator& allocator_;
    const EditDocument* document_ = nullptr;
    SharedPtr<GraphSessionModel> model_;
    UniquePtr<MaterialTextureUsage> usage_;
    SharedPtr<MaterialTextureList> list_;
    Delegate<void(const GraphNodePlace&)> showNode_{};
    // 마지막으로 센 문서 revision이다(0은 아직 세지 않았다).
    uint64 countedRevision_ = 0;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
