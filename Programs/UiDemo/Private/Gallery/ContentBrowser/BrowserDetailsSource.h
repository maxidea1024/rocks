#pragma once

#include "BrowserItem.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Math/Color.h>
#include <Core/Text/String.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class ColorThemeStore;
class TextShaper;

} // namespace rocks::ui

namespace rocks::ui::gallery {

// 속성 번호 구간 [first, last)이다(범주·안 묶음이 보이는 속성).
struct BrowserPropertyRange {
    usize first = 0;
    usize last = 0;
};

// 견본 Content Browser Details의 이름·값 격자 원본이다(Docs/Design/UiToolkit 16.14절 — PGM).
// 고른 견본 자산 형식에 맞는 속성을 범주로 보인다: Asset(Type·Path 읽기 전용 — 고른 것이 없으면
// "-"), 형식별 넷(General·둘째·셋째·넷째 — 셋째 안에 묶음 두 단계). 값 종류는 글자·체크 상자·숫자·
// 선택·참조(형식 아이콘 + 콤보)·색·배열이다. 값은 견본 안에서만 바뀌고 저장하지 않는다(같은 자산을
// 다시 고르면 값이 남는다 — 다른 자산을 고르면 처음 값). 속성·원소 키에는 자산 id가 들고, 범주·안
// 묶음 키는 이름으로 정한다(UE처럼 범주 이름으로 펼침을 기억한다).
class BrowserDetailsSource final : public PropertyGridSource {
public:
    // 형식별 속성 수(General 넷 + 나머지 열둘)다.
    static constexpr usize GeneralPropertyCount = 4;
    static constexpr usize AdditionalPropertyCount = 12;
    static constexpr usize PropertyCount = GeneralPropertyCount + AdditionalPropertyCount;
    // 형식별 범주(General·둘째·셋째·넷째)·셋째 범주 안 묶음(두 단계) 수다.
    static constexpr usize CategoryCount = 4;
    static constexpr usize NestedGroupCount = 2;

    BrowserDetailsSource(Allocator& allocator, SharedPtr<TextShaper> shaper, Platform platform,
                         ColorThemeStore* colorThemes) noexcept;

    // 격자를 붙인다(값 콜백이 상태를 다시 읽는다 — 격자가 먼저 풀리면 nullptr로).
    void SetGrid(PropertyGrid* grid) noexcept;
    // item(없으면 Asset 범주만 "-")의 속성을 보이게 한다. path는 Path 행 글자다. 같은 자산이면 값을
    // 그대로 둔다. 격자 Refresh는 호출자 몫이다. 글자 할당 실패는 OutOfMemory다.
    Result<void> SetItem(const BrowserItem* item, StringView path) noexcept;

    // 이름이 name인 속성·배열 원소·셋째 범주 안 묶음의 키다(없으면 0 — 시험용).
    uint64 PropertyKey(StringView name) const noexcept;
    uint64 ElementKey(StringView name, usize element) const noexcept;
    uint64 NestedGroupKey(usize nested) const noexcept;
    // 이름이 name인 속성의 지금 값 글자다(없으면 빈 글자 — 시험용).
    StringView DisplayText(StringView name) const noexcept;

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    uint32 ChildCount(uint64 parent) const noexcept override;
    uint64 ChildKey(uint64 parent, uint32 index) const noexcept override;
    bool Describe(uint64 key, PropertyGridItem& out) const noexcept override;
    Result<SharedPtr<Element>> MakeValueElement(const PropertyGridItem& item,
                                                Allocator& allocator) noexcept override;
    void OnResetToDefault(uint64 key) noexcept override;
    void OnArrayAdd(uint64 key) noexcept override;
    void OnArrayClear(uint64 key) noexcept override;
    void OnArrayInsert(uint64 key) noexcept override;
    void OnArrayDelete(uint64 key) noexcept override;
    void OnArrayDuplicate(uint64 key) noexcept override;
    bool CanArrayDuplicate(uint64 key) const noexcept override;
    bool CanArrayInsert(uint64 key) const noexcept override;
    // 복사·붙여넣기는 값 글자다(맞지 않는 글자는 경고하고 바꾸지 않는다). 배열 머리·색은 없다.
    void OnCopy(uint64 key) noexcept override;
    void OnPaste(uint64 key) noexcept override;
    bool CanCopy(uint64 key) const noexcept override;
    bool CanPaste(uint64 key) const noexcept override;
    // 묶음·배열은 처음 펼친다(견본 — 두 단계 묶음과 원소가 바로 보인다).
    bool InitialExpansion(const PropertyGridItem& item, bool advanced,
                          bool defaultExpanded) const noexcept override;

private:
    enum class ValueKind : uint8 {
        Text,
        Check,
        Number,
        Choice,
        Reference,
        Color,
        Array
    };
    // 속성 하나의 처음 값·지금 값이다(display는 검색·복사 글자).
    struct PropertyState {
        explicit PropertyState(Allocator& allocator) noexcept
            : text(allocator), display(allocator), elements(allocator) {
        }

        StringView name;
        StringView initial;
        ValueKind kind = ValueKind::Text;
        Span<const StringView> options{};
        String text;
        String display;
        bool check = false;
        double number = 0;
        int32 choice = 0;
        LinearColor color{};
        Array<String> elements;
    };

    Result<void> ResetProperty(usize index) noexcept;
    // 지금 값 글자(display)를 맞춘다.
    Result<void> UpdateDisplay(usize index) noexcept;
    bool Differs(usize index) const noexcept;
    // 지금 자산의 속성·원소 키 앞(자산 id — 위 32 bit)이다.
    uint64 ItemPrefix() const noexcept;
    // 키의 속성 번호·원소 번호다(다른 자산의 키·범위 밖이면 거짓).
    bool PropertyOf(uint64 key, usize& index) const noexcept;
    bool ElementOf(uint64 key, usize& index, usize& element) const noexcept;
    // 키의 속성·글자 칸(글자 속성·배열 원소)이다(없으면 nullptr — 값 콜백이 부를 때 다시 찾는다).
    PropertyState* StateFor(uint64 key) noexcept;
    String* TextFor(uint64 key) noexcept;
    // 구간의 이름 있는 속성 수·index번째 키다.
    uint32 NamedCount(BrowserPropertyRange range) const noexcept;
    uint64 NamedKey(BrowserPropertyRange range, uint32 index) const noexcept;
    // 키의 속성을 고치고 값 글자·행 상태를 다시 읽는다(없는 키면 경고하고 버린다).
    void EditProperty(uint64 key, Delegate<void(PropertyState&)>&& apply) noexcept;
    // 키의 복사 글자다(없는 종류면 거짓).
    bool CopyText(uint64 key, String& out) const noexcept;
    void ValueChanged() noexcept;
    void StructureChanged() noexcept;
    Result<SharedPtr<Element>> MakePropertyValue(usize index, Allocator& allocator) noexcept;
    Result<SharedPtr<Element>> MakeTextValue(uint64 key, Allocator& allocator) noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Platform platform_;
    ColorThemeStore* colorThemes_ = nullptr;
    PropertyGrid* grid_ = nullptr;
    const BrowserItem* item_ = nullptr;
    uint32 itemId_ = 0;
    String type_;
    String path_;
    // 지금 형식의 범주·안 묶음 이름과 키다.
    StringView categoryNames_[CategoryCount]{};
    uint64 categoryKeys_[CategoryCount]{};
    StringView nestedNames_[NestedGroupCount]{};
    uint64 nestedKeys_[NestedGroupCount]{};
    Array<PropertyState> properties_;
    // 한 번이라도 본 범주·안 묶음 이름(키 번호)이다.
    Array<StringView> categoryRegistry_;
    Array<StringView> groupRegistry_;
};

} // namespace rocks::ui::gallery
