#pragma once

#include <UiFramework/Text/RichText/RichText.h>
#include <Object/AssetId.h>
#include <Object/SoftObjectRef.h>
#include <UiFramework/Text/TextShaper.h>
#include <UiWidget/Text/RichTextBlockDecorator.h>
#include <UiWidget/Text/RichTextStyle.h>
#include <UiWidget/Text/RichTextStyleSheet.h>
#include <UiWidget/Text/TextLayoutWidget.h>
#include <UiWidget/Text/WidgetFont.h>

namespace rocks::ui {

// 퀘스트 설명이나 아이템 툴팁처럼 문장 안에서 색·글꼴·이미지를 섞을 때 쓴다(Docs/Design/UiToolkit
// 27.11절 — UE URichTextBlock). UiFramework RichText를 감싼다: 마크업 문법·데코레이터·기본 스타일
// 집합(Bold·Italic·Code 등)은 RichText 규칙 그대로다. SetStyles에 등록한 이름은 <rarity>…</> 또는
// <rarity>…</rarity>로 참조한다(스타일 색은 위젯 tint를 곱한 색이 레이블 색 대신이다). 여러 위젯이
// 나눠 쓸 스타일은 스타일 시트(styleSheet)에 둔다. 같은 이름은 기본 집합 → 시트 → 위젯 스타일
// 순으로 뒤가 이긴다(53.9.2절).
// <img id="coin"/> 같은 객체 태그는 SetDecorators에 연결한 데코레이터(RichTextImageDecorator 등 —
// 등록 순서로 본다)나 decoratorClasses의 클래스가 해석한다. 링크 <a href=…>는 RichText 기본
// 규칙이다. selectable을 켜면 읽기 전용 선택·복사가 되고 클립보드는 WidgetTree의 Platform이다.
// 글자가 있으면 WidgetTree의 셰이퍼가 필요하다.
ROCKS_CLASS()
class ROCKS_UIWIDGET_API RichTextBlockWidget final : public TextLayoutWidget {
    ROCKS_GENERATED_BODY()

public:
    explicit RichTextBlockWidget(Allocator& allocator) noexcept;

    const Text& GetText() const noexcept;
    Result<void> SetText(const Text& markup) noexcept;
    // 앞에서부터 count개 클러스터(한글 음절·이모지 묶음·인라인 객체 하나씩)만 보인다. 비면
    // 모두다(기본). 크기와 줄바꿈은 전체 글자 그대로라 대사가 나오는 동안 줄이 바뀌지 않는다
    // (Docs/Design/UiToolkit 53.9.4절 — RichText::SetRevealedClusters 규칙). SetText는 이 수를
    // 바꾸지 않는다. 저장하지 않는다. 시간은 재지 않는다 — 부르는 쪽이 속도를 정한다. 오류는
    // RichText와 같다.
    //
    // 사용 예(대사 하나를 처음부터):
    //   (void)body->SetRevealedClusters(0);
    //   (void)body->SetText(line);
    //   ...                                              // Tick마다
    //   (void)body->SetRevealedClusters(shown);
    //   const bool finished = !body->IsTextPending() && shown >= body->ClusterCount();
    Result<void> SetRevealedClusters(Optional<usize> count) noexcept;
    Optional<usize> RevealedClusters() const noexcept;
    // 화면에 있는 글자의 클러스터 수다(Element가 없거나 글꼴을 기다리는 동안에는 0). 언어를 바꾸면
    // 달라진다.
    usize ClusterCount() const noexcept;
    // 위젯만의 스타일이다. 오류: 잘못된 항목 InvalidArgument, 같은 이름 둘 AlreadyExists
    // (RichTextStyleSheetData::TryCreate 규칙). 실패하면 앞 스타일과 화면을 유지한다.
    Result<void> SetStyles(Span<const RichTextStyle> styles) noexcept;
    // 공유 스타일 시트의 자료를 바꾼다(UE SetTextStyleSet). null은 시트를 끈다. 화면에 있으면 바로
    // 다시 만들고, 실패하면(셰이핑 등) 앞 시트와 화면을 유지한다. 에셋 트리의 위젯은
    // WidgetTemplate::Instantiate가 styleSheet 에셋의 자료를 여기로 준다.
    Result<void> SetStyleSheet(SharedPtr<const RichTextStyleSheetData> sheet) noexcept;
    const SharedPtr<const RichTextStyleSheetData>& StyleSheet() const noexcept;
    // 스타일 시트 에셋을 고른다(에셋 트리 편집 — WidgetTemplateLibrary가 화면과 함께 읽는다).
    // 코드로 만든 위젯에는 실리지 않으므로 SetStyleSheet를 쓴다(에셋만 있고 자료가 없으면 Element를
    // 만들 때 Warning이다). 빈 ID는 끈다. 오류: 붙은 뒤 Busy(목록 엔트리 에셋과 같다), 할당 실패
    // OutOfMemory.
    //
    // 사용 예(에디터 트리):
    //   (void)body->SetStyleSheetAsset(dialogueStyles);
    Result<void> SetStyleSheetAsset(AssetId asset) noexcept;
    AssetId StyleSheetAsset() const noexcept;
    // 시트 에셋 참조 그대로다(Compile이 대표 객체 경로까지 본다).
    const SoftObjectRef<RichTextStyleSheet>& StyleSheetAssetRef() const noexcept;
    // 켜면 태그 없는 글자에 시트의 Default 스타일 대신 위젯의 fontSize·tint를 쓴다(UE
    // bOverrideDefaultStyle). 시트에 Default가 없으면 이 값과 관계없이 위젯 값이다.
    Result<void> SetOverrideDefaultStyle(bool enabled) noexcept;
    bool OverridesDefaultStyle() const noexcept;
    // 앱 데코레이터 목록을 바꾼다(RichText 기본 데코레이터보다 먼저, 등록 순서로 본다). 빈
    // 포인터는 InvalidArgument다.
    Result<void> SetDecorators(Span<const SharedPtr<RichTextDecorator>> decorators) noexcept;
    // 데코레이터를 클래스로 고른다(UE DecoratorClasses — 에셋에 저장된다). Element를 만들 때
    // 클래스마다 객체를 하나 만든다. 태그는 SetDecorators로 준 것, 이 클래스들(순서대로), 기본
    // 데코레이터 순으로 본다. 빈 참조는 건너뛰고, 추상이거나 등록되지 않은 클래스는 Warning을
    // 남기고 건너뛴다. 오류: 붙은 뒤 Busy, 할당 실패 OutOfMemory.
    //
    // 사용 예:
    //   const ClassRef<RichTextBlockDecorator> classes[] = {
    //       ClassRef<RichTextBlockDecorator>::Of<KeyDecorator>()};
    //   (void)body->SetDecoratorClasses(classes);
    Result<void> SetDecoratorClasses(Span<const ClassRef<RichTextBlockDecorator>> classes) noexcept;
    Span<const ClassRef<RichTextBlockDecorator>> DecoratorClasses() const noexcept;
    // 지금 화면이 쓰는 type(파생 포함) 데코레이터 객체다(UE GetDecoratorByClass). 없거나 Element가
    // 없으면 null이다.
    ObjectHandle FindDecorator(ObjectRegistry& objects, TypeId type) const noexcept;
    // 인라인 Widget을 바로 해체한다(RichTextWidgetDecorator).
    void ReleaseElements() noexcept override;
    // 읽기 전용 선택·복사를 켜고 끈다(Docs/Design/UiToolkit 27.8절).
    Result<void> SetSelectable(bool selectable) noexcept;
    bool IsSelectable() const noexcept;
    Result<void> SetFontSize(float size) noexcept;
    // 위젯의 글꼴(에셋·typeface·자간·기울임)을 바꾼다. 스타일이 덮지 않는 글자에 쓴다. 시트의
    // Default 행이 글꼴이나 typeface를 덮지 않으면 태그 없는 글자도 이 글꼴이다. 오류:
    // ToFontStyle의 오류, 셰이핑 오류, 복사 실패 OutOfMemory(실패하면 앞 글꼴과 화면을 둔다).
    Result<void> SetFont(const WidgetFont& font) noexcept;
    const WidgetFont& GetFont() const noexcept;
    // 보이는 마지막 줄의 끝에 같은 글꼴의 말줄임표를 표시한다(여러 줄 끝 — TextOverflow
    // MultiLineEnd). 접근성에는 원문을 제공한다.
    Result<void> SetEllipsis(bool enabled) noexcept;
    Result<void> SetTint(LinearColor tint) noexcept;
    // 로캘 또는 데코레이터 자원이 바뀌었을 때 다시 평가한다. 실패하면 기존 표시를 유지한다.
    Result<void> RefreshText() noexcept;

protected:
    Result<SharedPtr<Element>> BuildElement(ObjectRegistry& objects) noexcept override;
    // 글자 레이블은 RichText의 자식이다.
    TextLabel& ResolveTextLabel(Element& element) const noexcept override;

private:
    // decoratorClasses_의 객체와 데코레이터를 만든다. 실패하면 만든 것까지 놓는다.
    Result<void> CreateDecorators(ObjectRegistry& objects) noexcept;
    void ReleaseDecorators() noexcept;
    // 화면 모양을 정하는 값이다. setter는 바꾼 값으로 화면을 먼저 만들고, 성공하면 멤버에 남긴다.
    struct Look {
        Span<const RichTextStyle> styles;
        Span<const SharedPtr<RichTextDecorator>> decorators;
        Span<const SharedPtr<RichTextDecorator>> classDecorators;
        const RichTextStyleSheetData* sheet = nullptr;
        bool overrideDefaultStyle = false;
        FontStyle font;
        LinearColor tint;
    };
    Look CurrentLook() const noexcept;
    // 태그 없는 글자에 쓸 시트 스타일이다(없거나 위젯 값을 쓰면 null).
    static const RichTextStyle* DefaultRow(const Look& look) noexcept;
    static Result<TextStyle> BaseStyle(const Look& look) noexcept;
    // look을 RichText 스타일 집합(기본 집합 → 시트 → 위젯 스타일)과 데코레이터로 옮긴다. 글자는
    // 다시 만들지 않는다.
    static Result<void> Apply(RichText& rich, const Look& look) noexcept;
    // 화면에 있는 Element를 look으로 다시 만든다. 실패하면 지금 값의 스타일로 되돌리고 그 오류다.
    Result<void> Show(const Look& look) const noexcept;

    ROCKS_PROPERTY(ReadOnly, Name = "text", Notify, Edit, Category = "Content", MultiLine)
    Text text_;
    ROCKS_PROPERTY(ReadOnly, Name = "fontSize", Notify, Edit, Category = "Appearance", Min = 0,
                   ExclusiveMin)
    float fontSize_ = 16;
    ROCKS_PROPERTY(ReadOnly, Name = "font", Edit, Category = "Appearance") WidgetFont font_;
    ROCKS_PROPERTY(Name = "tint", Edit, Category = "Appearance", DisplayName = "Color And Opacity")
    LinearColor tint_{1, 1, 1, 1};
    ROCKS_PROPERTY(ReadOnly, Name = "styles", Edit, Category = "Appearance",
                   DisplayName = "Text Styles", ElementTitle = "name",
                   Help = "Named styles the text can apply to spans.")
    Array<RichTextStyle> styles_;
    ROCKS_PROPERTY(ReadOnly, Name = "styleSheet", Edit, Category = "Appearance",
                   DisplayName = "Text Style Sheet",
                   Help = "Style sheet asset shared by rich text widgets.")
    SoftObjectRef<RichTextStyleSheet> styleSheet_;
    ROCKS_PROPERTY(ReadOnly, Name = "overrideDefaultStyle", Edit, Category = "Appearance",
                   DisplayName = "Override Default Style",
                   Help = "Uses this widget's font size and color for untagged text instead of the "
                          "style sheet's Default style.")
    bool overrideDefaultStyle_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "ellipsis", Notify, Edit, Category = "Clipping", Advanced,
                   Help = "Ends text that does not fit with an ellipsis instead of cutting it off.")
    bool ellipsis_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "selectable", Notify, Edit, Category = "Behavior",
                   Help = "Lets the user select and copy the text.")
    bool selectable_ = false;
    ROCKS_NATIVE() Allocator& allocator_;
    ROCKS_NATIVE() Array<SharedPtr<RichTextDecorator>> decorators_;
    ROCKS_PROPERTY(ReadOnly, Name = "decoratorClasses", Edit, Category = "Appearance",
                   Help = "Decorator classes that turn tags into styles, images or widgets.")
    Array<ClassRef<RichTextBlockDecorator>> decoratorClasses_;
    // decoratorClasses_로 만든 객체다(Element가 있는 동안).
    ROCKS_PROPERTY(Transient, ReadOnly, Name = "decoratorInstances")
    ObjectRefArray<RichTextBlockDecorator> decoratorInstances_;
    // decoratorInstances_가 만든 데코레이터다(클래스 순).
    ROCKS_NATIVE() Array<SharedPtr<RichTextDecorator>> classDecorators_;
    // 데코레이터 객체를 만들 때마다 오른다(ReleaseDecorators가 놓는 중에 다시 만든 것을 안다).
    ROCKS_NATIVE() uint64 decoratorGeneration_ = 0;
    ROCKS_NATIVE() ObjectRegistry* registry_ = nullptr;
    // styleSheet_ 에셋의 자료이거나 코드가 준 시트다.
    ROCKS_NATIVE() SharedPtr<const RichTextStyleSheetData> sheet_;
    ROCKS_NATIVE() bool missingSheetWarned_ = false;
    // 보이는 클러스터 수다(비면 모두).
    ROCKS_NATIVE() Optional<usize> revealed_ {};
    ROCKS_NATIVE() SharedPtr<TextShaper> shaper_;
    // font_와 fontSize_로 만든 지정이다(Element가 있는 동안).
    ROCKS_NATIVE() FontStyle fontStyle_ {};
};

} // namespace rocks::ui
