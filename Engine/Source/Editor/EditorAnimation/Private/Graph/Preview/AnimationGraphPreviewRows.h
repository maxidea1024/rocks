#pragma once

#include "../../Details/AnimationCells.h"

#include <AnimationGraph/AnimationGraphValue.h>
#include <AnimationGraph/AnimationValueType.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Text.h>
#include <ToolElements/PropertyGrid/PropertyGridSource.h>

namespace rocks {

class NamePool;

} // namespace rocks

namespace rocks::ui {

class Element;
class SuggestionTextBox;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationGraphPreview;
struct AnimationGraphPreviewGroup;

// Preview Parameters의 줄이다(Docs/Design/AnimationGraph 23.7절): 이 그래프의 파라미터, 부르는
// 노드마다 그 그래프의 파라미터, 전이 요청. 줄의 구조는 Sync가 옮겨 두고, 값은 칸이 미리 보기에서
// 바로 읽고 쓴다. 칸의 콜백은 이 객체를 약하게 잡는다. 격자보다 오래 산다. UI 스레드 전용이다.
//
// 사용 예:
//   auto rows = SharedPtr<AnimationGraphPreviewRows>::TryMake(allocator, allocator,
//       AnimationGraphPreviewRows::Args{.preview = preview, .names = names, .ui = ui});
//   if (rows.Value()->Sync()) { (void)grid->Refresh(); } else { rows.Value()->ShowValues(); }
class AnimationGraphPreviewRows final : public ui::PropertyGridSource,
                                        public EnableSharedFromThis<AnimationGraphPreviewRows> {
public:
    struct Args {
        SharedPtr<AnimationGraphPreview> preview{};
        // 문서의 이름이 든 pool이다.
        NamePool* names = nullptr;
        InspectorRowUi ui{};
    };

    AnimationGraphPreviewRows(Allocator& allocator, Args&& args) noexcept;
    ~AnimationGraphPreviewRows() noexcept override;

    AnimationGraphPreviewRows(const AnimationGraphPreviewRows&) = delete;
    AnimationGraphPreviewRows& operator=(const AnimationGraphPreviewRows&) = delete;

    // 미리 보기를 놓고 줄을 비운다. 그 뒤 칸의 입력은 아무 일도 하지 않는다.
    void Release() noexcept;

    // 파라미터의 구조가 줄과 다른지다. 값을 끄는 동안에는 거짓이다. 끌던 칸이 사라지지 않게 놓을
    // 때까지 미룬다.
    bool NeedsSync() const noexcept;
    // NeedsSync면 줄을 다시 담고 참이다. 그때는 격자를 다시 지어야 한다. 담지 못하면 Error 로그를
    // 남기고 앞의 줄을 둔다.
    bool Sync() noexcept;
    // 살아 있는 칸을 지금 값으로 맞춘다.
    void ShowValues() noexcept;

    bool IsDragging() const noexcept;
    // 부르는 노드의 핀이 값을 정하는 줄이 있는지다. 그런 값은 재생하는 동안 바뀐다.
    bool HasPins() const noexcept {
        return table_.hasPins;
    }

    // 요청할 이름이나 유지 시간을 고칠 때마다 커진다.
    uint64 RequestRevision() const noexcept {
        return requestRevision_;
    }

    // 요청할 이름을 쳤고 그래프가 돌고 있는지다.
    bool CanRequest() const noexcept;

    // 줄의 키다. 없으면 0이다. GroupKey의 0번은 이 그래프의 것이다.
    uint64 ParameterKey(uint32 scope, Name name, AnimationValueType type) const noexcept;
    static uint64 GroupKey(uint32 scope) noexcept;
    static uint64 RequestKey() noexcept;
    static uint64 RequestNameKey() noexcept;
    static uint64 RequestLifetimeKey() noexcept;

    // 요청할 이름을 치는 칸이다. 아직 없으면 비어 있다(시험).
    SharedPtr<ui::SuggestionTextBox> RequestNameBox() const noexcept;

    // --- PropertyGridSource ---
    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    uint32 ChildCount(uint64 parent) const noexcept override;
    uint64 ChildKey(uint64 parent, uint32 index) const noexcept override;
    bool Describe(uint64 key, ui::PropertyGridItem& out) const noexcept override;
    Result<SharedPtr<ui::Element>> MakeValueElement(const ui::PropertyGridItem& item,
                                                    Allocator& allocator) noexcept override;
    Result<SharedPtr<ui::Element>> MakeWholeRowElement(const ui::PropertyGridItem& item,
                                                       Allocator& allocator) noexcept override;
    void OnResetToDefault(uint64 key) noexcept override;
    bool InitialExpansion(const ui::PropertyGridItem& item, bool advanced,
                          bool defaultExpanded) const noexcept override;

private:
    using ElementResult = Result<SharedPtr<ui::Element>>;

    enum class RowKind : uint8 {
        Group,
        Parameter,
        // 읽지 못한 그래프의 안내다.
        Unreadable,
        RequestGroup,
        RequestName,
        RequestLifetime
    };

    // 칸이 읽고 쓰는 파라미터다. 줄을 다시 담아도 칸이 살아 있는 동안 그대로다.
    struct Target {
        uint32 scope = 0;
        Name name;
        AnimationValueType type = AnimationValueType::Float;
        // 이름 앞에 붙는 경로다.
        Name path;
        bool isPin = false;
    };

    struct Row {
        explicit Row(Allocator& allocator) noexcept : label(allocator) {
        }

        uint64 key = 0;
        RowKind kind = RowKind::Parameter;
        // 범주면 참이고 그 안의 묶음이면 거짓이다.
        bool isRoot = false;
        Target target;
        String label;
        Text toolTip;
        // Table::children에서 자식이 있는 곳이다.
        uint32 firstChild = 0;
        uint32 childCount = 0;
    };

    struct Table {
        explicit Table(Allocator& allocator) noexcept
            : rows(allocator), roots(allocator), children(allocator), indexOf(allocator) {
        }

        Array<Row> rows;
        // rows의 번호다.
        Array<uint32> roots;
        Array<uint32> children;
        HashMap<uint64, uint32> indexOf;
        bool hasPins = false;
    };

    // 살아 있는 칸 하나다. 칸의 콜백이 쥔다.
    struct Cell {
        Target target;
        WeakPtr<ui::Element> element;
        // 끌기 전에 준 값이 있었는지다.
        bool wasGiven = false;
    };

    const Row* FindRow(uint64 key) const noexcept;
    Result<void> Collect(Table& out) const noexcept;
    // 묶음과 그 안의 줄을 더한다. groupRows는 묶음마다 그 줄의 번호다.
    Result<void> AddGroups(Span<const AnimationGraphPreviewGroup> groups,
                           Table& out) const noexcept;
    Result<void> FillGroup(Span<const AnimationGraphPreviewGroup> groups, uint32 group,
                           Span<const uint32> groupRows, Table& out) const noexcept;
    Result<void> AddRequest(Table& out) const noexcept;
    // row를 더하고 번호를 돌려준다.
    static Result<uint32> AddRow(Table& table, Row&& row) noexcept;
    static Result<void> AddChild(Table& table, Row&& row) noexcept;

    // 값을 고칠 수 있는지다. 핀이 정하는 값과, 다른 캐릭터를 따라 하는 동안의 값은 보이기만 한다.
    bool CanWrite(const Target& target) const noexcept;
    Delegate<bool()> AskCanWrite(const SharedPtr<Cell>& cell) noexcept;
    // 칸에 보일 값이다. 알 수 없으면 비어 있다.
    Optional<AnimationGraphValue> Read(const Target& target) const noexcept;
    bool IsGiven(const Target& target) const noexcept;
    // 문서에 아직 있는 파라미터인지다. 이름이 바뀐 뒤 늦게 확정된 칸의 글을 옛 이름에 쓰지 않는다.
    bool IsDeclared(const Target& target) const noexcept;
    // 지금 값의 한 칸만 바꿔 준다.
    void WriteAxis(const Target& target, uint32 axis, double value) noexcept;
    void WriteBool(const Target& target, bool value) noexcept;
    void WriteName(const Target& target, StringView text) noexcept;
    Result<void> ReadNameText(const Target& target, String& out) const noexcept;
    void Drag(const SharedPtr<Cell>& cell, AnimationCellDrag step) noexcept;

    ElementResult MakeParameter(const Target& target, Allocator& allocator) noexcept;
    ElementResult MakeScalar(const SharedPtr<Cell>& cell, Allocator& allocator) noexcept;
    ElementResult MakeAxes(const SharedPtr<Cell>& cell, Allocator& allocator) noexcept;
    ElementResult MakeBool(const SharedPtr<Cell>& cell, Allocator& allocator) noexcept;
    ElementResult MakeName(const SharedPtr<Cell>& cell, Allocator& allocator) noexcept;
    ElementResult MakeRequestName(Allocator& allocator) noexcept;
    ElementResult MakeRequestLifetime(Allocator& allocator) noexcept;

    // 칸에 보이는 이름이다. 목록을 위아래로 고르는 동안에는 칸이 바뀐 것을 알리지 않는다.
    StringView RequestName() const noexcept;
    void SetRequestName(StringView text) noexcept;
    void SuggestNames(StringView typed, Array<String>& out) const noexcept;
    void Request() noexcept;

    Allocator& allocator_;
    Args args_;
    AnimationCells cells_;
    Table table_;
    // 줄에 담은 트리의 구조다.
    Optional<uint64> shape_;
    WeakPtr<Cell> dragged_;
    // 핀이 정하는 줄의 툴팁 끝에 붙는다. 격자가 가리킨다.
    Text pinNote_;
    // 다른 캐릭터를 따라 하는 동안의 것이다.
    Text followNote_;
    String requestName_;
    double requestLifetime_;
    uint64 requestRevision_ = 0;
    WeakPtr<ui::SuggestionTextBox> requestBox_;
};

} // namespace rocks::editor
