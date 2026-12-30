#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EditorFramework/Shell/AssetDetailsLayout.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <SoundGraph/SoundGraphTypes.h>
#include <SoundGraphTools/SoundGraphMembers.h>

namespace rocks::soundgraph {

class SoundGraphCatalog;

} // namespace rocks::soundgraph

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

// SoundGraphNodeLayout의 재료다. catalog는 배치보다 오래 산다.
struct SoundGraphNodeLayoutArgs {
    const soundgraph::SoundGraphCatalog* catalog = nullptr;
    // SoundGraphPatch의 창인지다(Patch에서만 쓰는 타입을 보인다).
    bool patch = false;
    // 멤버를 고칠 수 있는지다(읽기 전용이면 거짓).
    Delegate<bool()> canEdit{};
    // 보이는 멤버의 타입을 바꾼다. 바꾸지 못했으면 거짓이다.
    Delegate<bool(soundgraph::SoundPinType type)> setType{};
};

// SoundGraph 노드의 Inspector 배치다(Docs/Design/AudioSystem 3.60a.9절 — UE
// FMetasoundInputDetailCustomization 등): 입력·값 출력·변수는 이름과 타입과 기본값, 상수는 값만
// 보인다. 속성에는 타입마다 값 필드가 따로 있어, 노드 타입이 쓰는 필드 하나만 행으로 둔다. 다른
// 노드는 속성 필드 그대로다.
//
// 사용 예(창):
//   args.instanceLayouts = layout->Layouts();   // 세부 공장에 줄 AssetDetailsArgs
//   ...
//   layout->Sync();                             // 프레임마다
//
// 수명: 세부 내용을 놓은(release) 뒤 놓는다. 행 위젯은 더 오래 살아도 된다. UI 스레드 전용이다.
class SoundGraphNodeLayout final : public EnableSharedFromThis<SoundGraphNodeLayout> {
public:
    SoundGraphNodeLayout(Allocator& allocator, SoundGraphNodeLayoutArgs&& args) noexcept;

    SoundGraphNodeLayout(const SoundGraphNodeLayout&) = delete;
    SoundGraphNodeLayout& operator=(const SoundGraphNodeLayout&) = delete;

    // 보기에 걸 배치다. 보기가 빌리므로 이 객체가 쥔다.
    Span<const InspectorInstanceLayout> Layouts() const noexcept {
        return layouts_;
    }

    // 고칠 수 있는지가 바뀌었으면 행을 다시 짓게 한다.
    void Sync() noexcept;

private:
    // 보이는 노드들의 공통점이다.
    struct Shown {
        soundgraph::SoundDocumentRole role = soundgraph::SoundDocumentRole::Input;
        soundgraph::SoundPinType type = soundgraph::SoundPinType::Float;
        // 모두 이 배치가 다루는 노드인지다(아니면 필드 그대로 보인다).
        bool handled = false;
        // 한 멤버의 노드들인지다(상수는 아니다).
        bool oneMember = false;
        // 값 타입이 같고, 모두 상수이거나 모두 같은 종류의 멤버인지다(값 행이 같은 뜻이다).
        bool sameValue = false;
    };

    InspectorInstanceLayout MakeLayout() noexcept;
    Result<void> Customize(InspectorLayoutBuilder& layout) noexcept;
    Result<Shown> ReadShown(InspectorLayoutBuilder& layout) const noexcept;
    Result<void> AddFieldRow(InspectorLayoutBuilder& layout, StringView category, StringView tag,
                             StringView field) noexcept;
    Result<void> AddTypeRow(InspectorLayoutBuilder& layout, const Shown& shown) noexcept;
    // 콤보에 보일 원소 타입과 배열 타입을 모은다.
    Result<void> CollectTypes(soundgraph::SoundGraphMemberKind kind) noexcept;
    Result<SharedPtr<ui::Element>> MakeTypeCell(Allocator& allocator) noexcept;
    bool HasArrayType(soundgraph::SoundPinType element) const noexcept;
    bool CanEdit() const noexcept;
    // 콤보에서 at번째 원소 타입을 골랐다.
    void ChooseElement(usize at) noexcept;
    void ChooseArray(bool array) noexcept;
    void SetType(soundgraph::SoundPinType type) noexcept;

    SoundGraphNodeLayoutArgs args_;
    InspectorInstanceLayout layouts_[1];
    InspectorRefreshRequest refresh_;
    InspectorRowUi rowUi_{};
    // 보이는 멤버가 될 수 있는 타입이다. elements_는 배열이 아닌 것만 이름순이다.
    Array<soundgraph::SoundPinType> types_;
    Array<soundgraph::SoundPinType> elements_;
    soundgraph::SoundPinType type_ = soundgraph::SoundPinType::Float;
    // 행을 지을 때 고칠 수 있었는지다.
    bool shownEditable_ = true;
};

} // namespace rocks::editor
