#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Font/Font.h>
#include <Localization/Text.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <WorldIntegration/Components/MeshComponent.h>
#include <WorldText/TextRenderFontState.h>
#include <WorldText/TextRenderHorizontalAlignment.h>
#include <WorldText/TextRenderVerticalAlignment.h>

namespace rocks {

class PrebakedFontMetrics;
struct ComponentAssetReady;

namespace detail {
struct TextFontShared;
struct TextRenderContent;
struct TextRenderDrawnMesh;
struct TextRenderPlacement;
} // namespace detail

// 월드에 놓는 글자다(UE UTextRenderComponent — Docs/Design/Font 18장). 두께가 없는 평면이고, +X에서
// 볼 때 바로 읽힌다: 읽는 방향이 로컬 -Y, 아래가 -Z다.
//
// 글꼴은 미리 구운(Prebaked) 것만 쓴다. 글자를 잇거나 모양을 바꾸는 셰이핑이 없으므로 아랍 문자나
// 오른쪽에서 왼쪽으로 쓰는 글은 월드 위젯(WorldWidgetComponent)으로 그린다. 줄은 글의 줄바꿈("\n",
// "\r\n", "\r", "<br>")에서만 나뉜다.
//
// 사용 예:
//   auto label = world.AddComponent<TextRenderComponent>(actor);
//   world.With<TextRenderComponent>(label.Value(), [&](TextRenderComponent& text) noexcept {
//       text.SetHorizontalAlignment(TextRenderHorizontalAlignment::Center);
//       (void)text.SetWorldSize(40.0f);
//       (void)text.SetFont(scoreFont);
//       text.SetText(Text::Format(Loc("Hud.Score", "Score {Points}"), {{"Points", 120}}));
//   });
//
// 메시: 바꾼 값은 그 프레임의 끝에 한 번 메시에 들어간다. 크기 함수는 바꾼 직후에도 새 값을 준다.
// 글자 수가 같은 변경(점수의 숫자)은 정점만 고친다.
//
// 글꼴: 등록된 동안 읽는다. 첫 글꼴이 올 때까지 그리지 않고 소유 Actor의 시작을 미루므로,
// OnStart에서 크기를 물어도 된다. 바꾸는 동안에는 앞 글꼴로 그린다. 읽지 못했거나 그릴 수 없는
// 글꼴이면 Warning을 남기고 그리지 않는다.
//
// 언어: 글은 World의 언어로 푼다(TextRenderSubsystem). 언어가 바뀌면 스스로 다시 놓는다.
//
// 머티리얼: 슬롯은 0번 하나다. SetMaterial(0, …)과 SetTextMaterial은 같다. 정점 색이 textColor다.
// 정하지 않으면 EngineTextMaterialId로 그린다.
//
// 스레드: World의 게임 스레드 전용이다.
// 슬롯이 하나라 슬롯마다의 overlay 칸은 숨긴다. overlayMaterial이 같은 일을 한다.
ROCKS_CLASS(DisplayName = "Text Render", Category = "Rendering",
            HideFields = "materialSlotsOverlayMaterial")
class ROCKS_WORLDTEXT_API TextRenderComponent : public MeshComponent {
    ROCKS_GENERATED_BODY()

public:
    static constexpr float DefaultWorldSize = 26.0f;

    explicit TextRenderComponent(Allocator& allocator) noexcept;
    ~TextRenderComponent() noexcept override;

    const Text& GetText() const noexcept {
        return text_;
    }

    // 빈 Text면 아무것도 그리지 않는다.
    ROCKS_FUNCTION(ScriptCallable) void SetText(const Text& text) noexcept;

    const SoftObjectRef<Font>& TextFont() const noexcept {
        return font_;
    }

    // null이면 그리지 않는다. 오류: 잘못된 soft 참조 값, 할당 실패(값 유지).
    ROCKS_FUNCTION(ScriptCallable)
    Result<void> SetFont(const SoftObjectRef<Font>& font) noexcept;

    // 슬롯 0의 머티리얼이다(SetMaterial(0, …)과 같다 — 오류도).
    ROCKS_FUNCTION(ScriptCallable)
    Result<void> SetTextMaterial(const SoftObjectRef<MaterialBase>& material) noexcept;

    ROCKS_FUNCTION(ScriptCallable, Pure)
    TextRenderHorizontalAlignment HorizontalAlignment() const noexcept {
        return horizontalAlignment_;
    }

    ROCKS_FUNCTION(ScriptCallable)
    void SetHorizontalAlignment(TextRenderHorizontalAlignment alignment) noexcept;

    ROCKS_FUNCTION(ScriptCallable, Pure)
    TextRenderVerticalAlignment VerticalAlignment() const noexcept {
        return verticalAlignment_;
    }

    ROCKS_FUNCTION(ScriptCallable)
    void SetVerticalAlignment(TextRenderVerticalAlignment alignment) noexcept;

    Color TextColor() const noexcept {
        return textColor_;
    }

    void SetTextColor(Color color) noexcept;

    ROCKS_FUNCTION(ScriptCallable, Pure)
    float XScale() const noexcept {
        return xScale_;
    }

    ROCKS_FUNCTION(ScriptCallable, Pure)
    float YScale() const noexcept {
        return yScale_;
    }

    ROCKS_FUNCTION(ScriptCallable, Pure)
    float WorldSize() const noexcept {
        return worldSize_;
    }

    // 글자의 가로와 세로에 따로 곱하는 배율이다. 음수면 그 축으로 뒤집은 글자이고 앞에서 보이는
    // 것은 같다. 오류: 유한하지 않은 값 InvalidArgument.
    ROCKS_FUNCTION(ScriptCallable) Result<void> SetXScale(float scale) noexcept;
    ROCKS_FUNCTION(ScriptCallable) Result<void> SetYScale(float scale) noexcept;
    // 글꼴의 높이(간격이 없는 한 줄)가 차지할 길이다(cm). 오류: 유한하지 않은 값 InvalidArgument.
    ROCKS_FUNCTION(ScriptCallable) Result<void> SetWorldSize(float size) noexcept;

    ROCKS_FUNCTION(ScriptCallable, Pure)
    float HorizontalSpacing() const noexcept {
        return horizontalSpacing_;
    }

    ROCKS_FUNCTION(ScriptCallable, Pure)
    float VerticalSpacing() const noexcept {
        return verticalSpacing_;
    }

    // 글자 사이와 줄 사이에 더하는 간격이다. 단위는 글꼴을 구운 화소라 배율이 곱해진다. 음수도
    // 된다. 오류: 유한하지 않은 값 InvalidArgument.
    ROCKS_FUNCTION(ScriptCallable) Result<void> SetHorizontalSpacing(float spacing) noexcept;
    ROCKS_FUNCTION(ScriptCallable) Result<void> SetVerticalSpacing(float spacing) noexcept;

    // 지금 글의 크기다: (0, 가장 넓은 줄의 폭, 모든 줄의 높이). 컴포넌트의 배율은 곱하지 않는다.
    // 글꼴을 아직 읽지 못했거나 그릴 글이 없으면 0이다.
    ROCKS_FUNCTION(ScriptCallable, Pure) Vec3d TextLocalSize() const noexcept;
    // 그 크기의 상자를 월드로 옮겼을 때 감싸는 축 정렬 상자의 크기다.
    ROCKS_FUNCTION(ScriptCallable, Pure) Vec3d TextWorldSize() const noexcept;

    // 고른 글꼴의 상태다. 새 글꼴을 읽는 동안에는 앞 글꼴로 그리더라도 Unread다.
    TextRenderFontState FontState() const noexcept;

    // --- 스크립트용 ---

    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "GetText") Text ScriptText() const noexcept;
    // 색은 0–1이고 8 bit로 반올림한다. 머티리얼은 sRGB를 풀지 않고 이 값을 읽는다.
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "TextColor")
    LinearColor ScriptTextColor() const noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetTextColor")
    void ScriptSetTextColor(const LinearColor& color) noexcept;

    // --- TextRenderSubsystem이 부른다 ---

    // 바뀐 글을 장면에 맞춘다. 바뀐 것이 없으면 아무것도 하지 않는다.
    void RefreshDrawing() noexcept;
    // 새 언어로 푼 글이 지금과 다르면 다시 놓게 한다.
    void OnLanguageChanged() noexcept;

    // --- MeshComponent ---

    usize NumMaterials() const noexcept override {
        return 1;
    }

    SharedPtr<SceneMesh> RuntimeMesh() const noexcept override;
    SceneMaterialRef SectionMaterial(uint32 section) const noexcept override;

    StringView DefaultCollisionProfileName() const noexcept override {
        return "NoCollision";
    }

    // 첫 글꼴을 읽는 동안 거짓이다. 읽지 못했거나 글꼴이 없으면 기다리지 않는다.
    bool IsReadyToStart() const noexcept override;

protected:
    Result<void> OnRegister() noexcept override;
    void OnUnregister() noexcept override;
    // 머티리얼을 정하지 않은 슬롯 0의 엔진 머티리얼이다.
    AssetId MeshSlotMaterial(uint32 slot) const noexcept override;
    bool TryLocalBounds(ComponentBounds& local) const noexcept override;
    bool TryLocalBoundsFromAssets(ComponentAssetBoundsSource& source,
                                  ComponentBounds& local) const noexcept override;
    bool WantsSystemState(SystemStateKind kind) const noexcept override;
    Result<void> CreateSystemState(SystemStateKind kind) noexcept override;
    void DestroySystemState(SystemStateKind kind) noexcept override;

#if ROCKS_WITH_EDITOR_DATA
    Result<void> SettleEditedField(Guid field) noexcept override;
#endif

private:
    // 글, 정렬, 배율, 색 필드의 Apply다.
    void OnContentAssigned() noexcept;
    // font 필드의 Apply다.
    void OnFontAssigned() noexcept;
    // 읽기를 부탁했으면 참이다. 거짓이면 Warning을 남겼다.
    bool RequestFont() noexcept;
    void ReleaseFont() noexcept;
    bool IsFontPending() const noexcept;
    static void OnFontReady(const ComponentAssetReady& ready) noexcept;
    // FontState를 편집기에 알린다. 에디터 데이터가 없는 빌드에서는 아무 일도 하지 않는다.
    void ReportFontState() const noexcept;

    // 놓은 글을 낡은 것으로 하고 메시를 다시 맞추게 한다. 배치에 쓰는 값이 바뀌면 모두 이것을
    // 부른다.
    void InvalidateContent() noexcept;
    // TextRenderSubsystem에 RefreshDrawing을 부탁한다. 이미 부탁했어도 참이다. 거짓이면 subsystem이
    // 없거나 메모리가 모자란다. 그리는 중에 부탁한 것은 다음 프레임에 한다.
    bool RequestRefresh() noexcept;
    // error가 OutOfMemory면 다음 프레임에 다시 그리게 한다. 그 밖의 오류는 값이 바뀌어야 달라진다.
    void RetryIfOutOfMemory(ErrorCode error) noexcept;
    // 지금 값으로 놓은 글이다. 낡았으면 새로 놓는다. 그릴 수 없으면 칸도 줄도 없다. 메모리가
    // 모자라면 null이다.
    const detail::TextRenderContent* Content() const noexcept;
    // 지금 값의 글을 metrics로 content에 놓는다. 실패하면 content의 내용은 정해지지 않는다.
    Result<void> LayContent(const PrebakedFontMetrics& metrics,
                            detail::TextRenderContent& content) const noexcept;
    ComponentBounds ContentBounds(const detail::TextRenderContent& content) const noexcept;
    // 글의 문제를 남긴다. reported가 참이면 남기지 않고, 남기면 참이 된다.
    void ReportProblem(bool& reported, const char* problem, ErrorCode error) const noexcept;
    detail::TextRenderPlacement Placement() const noexcept;
    // World의 언어로 푼 글을 out에 쓴다.
    Result<void> ResolveContent(String& out) const noexcept;

    Result<void> CreateRenderState() noexcept;
    // 지금 값의 메시를 새로 만든다(그릴 칸이 없으면 메시가 없다). 실패하면 drawn_이 null이다.
    void BuildMesh() noexcept;
    Result<void> FillDrawnMesh(const detail::TextRenderContent& content) noexcept;
    // drawn_의 구간이 쓰는 페이지 머티리얼을 쥐고 놓는다. 슬롯 0에 머티리얼이 없거나
    // TextRenderSubsystem이 없으면 쥐지 않는다. 오류: 할당 실패, 지워진 런타임 머티리얼 NotFound.
    // 실패해도 그때까지 쥔 것은 남는다.
    Result<void> AcquirePages() noexcept;
    void ReleasePages() noexcept;
    // 장면의 메시가 지금 값이거나 정점만 고쳐서 맞췄으면 참이다.
    bool TryUpdateMesh() noexcept;

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnContentAssigned", Name = "text", Edit,
                   Category = "Text", MultiLine)
    Text text_;
    ROCKS_SETTER(AssignText, text_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnFontAssigned", Name = "font", Edit,
                   Category = "Text", Help = "Prebaked font the text is drawn with.")
    SoftObjectRef<Font> font_;
    ROCKS_SETTER(AssignFont, font_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnContentAssigned", Name = "horizontalAlignment",
                   Edit, Category = "Text")
    TextRenderHorizontalAlignment horizontalAlignment_ = TextRenderHorizontalAlignment::Left;
    ROCKS_SETTER(AssignHorizontalAlignment, horizontalAlignment_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnContentAssigned", Name = "verticalAlignment", Edit,
                   Category = "Text")
    TextRenderVerticalAlignment verticalAlignment_ = TextRenderVerticalAlignment::TextBottom;
    ROCKS_SETTER(AssignVerticalAlignment, verticalAlignment_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnContentAssigned", Name = "textColor", Edit,
                   Category = "Text", Help = "Vertex color of the text.")
    Color textColor_{255, 255, 255, 255};
    ROCKS_SETTER(AssignTextColor, textColor_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnContentAssigned", Name = "xScale", Edit,
                   Category = "Text", Help = "Horizontal scale of the text. Negative mirrors it.")
    float xScale_ = 1.0f;
    ROCKS_SETTER(AssignXScale, xScale_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnContentAssigned", Name = "yScale", Edit,
                   Category = "Text", Help = "Vertical scale of the text. Negative mirrors it.")
    float yScale_ = 1.0f;
    ROCKS_SETTER(AssignYScale, yScale_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnContentAssigned", Name = "worldSize", Edit,
                   Category = "Text", Units = "Centimeters", Help = "Height of one line of text.")
    float worldSize_ = DefaultWorldSize;
    ROCKS_SETTER(AssignWorldSize, worldSize_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnContentAssigned", Name = "horizontalSpacing", Edit,
                   Advanced, Category = "Text",
                   Help = "Space added between characters, in pixels of the font.")
    float horizontalSpacing_ = 0.0f;
    ROCKS_SETTER(AssignHorizontalSpacing, horizontalSpacing_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnContentAssigned", Name = "verticalSpacing", Edit,
                   Advanced, Category = "Text",
                   Help = "Space added between lines, in pixels of the font.")
    float verticalSpacing_ = 0.0f;
    ROCKS_SETTER(AssignVerticalSpacing, verticalSpacing_)

    ROCKS_NATIVE() Allocator* allocator_;
    // 읽은 글꼴이다(없으면 null).
    ROCKS_NATIVE() SharedPtr<const detail::TextFontShared> loadedFont_;
    // 놓은 글이다. 크기를 묻는 const 함수도 다시 놓는다.
    ROCKS_NATIVE() mutable UniquePtr<detail::TextRenderContent> content_;
    ROCKS_NATIVE() mutable bool contentStale_ = true;
    // 배치, 메시, 페이지 머티리얼의 문제를 알렸다. 그것이 다시 될 때까지 되풀이해 알리지 않는다.
    ROCKS_NATIVE() mutable bool layoutProblemReported_ = false;
    ROCKS_NATIVE() bool meshProblemReported_ = false;
    ROCKS_NATIVE() bool pageProblemReported_ = false;
    // 다시 놓을 때마다 커지는 content_의 판이다.
    ROCKS_NATIVE() mutable uint64 contentRevision_ = 0;
    // 장면에 넣은 메시다(그리지 않으면 null).
    ROCKS_NATIVE() UniquePtr<detail::TextRenderDrawnMesh> drawn_;
    // TextRenderSubsystem에 다시 맞추기를 부탁했다.
    ROCKS_NATIVE() bool refreshRequested_ = false;
};

} // namespace rocks
