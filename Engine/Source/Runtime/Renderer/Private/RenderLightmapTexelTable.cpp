#include <Renderer/RenderLightmapTexelTable.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Renderer/RendererLog.h>

namespace rocks::render {

namespace render_lightmap_texel_table_cpp {

constexpr uint32 HeaderWords = 1;
constexpr uint32 EntryWords = 2;
constexpr uint32 HeightShift = 16;

// 목록의 배치다.
struct Plan {
    // 테이블의 칸 수(가장 큰 atlas 번호 + 1)다.
    uint32 entries = 0;
    // 실을 atlas의 수(목록의 앞에서부터)와 버퍼의 낱말 수다.
    usize atlases = 0;
    uint64 words = 0;
    // null이 아니면 목록이 틀렸다(영어 정적 문구).
    const char* violation = nullptr;
};

const char* Validate(const RenderLightmapTexelMarks& marks) noexcept {
    if (marks.atlas.IsNull() || marks.atlas.slot.index >= RenderIdIndexLimit) {
        return "the atlas id is null or out of range";
    }

    if (marks.width == 0 || marks.height == 0 || marks.width > RenderLightmapTexelMaxSize ||
        marks.height > RenderLightmapTexelMaxSize) {
        return "the atlas size is zero or too large";
    }

    if (marks.words.Size() != RenderLightmapTexelWordCount(marks.width, marks.height)) {
        return "the texel count does not match the atlas size";
    }

    return nullptr;
}

Plan MakePlan(Span<const RenderLightmapTexelMarks> list) noexcept {
    Plan plan;
    for (const RenderLightmapTexelMarks& marks : list) {
        plan.violation = Validate(marks);
        if (plan.violation != nullptr) {
            return plan;
        }

        plan.entries = math::Max(plan.entries, marks.atlas.slot.index + 1);
    }

    if (list.IsEmpty()) {
        return plan;
    }

    constexpr uint64 MaxWords = RenderLightmapTexelTable::MaxBytes / sizeof(uint32);
    plan.words = HeaderWords + uint64{plan.entries} * EntryWords;
    if (plan.words > MaxWords) {
        plan.violation = "an atlas index is too large for the texel mark table";
        return plan;
    }

    for (const RenderLightmapTexelMarks& marks : list) {
        if (plan.words + marks.words.Size() > MaxWords) {
            break;
        }

        plan.words += marks.words.Size();
        ++plan.atlases;
    }

    return plan;
}

} // namespace render_lightmap_texel_table_cpp

RenderLightmapTexelTable::RenderLightmapTexelTable(Allocator& allocator) noexcept
    : words_(allocator) {
}

Result<void> RenderLightmapTexelTable::Reserve(const SceneChangeList& changes) noexcept {
    using namespace render_lightmap_texel_table_cpp;
    if (!changes.lightmapTexelMarksChanged) {
        return Result<void>::Success();
    }

    const Plan plan = MakePlan(changes.lightmapTexelMarks);
    return plan.violation != nullptr ? Result<void>::Success()
                                     : words_.TryEnsureCapacity(static_cast<usize>(plan.words));
}

void RenderLightmapTexelTable::Apply(const SceneChangeList& changes) noexcept {
    using namespace render_lightmap_texel_table_cpp;
    if (!changes.lightmapTexelMarksChanged) {
        return;
    }

    const Span<const RenderLightmapTexelMarks> list = changes.lightmapTexelMarks;
    const Plan plan = MakePlan(list);
    if (plan.violation != nullptr) {
        ++contractViolations_;
        Log::Error(LogRenderer, "Render lightmap texel marks ignored: {Reason}", plan.violation);
        return;
    }

    ++revision_;
    if (list.IsEmpty()) {
        // 보기를 끄면 메모리도 놓는다.
        words_ = Array<uint32>(words_.GetAllocator());
        return;
    }

    // 자리는 Reserve가 잡았다.
    words_.Clear();

    const usize tableWords = HeaderWords + usize{plan.entries} * EntryWords;
    (void)words_.TryResize(tableWords);
    words_[0] = plan.entries;
    for (const RenderLightmapTexelMarks& marks : list.Left(plan.atlases)) {
        const usize entry = HeaderWords + usize{marks.atlas.slot.index} * EntryWords;
        words_[entry] = static_cast<uint32>(words_.Size() * sizeof(uint32));
        words_[entry + 1] = marks.width | (marks.height << HeightShift);
        (void)words_.TryAppend(marks.words);
    }

    if (plan.atlases < list.Size() && !isOverflowReported_) {
        isOverflowReported_ = true;
        Log::Warning(LogRenderer,
                     "Lightmap texel marks need more than {Limit} MiB; the last atlases are shown "
                     "as unknown",
                     MaxBytes / (uint64{1024} * 1024));
    }
}

} // namespace rocks::render
