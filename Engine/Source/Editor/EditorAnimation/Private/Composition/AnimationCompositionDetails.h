#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <EditorFramework/Shell/AssetDetailsLayout.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Text.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationCells;
class AnimationCompositionEdits;

// 컴포지션 에셋의 속성 화면 배치다(Docs/Design/AnimationComposition 13.14.8절). 이름을 적는 필드를
// 고르는 칸으로 바꾸고, 문제가 가리키는 행에 까닭을 붙인다. UI 스레드 전용이다.
//
// 사용 예(창이 details를 쥔다):
//   details->Start({.edits = &edits, .packages = &packages, .cells = &cells});
//   args.instanceLayouts = details->Layouts();   // AssetDetailsArgs
class AnimationCompositionDetails final : public EnableSharedFromThis<AnimationCompositionDetails> {
public:
    // 포인터는 Release까지 산다.
    struct StartArgs {
        AnimationCompositionEdits* edits = nullptr;
        EditorPackageSet* packages = nullptr;
        AnimationCells* cells = nullptr;
    };

    explicit AnimationCompositionDetails(Allocator& allocator) noexcept;
    ~AnimationCompositionDetails() noexcept;

    AnimationCompositionDetails(const AnimationCompositionDetails&) = delete;
    AnimationCompositionDetails& operator=(const AnimationCompositionDetails&) = delete;

    void Start(StartArgs&& args) noexcept;
    // 그 뒤 남은 행은 아무 일도 하지 않는다.
    void Release() noexcept;

    // 이 객체의 것이다. 속성 화면이 놓일 때까지 이 객체도 살아야 한다.
    Span<const InspectorInstanceLayout> Layouts() const noexcept {
        return Span<const InspectorInstanceLayout>(layouts_, 1);
    }

    // 고를 이름이나 문제가 바뀌었으면 다시 짓게 한다.
    void Refresh() noexcept;

private:
    // 목록에서 고르는 이름이다.
    enum class NameField : uint8 {
        BlendInProfile,
        BlendOutProfile,
        TimeStretchCurve,
        SyncSlot,
    };

    static constexpr usize NameFieldCount = 4;

    // 행의 구성을 정하는 값이다.
    struct Shape {
        explicit Shape(Allocator& allocator) noexcept
            : profiles(allocator), curves(allocator), slots(allocator) {
        }

        bool operator==(const Shape& other) const noexcept;

        // BlendMask가 아닌 블렌드 프로필, 컴포지션의 커브, 슬롯 줄이다.
        Array<Name> profiles;
        Array<Name> curves;
        Array<Name> slots;
        // NameField의 지금 값이다.
        Name values[NameFieldCount]{};
        // 문제가 있는 행이다. 비트의 번호는 구현의 표의 자리다.
        uint32 issues = 0;
        bool hasSyncGroup = false;
    };

    Result<void> ReadShape(Shape& out) const noexcept;
    Result<void> Customize(InspectorLayoutBuilder& layout) noexcept;
    Result<void> AddNameRow(InspectorLayoutBuilder& layout, NameField field) noexcept;
    Result<SharedPtr<ui::Element>> MakeNameCell(NameField field, Allocator& allocator) noexcept;
    // 필드 경로의 행에 붙일 까닭이다. 문제가 없으면 빈 Text다.
    Text FindIssueText(usize row) const noexcept;

    Span<const Name> NamesOf(NameField field) const noexcept;
    Optional<uint32> ReadName(NameField field) const noexcept;
    void WriteName(NameField field, uint32 choice) noexcept;
    bool CanEdit() const noexcept;

    Allocator& allocator_;
    StartArgs args_{};
    InspectorInstanceLayout layouts_[1]{};
    // 마지막으로 지을 때의 것이다.
    InspectorRowUi rowUi_{};
    InspectorRefreshRequest refresh_{};
    Shape shape_;
};

} // namespace rocks::editor
