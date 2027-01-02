#pragma once

#include "../Subgraph/PlantGraphNavigator.h"

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <EditorFramework/MessageLog/MessageLogListSource.h>
#include <EditorFramework/MessageLog/MessageLogListing.h>
#include <Localization/Text.h>

namespace rocks::nodegraph {

struct GraphDiagnostic;

} // namespace rocks::nodegraph

namespace rocks::editor {

class GraphCanvas;

} // namespace rocks::editor

namespace rocks::plant {

// Messages 탭의 목록이다(Docs/Design/Foliage 21.4절). 계산의 문제를 줄로 복사해 쥔다. 줄을 열면 그
// 노드로 간다. Subgraph 안의 문제면 그 그래프의 창을 연다.
//
// 사용 예:
//   PlantGraphMessages messages(allocator, WeakPtr<editor::GraphCanvas>(canvas), navigator);
//   view->SetSource(&messages);
//   ...
//   if (auto shown = messages.Show(diagnostics.items.View(), places.View()); shown) {
//       view->Refresh();
//   }
//   ...
//   view->SetSource(nullptr);   // view가 더 오래 살 수 있다
//
// UI 스레드 전용이다.
class PlantGraphMessages final : public editor::MessageLogListing,
                                 public editor::MessageLogListSource {
public:
    // navigator는 없어도 되고, 있으면 이 값보다 오래 산다.
    PlantGraphMessages(Allocator& allocator, WeakPtr<editor::GraphCanvas> canvas,
                       const PlantGraphNavigator* navigator = nullptr) noexcept;

    PlantGraphMessages(const PlantGraphMessages&) = delete;
    PlantGraphMessages& operator=(const PlantGraphMessages&) = delete;

    // places는 줄을 열면 갈 다른 그래프의 자리이고 items와 차례가 같다. 모자라거나 asset이 0이면
    // 캔버스의 노드로 간다. 노드의 이름은 지금 문서에서 읽는다. 캔버스가 없으면 이름 없이 보인다.
    // 오류: 문서 읽기와 할당의 오류. 실패하면 앞의 목록이다.
    Result<void> Show(Span<const nodegraph::GraphDiagnostic> items,
                      Span<const PlantGraphPlace> places = {}) noexcept;

    // 보일 listing은 늘 자신이라, 두 부모의 Version을 값 하나로 구현한다.
    uint64 Version() const noexcept override {
        return version_;
    }

    editor::MessageLogListing* Listing() const noexcept override {
        return self_;
    }

    usize Count() const noexcept override {
        return lines_.Size();
    }

    editor::MessageLogMessageView At(usize index) const noexcept override;
    Result<void> AppendCopyText(usize index, StringBuilderBase& out) const noexcept override;
    bool CanOpen(usize index) const noexcept override;
    void Open(usize index) noexcept override;
    Text OpenLabel(usize index) const noexcept override;

private:
    struct Line {
        explicit Line(Allocator& allocator) noexcept : text(allocator), node(allocator) {
        }

        editor::MessageLogSeverity severity = editor::MessageLogSeverity::Error;
        Guid graphId{};
        Guid nodeId{};
        PlantGraphPlace place;
        String text;
        // 노드의 제목 첫 줄이다. 노드가 없으면 비어 있다.
        String node;
    };

    Result<void> ReadNodeName(const nodegraph::GraphDiagnostic& item, String& out) const noexcept;

    Allocator& allocator_;
    editor::MessageLogListing* self_ = this;
    WeakPtr<editor::GraphCanvas> canvas_;
    const PlantGraphNavigator* navigator_ = nullptr;
    Array<Line> lines_;
    uint64 version_ = 1;
};

} // namespace rocks::plant
