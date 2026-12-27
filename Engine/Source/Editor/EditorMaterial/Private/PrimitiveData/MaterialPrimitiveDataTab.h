#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialPrimitiveDataListing.h"
#include "MaterialPrimitiveDataPanel.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>

namespace rocks::ui {

class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class EditDocument;
class GraphSessionModel;

// Custom Primitive Data 탭의 재료다. document는 머티리얼의 문서다. showValues는 값을 미리보기
// 메시에 넣는다(빈 목록이면 뺀다). 모두 Stop까지 산다.
struct MaterialPrimitiveDataTabArgs {
    MaterialGraphSources sources;
    const EditDocument* document = nullptr;
    SharedPtr<GraphSessionModel> model;
    SharedPtr<ui::TextShaper> shaper;
    MaterialPrimitiveDataPanel::ChangedHandler showValues{};
};

// 머티리얼이 읽는 custom primitive data의 번호를 보이고 미리보기 값을 주는 탭이다
// (Docs/Design/MaterialEditor 13.6절 MED83–MED86 — UE Custom Primitive Data). 그래프나 부르는
// 함수가 바뀌면 다시 모은다. 탭이 가려져 있어도 미리보기 값을 쓰는 동안은 모은다.
//
// 수명: 표는 탭 생성기가 쥐어 이 객체보다 오래 살 수 있다. 소유 스레드 전용이다.
//
// 사용 예:
//   if (auto started = tab.Start(Move(args)); !started) { return started; }
//   ... 프레임마다 tab.Update(canReadGraph, isTabShown);
//   tab.Stop();   // 모델과 문서와 미리보기를 놓기 전에
class MaterialPrimitiveDataTab final {
public:
    explicit MaterialPrimitiveDataTab(Allocator& allocator) noexcept;
    ~MaterialPrimitiveDataTab() noexcept;

    MaterialPrimitiveDataTab(const MaterialPrimitiveDataTab&) = delete;
    MaterialPrimitiveDataTab& operator=(const MaterialPrimitiveDataTab&) = delete;

    // 표를 만든다. 줄은 첫 Update가 채운다. 오류: 재료가 모자람 InvalidArgument, 할당 실패.
    // 실패하면 시작하지 않은 상태다.
    Result<void> Start(MaterialPrimitiveDataTabArgs&& args) noexcept;

    // 문서와 모델에서 손을 뗀다(여러 번 불러도 된다).
    void Stop() noexcept;

    // 표다(시작하지 않았으면 null).
    const SharedPtr<MaterialPrimitiveDataPanel>& Panel() const noexcept {
        return panel_;
    }

    // 프레임마다 부른다. 그래프를 읽어도 되면(canRead) 바뀐 번호를 다시 모은다.
    void Update(bool canRead, bool isShown) noexcept;

    // 다음 Update가 할 일이 있는지다.
    bool NeedsFrames(bool canRead, bool isShown) const noexcept;

private:
    Result<void> Refresh() noexcept;

    Allocator& allocator_;
    const EditDocument* document_ = nullptr;
    SharedPtr<GraphSessionModel> model_;
    UniquePtr<MaterialPrimitiveDataListing> listing_;
    SharedPtr<MaterialPrimitiveDataPanel> panel_;
    // 마지막으로 모은 문서 revision이다(0은 아직 모으지 않았다).
    uint64 listedRevision_ = 0;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
