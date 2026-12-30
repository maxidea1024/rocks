#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphTab.h>
#include <GraphView/GraphTitleBar.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

GraphTab::GraphTab(Allocator& allocator) noexcept
    : navigator_(allocator), dockId_(allocator), title_(allocator) {
}

GraphTab::~GraphTab() noexcept = default;

} // namespace rocks::editor
