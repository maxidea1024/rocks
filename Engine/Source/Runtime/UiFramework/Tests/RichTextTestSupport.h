#pragma once

#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Text/RichText/RichText.h>

// RichText 시험 공용 셰이퍼·작업대다(RichTextTests·RichTextLinkTests — 유니티 묶음에서 이름이
// 겹치지 않게 한 곳에 둔다).

namespace rocks::ui {

// 시험 셰이퍼 글자 폭·줄 높이의 기본 글꼴 크기 배율과, 글꼴 언어를 바꾼 뒤의 배율이다.
inline constexpr float DefaultTestAdvanceScale = 0.5f;
inline constexpr float DefaultTestLineHeightScale = 1.25f;
inline constexpr float SwitchedTestAdvanceScale = 0.75f;
inline constexpr float SwitchedTestLineHeightScale = 1.5f;

// 셰이퍼는 받은 run을 기록하고, 글자는 byte마다 폭 = 글꼴 크기 × advanceScale(기본 1/2)인
// 클러스터(글리프 없음, 글꼴 ascent = 크기, descent = 크기 / 4)다. 줄 높이는 크기 ×
// lineHeightScale(기본 1.25)이다.
class RichTestShaper final : public TextShaper {
public:
    explicit RichTestShaper(Allocator& allocator) noexcept
        : runs(allocator), last(allocator), allocator_(allocator) {
    }

    Result<void> Shape(TextLabel& label, const Text& text, float size) noexcept override {
        TextPersistentView view;
        auto form = text.TryGetPersistentForm(view);
        if (!form) {
            return form;
        }

        const TextShapeRun run[] = {{.byteEnd = view.source.ByteCount(), .font = {.size = size}}};
        return ShapeRuns(allocator_, label, view.source, run, {.defaultFont = {.size = size}});
    }

    // 묶인 레이블(굵은 알림 글자 포함)은 양식 한 run이다.
    Result<void> ShapeStyled(TextLabel& label, StringView resolved,
                             const FontStyle& style) noexcept override {
        const TextShapeRun run[] = {{.byteEnd = resolved.ByteCount(), .font = style}};
        return ShapeRuns(allocator_, label, resolved, run, {.defaultFont = style});
    }

    Result<void> ShapeRuns(Allocator&, TextLabel& label, StringView plain,
                           Span<const TextShapeRun> shapeRuns,
                           const ParagraphShapeOptions& options) noexcept override {
        ++shapeCalls;
        runs.Clear();
        if (!runs.TryAppend(shapeRuns) || !last.TryAssign(plain)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (pending) {
            return label.SetPendingText(plain);
        }

        Array<text::TextCluster> clusters(allocator_);
        usize start = 0;
        for (const TextShapeRun& run : shapeRuns) {
            if (run.object) {
                auto added = clusters.TryPushBack({.byteEnd = run.byteEnd,
                                                   .advance = run.objectAdvance,
                                                   .breakAfter = true,
                                                   .hasMetrics = true,
                                                   .ascent = run.objectAscent,
                                                   .descent = run.objectDescent});
                if (!added) {
                    return added;
                }

                start = run.byteEnd;
                continue;
            }

            const usize firstOfRun = clusters.Size();
            // 코드 포인트 clusterPoints개마다 한 클러스터다(이어지는 byte 10xxxxxx는 앞 클러스터에
            // 붙인다).
            for (usize byte = start; byte < run.byteEnd; ++byte) {
                usize end = byte;
                for (uint32 point = 0; point < clusterPoints && end < run.byteEnd; ++point) {
                    ++end;
                    while (end < run.byteEnd &&
                           (static_cast<uint8>(plain.Data()[end]) & 0xC0) == 0x80) {
                        ++end;
                    }
                }

                const usize clusterEnd = end;
                byte = end - 1;
                auto added = clusters.TryPushBack({.byteEnd = clusterEnd,
                                                   .advance = run.font.size * advanceScale,
                                                   .breakAfter = true,
                                                   .hasMetrics = true,
                                                   .ascent = run.font.size,
                                                   .descent = run.font.size * 0.25f});
                if (!added) {
                    return added;
                }
            }

            // 앞에서 뒤로 쓰는 글만 있다.
            if (clusters.Size() > firstOfRun) {
                clusters[firstOfRun].spaceLeft = run.spaceBefore;
                clusters[firstOfRun].advance += run.spaceBefore;
                clusters.Last().spaceRight = run.spaceAfter;
                clusters.Last().advance += run.spaceAfter;
            }

            start = run.byteEnd;
        }

        const float size = options.defaultFont.size;
        auto set = label.SetShapedText(plain, clusters.View(), {}, size * lineHeightScale, false,
                                       {}, size);
        if (set && failAfterShaping > 0) {
            --failAfterShaping;
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        return set;
    }

    uint64 ShapingGeneration() const noexcept override {
        return generation;
    }

    void RequestReshape() noexcept override {
        ++reshapeRequests;
    }

    Array<TextShapeRun> runs;
    // 글꼴 언어 세대다(시험이 올려 글꼴 언어 변경을 흉내 낸다 — Localization 9.3절 LZ3f1).
    uint64 generation = 0;
    // 글자 폭·줄 높이의 글꼴 크기 배율이다(SwitchTestFontLanguage가 바꿔 새 글꼴의 다른
    // 글리프를 흉내 낸다 — 다시 셰이핑했는지를 폭으로 본다).
    float advanceScale = DefaultTestAdvanceScale;
    float lineHeightScale = DefaultTestLineHeightScale;
    // 마지막으로 모양 낸 글자다(툴팁·힌트 확인).
    String last;
    // ShapeRuns를 부른 수다(다시 분석 생략 확인).
    uint32 shapeCalls = 0;
    // 0보다 크면 다음 ShapeRuns가 레이블을 바꾼 뒤 OutOfMemory로 실패하고 1 줄인다(실패 경로 시험).
    uint32 failAfterShaping = 0;
    // 글꼴을 아직 읽는 중인 셰이퍼 흉내다(SetTestFontReady가 바꾼다).
    bool pending = false;
    // RequestReshape를 부른 수다(세대는 시험이 올린다).
    uint32 reshapeRequests = 0;
    // 한 클러스터에 드는 코드 포인트 수다(2면 결합 글자처럼 두 개가 한 묶음이다).
    uint32 clusterPoints = 1;

private:
    Allocator& allocator_;
};

// 글꼴 언어 변경을 흉내 낸다(Localization 9.3절 LZ3f1·LZ3f4): 셰이퍼 세대를 올리고 글자 폭·줄
// 높이 배율을 바꾼 뒤 app의 모든 요소가 다음 측정에서 문구 적용 훅을 다시 받게 한다(UiWindowSet이
// 글꼴 세대가 오르면 거는 것과 같다).
inline void SwitchTestFontLanguage(Application& app, RichTestShaper& shaper) noexcept {
    ++shaper.generation;
    shaper.advanceScale = SwitchedTestAdvanceScale;
    shaper.lineHeightScale = SwitchedTestLineHeightScale;
    app.InvalidateTextShaping();
}

// 글꼴 에셋을 읽기 시작하거나 다 읽은 것을 흉내 낸다. 셰이퍼 세대가 오르고, 묶인 글자는 다음
// 측정에서 다시 셰이핑한다.
inline void SetTestFontReady(Application& app, RichTestShaper& shaper, bool ready) noexcept {
    shaper.pending = !ready;
    ++shaper.generation;
    app.InvalidateTextShaping();
}

inline constexpr float RichTestFontSize = 10.0f;

struct RichBench {
    explicit RichBench(Allocator& allocator) noexcept : allocator(allocator) {
    }

    bool Make() noexcept {
        auto madeShaper = SharedPtr<RichTestShaper>::TryMake(allocator, allocator);
        if (!madeShaper) {
            return false;
        }

        shaper = madeShaper.Value();
        auto made = SharedPtr<RichText>::TryMake(allocator, allocator, shaper);
        if (!made || !made.Value()->Initialize({.font = {.size = RichTestFontSize}})) {
            return false;
        }

        rich = made.Value();
        return true;
    }

    bool Set(StringView markup) noexcept {
        Text text = Text::FromValue(markup);
        return text.IsValid() && rich->SetText(text);
    }

    bool Layout(Vec2 size) noexcept {
        return rich->Prepass(1) && rich->Arrange(Geometry::Root(size, {}));
    }

    Allocator& allocator;
    SharedPtr<RichTestShaper> shaper;
    SharedPtr<RichText> rich;
};

} // namespace rocks::ui
