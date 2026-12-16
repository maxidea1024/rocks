#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class TextShaper;

} // namespace rocks::ui

namespace rocks::ui::gallery {

// 프로젝트 설정 견본의 이름·값 격자 원본이다(Docs/Design/UiToolkit 16.11절 — UE SSettingsEditor의
// 설정 객체). 섹션 표(범주·이름·설명·속성 표)를 격자 항목으로 보이고 값을 쥔다(섹션을 바꾸거나
// 창을 닫았다 열어도 남는다 — 저장하지 않는다). 섹션 하나를 고르면 루트는 그 섹션의 묶음(범주)이고
// 안 묶음(Selected Game Director)은 Group이다. 모든 설정(SetSection(-1))은 루트가 섹션("Project -
// Maps & Modes" 범주)이고 묶음은 Group이다. 값 콜백은 자료를 고치고 격자 상태만 다시 읽는다
// (UpdateItemStates), 되돌리기·배열 구조 변경은 Refresh다.
class ProjectSettingsSource final : public PropertyGridSource {
public:
    ProjectSettingsSource(Allocator& allocator, SharedPtr<TextShaper> shaper,
                          Platform platform) noexcept;

    // 섹션 표에서 묶음 구조와 처음 값을 만든다. 한 번만 부른다(AlreadyExists). 숫자 칸의 처음
    // 글자가 숫자가 아니면 InvalidArgument와 Error 로그, 할당 실패는 OutOfMemory다.
    Result<void> Initialize() noexcept;
    // 격자를 붙인다(값 콜백이 상태를 다시 읽는다 — 격자가 먼저 풀리면 nullptr로).
    void SetGrid(PropertyGrid* grid) noexcept;
    // 보일 섹션이다(-1은 모든 설정). 범위 밖이면 InvalidArgument다. 격자 Refresh는 호출자 몫이다.
    Result<void> SetSection(int32 section) noexcept;
    int32 Section() const noexcept;

    // 섹션 표다(왼쪽 탐색·제목).
    static usize SectionCount() noexcept;
    static StringView SectionCategory(usize section) noexcept;
    static StringView SectionName(usize section) noexcept;
    static StringView SectionDescription(usize section) noexcept;
    // 처음 고르는 섹션(Project — Maps & Modes)이다.
    static int32 InitialSection() noexcept;

    // 이름이 name인 속성의 키다(지금 섹션에서 먼저, 없으면 전체에서 — 없으면 0, 시험용).
    uint64 FieldKey(StringView name) const noexcept;
    // 이름이 name인 글자 속성의 지금 값이다(없거나 글자 칸이 아니면 빈 글자 — 시험용).
    StringView FieldText(StringView name) const noexcept;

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
    // 복사·붙여넣기는 값 글자다(참·거짓은 "True"·"False", 선택은 선택지 이름, 숫자는 숫자 글자 —
    // 맞지 않는 글자는 경고하고 바꾸지 않는다). 배열 머리·묶음은 없다.
    void OnCopy(uint64 key) noexcept override;
    void OnPaste(uint64 key) noexcept override;
    bool CanCopy(uint64 key) const noexcept override;
    bool CanPaste(uint64 key) const noexcept override;
    // 묶음은 처음 펼친다(UE 설정 범주 — 안 묶음도).
    bool InitialExpansion(const PropertyGridItem& item, bool advanced,
                          bool defaultExpanded) const noexcept override;

private:
    // 속성 하나의 지금 값이다(종류에 맞는 칸만 쓴다).
    struct FieldValue {
        explicit FieldValue(Allocator& allocator) noexcept
            : text(allocator), display(allocator), elements(allocator) {
        }

        String text;
        // 숫자 칸의 값 글자(검색·복사)다.
        String display;
        bool check = false;
        int32 choice = 0;
        double number = 0;
        Array<String> elements;
        // 격자 이름 Text다(Initialize가 한 번 만든다 — 표본 설정 이름).
        Text nameText;
    };
    // 섹션 안 묶음이다(parent는 안 묶음의 바깥 묶음 번호 — 없으면 -1). children은 화면 순서
    // 키(속성·안 묶음)다.
    struct GroupInfo {
        explicit GroupInfo(Allocator& allocator) noexcept : children(allocator) {
        }

        StringView name;
        // 격자 이름 Text다(name에서 한 번 만든다).
        Text nameText;
        usize section = 0;
        int32 parent = -1;
        Array<uint64> children;
    };

    // 키가 가리키는 것이다(섹션·묶음·속성·배열 원소).
    struct KeyParts {
        usize section = 0;
        Optional<usize> group{};
        Optional<usize> field{};
        Optional<usize> element{};
    };
    bool Decode(uint64 key, KeyParts& out) const noexcept;
    usize GlobalField(usize section, usize field) const noexcept;
    bool Differs(usize section, usize field) const noexcept;
    bool SplitscreenOn() const noexcept;
    Result<void> ResetField(usize section, usize field) noexcept;
    // 값이 바뀌었다 — 행 상태만 다시 읽는다 / 구조·값 칸이 바뀌었다 — 다시 읽는다.
    void ValueChanged() noexcept;
    void StructureChanged() noexcept;
    Result<SharedPtr<Element>> MakeFieldValue(usize section, usize field,
                                              Allocator& allocator) noexcept;
    Result<SharedPtr<Element>> MakeTextValue(uint64 key, Allocator& allocator) noexcept;
    // 키의 속성 값·글자 칸(글자 속성·배열 원소)이다(없으면 nullptr — 값 콜백이 부를 때 다시
    // 찾는다).
    FieldValue* ValueFor(uint64 key) noexcept;
    String* TextFor(uint64 key) noexcept;
    // 숫자 칸의 값 글자를 지금 값으로 맞춘다.
    Result<void> UpdateDisplay(usize section, usize field) noexcept;
    // 키의 복사 글자다(없는 종류면 거짓).
    bool CopyText(uint64 key, String& out) const noexcept;
    // 배열 원소 키의 자료다(아니면 nullptr).
    Array<String>* ElementArray(uint64 key, usize& index) noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Platform platform_;
    PropertyGrid* grid_ = nullptr;
    Array<FieldValue> values_;
    // 모든 설정 보기의 섹션 범주 이름("Project - Maps & Modes")이다.
    Array<String> sectionTitles_;
    // sectionTitles_와 같은 순서의 격자 이름 Text다.
    Array<Text> sectionTitleTexts_;
    Array<GroupInfo> groups_;
    // 섹션마다 첫 묶음 번호·속성 시작 번호(values_)다.
    Array<usize> sectionGroupStart_;
    Array<usize> sectionFieldStart_;
    int32 section_ = 0;
    bool initialized_ = false;
};

} // namespace rocks::ui::gallery
