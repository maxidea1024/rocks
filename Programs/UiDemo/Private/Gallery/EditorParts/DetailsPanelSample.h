#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Text/String.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <UiFramework/Application/Platform.h>

// 디테일 패널 견본 원본이다(Docs/Design/UiToolkit 35.7절 — 갤러리 Editor Parts "Details Panel"):
// 견본 구조체 하나를 범주 넷으로 보인다 — Transform(변환 세 행), Rendering(bool·enum 콤보·실수
// 슬라이더·읽기 전용 Object Id, 고급 Cast Shadow·LOD Scale), Appearance(범주 색 띠 — 색·문자열·편집
// 조건 Glow), Arrays(Tags 배열 셋 — 원소 메뉴, 두 줄 값 Notes), Collision(여러 단계 중첩 — Body
// Setup 구조체 → Response 구조체 → 편집 조건 Notify Hits·Channels 배열 → 원소, 깊이 4: 깊이와
// 상관없이 열 경계가 같은지 본다). 여러 대상 흉내(multiple)는 Location·Shadow Bias·Tags를 섞인
// 값으로 보인다. 값 콜백은 자료를 고치고 격자 상태만 다시 읽는다 (UpdateItemStates), 되돌리기·배열
// 구조 변경은 Refresh다(행은 다음 배치에서 다시 묶인다).
namespace rocks::ui::gallery {

// 견본 키다(범주 1–5, 속성은 범주 × 100 + 번호 — 중첩 구조체 자식은 부모 번호 × 10 + 번호, 배열
// 원소는 ElementBase + 번호).
enum DetailsSampleKey : uint64 {
    DetailsTransformCategory = 1,
    DetailsRenderingCategory = 2,
    DetailsAppearanceCategory = 3,
    DetailsArraysCategory = 4,
    DetailsCollisionCategory = 5,
    DetailsLocationKey = 101,
    DetailsRotationKey = 102,
    DetailsScaleKey = 103,
    DetailsVisibleKey = 201,
    DetailsMobilityKey = 202,
    DetailsShadowBiasKey = 203,
    DetailsObjectIdKey = 204,
    DetailsCastShadowKey = 205,
    DetailsLodScaleKey = 206,
    DetailsTintKey = 301,
    DetailsLabelKey = 302,
    DetailsGlowKey = 303,
    DetailsTagsKey = 401,
    DetailsNotesKey = 402,
    DetailsTagsElementBase = 4010,
    DetailsBodySetupKey = 501,
    DetailsOverlapsKey = 502,
    DetailsMassKey = 5011,
    DetailsResponseKey = 5012,
    DetailsProfileKey = 50121,
    DetailsNotifyKey = 50122,
    DetailsChannelsKey = 50123,
    DetailsChannelsElementBase = 501230,
};

// 배열(Tags·Channels) 최대 원소 수다(원소 키 범위 — 더하기는 이 수에서 멈춘다).
inline constexpr uint32 DetailsMaximumTags = 32;
// "Go to error" 단추가 강조하는 항목이다(고급 — 펼쳐 보여야 한다).
inline constexpr uint64 DetailsErrorKey = DetailsLodScaleKey;

// 견본 자료다(값과 기본값).
struct DetailsSampleData {
    explicit DetailsSampleData(Allocator& allocator) noexcept
        : label(allocator), tags(allocator), profile(allocator), channels(allocator) {
    }

    double location[3]{120.0, 0.0, 50.0};
    double rotation[3]{0.0, 90.0, 0.0};
    double scale[3]{1.0, 1.0, 1.0};
    bool visible = true;
    int32 mobility = 2;
    double shadowBias = 0.5;
    bool castShadow = true;
    double lodScale = 1.0;
    LinearColor tint{1.0f, 1.0f, 1.0f, 1.0f};
    String label;
    bool glowEnabled = false;
    double glow = 1.0;
    Array<String> tags;
    // Collision(중첩 견본)이다.
    double mass = 10.0;
    String profile;
    bool notifyEnabled = false;
    bool notify = false;
    Array<String> channels;
    bool overlaps = true;
    // 여러 대상 흉내(섞인 값)다.
    bool multiple = false;
};

class DetailsPanelSample final : public PropertyGridSource {
public:
    DetailsPanelSample(Allocator& allocator, SharedPtr<TextShaper> shaper,
                       Platform platform) noexcept;

    // 자료를 처음 값으로 채운다(Label "Cube", Tags 셋, Profile "BlockAll", Channels 둘).
    Result<void> Initialize() noexcept;
    // 격자를 붙인다(값 콜백이 상태를 다시 읽는다 — 격자가 이 원본보다 먼저 풀리면 nullptr로).
    void SetGrid(PropertyGrid* grid) noexcept;
    DetailsSampleData& Data() noexcept;
    // 여러 대상 흉내를 바꾼다(격자를 다시 읽는다).
    Result<void> SetMultiple(bool multiple) noexcept;

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    uint32 ChildCount(uint64 parent) const noexcept override;
    uint64 ChildKey(uint64 parent, uint32 index) const noexcept override;
    bool Describe(uint64 key, PropertyGridItem& out) const noexcept override;
    Result<SharedPtr<Element>> MakeValueElement(const PropertyGridItem& item,
                                                Allocator& allocator) noexcept override;
    // 배율 행 이름 뒤에 잠금 버튼을 둔다(UE ComponentTransformDetails — 이름 칸).
    Result<SharedPtr<Element>> MakeNameExtension(const PropertyGridItem& item,
                                                 Allocator& allocator) noexcept override;
    void OnResetToDefault(uint64 key) noexcept override;
    void OnEditConditionChanged(uint64 key, bool enabled) noexcept override;
    void OnArrayAdd(uint64 key) noexcept override;
    void OnArrayClear(uint64 key) noexcept override;
    void OnArrayInsert(uint64 key) noexcept override;
    void OnArrayDelete(uint64 key) noexcept override;
    void OnArrayDuplicate(uint64 key) noexcept override;
    bool CanArrayDuplicate(uint64 key) const noexcept override;
    // 중첩 구조체(Body Setup·Response·Channels)는 처음 펼쳐 보인다(저장값 흉내 — 깊이 4까지 보임).
    bool InitialExpansion(const PropertyGridItem& item, bool advanced,
                          bool defaultExpanded) const noexcept override;

private:
    // 배열 머리의 자료·원소 키 시작이다(Tags·Channels — 아니면 nullptr·0).
    Array<String>* StringArray(uint64 header) noexcept;
    const Array<String>* StringArray(uint64 header) const noexcept;
    static uint64 ElementBase(uint64 header) noexcept;
    // 원소 키의 배열 머리·번호다(원소 키가 아니거나 범위 밖이면 거짓).
    bool FindElement(uint64 key, uint64& header, usize& index) const noexcept;
    Result<void> ResetStrings(Array<String>& target, Span<const StringView> values) noexcept;
    bool Differs(uint64 key) const noexcept;
    // 값이 바뀌었다 — 행 상태(되돌리기 다름)만 다시 읽는다.
    void ValueChanged() noexcept;
    // 구조·표시 값이 바뀌었다 — 격자를 다시 읽는다.
    void StructureChanged() noexcept;
    Result<SharedPtr<Element>> MakeTransformValue(uint64 key, Allocator& allocator) noexcept;
    Result<SharedPtr<Element>> MakeSpinValue(double* value, double minimum, double maximum,
                                             bool undetermined, Allocator& allocator) noexcept;
    Result<SharedPtr<Element>> MakeCheckValue(bool* value, Allocator& allocator) noexcept;
    Result<SharedPtr<Element>> MakeTextValue(String* value, Allocator& allocator) noexcept;
    Result<SharedPtr<Element>> MakeNotesValue(Allocator& allocator) noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Platform platform_;
    DetailsSampleData data_;
    PropertyGrid* grid_ = nullptr;
    // 마지막으로 만든 배율 값 칸의 잠금 버튼이다(이름 뒤 확장이 가져간다).
    SharedPtr<Element> scaleLock_;
};

} // namespace rocks::ui::gallery
