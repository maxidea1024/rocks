#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Localization/Text.h>
#include <NodeGraphTools/GraphActions.h>
#include <UiCore/KeyChord.h>

namespace rocks::nodegraph {

class NodeTypeRegistry;

} // namespace rocks::nodegraph

namespace rocks::ui {

class BindingManager;
class CommandSet;

} // namespace rocks::ui

namespace rocks::editor {

// 키로 노드를 만드는 명령들을 set에 정의한다(Docs/Design/MaterialEditor 9.2절 MEN4 — UE 기본 키).
// 이미 있는 명령은 둔다. 오류: 할당 실패.
Result<void> DefineMaterialNodeCommands(ui::CommandSet& set) noexcept;

// 키와 머티리얼 노드를 잇는다(MEN4 — UE FMaterialEditorSpawnNodeCommands). 사용자가 바꾼 단축키를
// 따른다.
//
// 사용 예:
//   MaterialNodeKeys keys(allocator);
//   if (auto started = keys.Start(registry, set, bindings, changed); !started) { ... }
//   canvas.SetNodeKeySource(GraphCanvas::NodeKeySource::CreateLambda(
//       [&keys](const ui::KeyChord& chord) noexcept { return keys.EntryOf(chord); }));
//
// 수명: bindings는 Stop까지 산다. 항목의 글은 정적이다. 소유 스레드 전용이다.
class MaterialNodeKeys final {
public:
    using ChangedHandler = Delegate<void()>;

    explicit MaterialNodeKeys(Allocator& allocator) noexcept;
    ~MaterialNodeKeys() noexcept;

    MaterialNodeKeys(const MaterialNodeKeys&) = delete;
    MaterialNodeKeys& operator=(const MaterialNodeKeys&) = delete;

    // set은 DefineMaterialNodeCommands로 채운 셋이다. changed는 단축키가 바뀔 때마다 부른다. 오류:
    // 두 번 부르면 AlreadyExists, 빈 set InvalidArgument, 등록부에 없는 종류 NotFound(Error 로그),
    // 할당 실패.
    Result<void> Start(const nodegraph::NodeTypeRegistry& registry,
                       const SharedPtr<const ui::CommandSet>& set, ui::BindingManager& bindings,
                       ChangedHandler&& changed) noexcept;
    // 알림을 끊는다. 그 뒤 EntryOf와 TextOf는 늘 비었다.
    void Stop() noexcept;

    // chord로 만드는 노드의 항목이다(조합 키까지 같아야 한다 — 없으면 빈 Optional).
    Optional<nodegraph::GraphActionEntry> EntryOf(const ui::KeyChord& chord) const noexcept;
    // 항목의 노드를 만드는 키의 글이다. 함수 항목(hostItem)과 키가 없는 노드는 빈 Text다.
    Text TextOf(const nodegraph::GraphActionEntry& entry) const noexcept;

private:
    SharedPtr<const ui::CommandSet> set_;
    ui::BindingManager* bindings_ = nullptr;
    DelegateHandle changed_{};
    // 명령 표와 같은 차례의 노드 종류다.
    Array<Name> types_;
};

} // namespace rocks::editor
