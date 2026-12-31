// 조합 글꼴 탐색이다(Docs/Design/Font 6.3·6.8절). 규칙은 UE
// FCompositeFontCache(FontCacheCompositeFont.cpp 198–208·394–406·610–679·917–944행)와 같다.
#include <Core/Assert.h>
#include <Core/Text/Name.h>
#include <TextLayout/CompositeFont.h>
#include <TextLayout/LostFaceRetry.h>

namespace rocks::text {

namespace {

// 유니코드 code point의 최댓값이다.
constexpr uint32 MaxCodePoint = 0x10FFFF;

// 글리프가 없을 때 다시 고르는 대체 문자(U+FFFD)다.
constexpr uint32 ReplacementCharacter = 0xFFFD;

// 줄 metric을 고를 때 쓰는 글자다(라틴 대문자).
constexpr uint32 LineMetricsCodePoint = 'A';

// culture 부모를 나누는 구분자다(ko-KR → ko, zh_Hant → zh).
bool IsCultureSeparator(char value) noexcept {
    return value == '-' || value == '_';
}

// culture가 목록의 culture이거나 그 자식(culture가 "목록-…")이면 true다. 대소문자는 ASCII 무시.
bool MatchesCulture(const Array<String>& cultures, StringView culture) noexcept {
    for (usize index = 0; index < cultures.Size(); ++index) {
        const StringView candidate = cultures[index].View();
        if (candidate.ByteCount() == 0 || candidate.ByteCount() > culture.ByteCount()) {
            continue;
        }

        if (!EqualsIgnoringAsciiCase(StringView(culture.Data(), candidate.ByteCount()),
                                     candidate)) {
            continue;
        }

        if (candidate.ByteCount() == culture.ByteCount() ||
            IsCultureSeparator(culture.Data()[candidate.ByteCount()])) {
            return true;
        }
    }

    return false;
}

// 이름은 에셋의 Name과 같은 규칙으로 견준다("bold"와 "Bold"는 같다). None은 "정하지 않음"이라 찾지
// 않는다.
const CompositeFontEntry* FindTypefaceEntry(const CompositeFontTypeface& typeface,
                                            StringView name) noexcept {
    if (NameTextEquals(name, StringView())) {
        return nullptr;
    }

    for (const CompositeFontEntry& entry : typeface.entries) {
        if (NameTextEquals(entry.name.View(), name)) {
            return &entry;
        }
    }

    return nullptr;
}

// offset부터 다음 낱말을 word에 쓰고 그 뒤로 옮긴다. 낱말이 없으면 거짓이다.
bool NextStyleWord(StringView style, usize& offset, StringView& word) noexcept {
    while (offset < style.ByteCount() && style.Data()[offset] == ' ') {
        ++offset;
    }

    const usize start = offset;
    while (offset < style.ByteCount() && style.Data()[offset] != ' ') {
        ++offset;
    }

    word = StringView(style.Data() + start, offset - start);
    return offset != start;
}

// reference의 낱말 가운데 style에 든 수다(UE GetBestMatchFontForAttributes의 MatchCount).
uint32 CountSharedStyleWords(StringView reference, StringView style) noexcept {
    uint32 count = 0;
    usize referenceOffset = 0;
    StringView wanted;
    while (NextStyleWord(reference, referenceOffset, wanted)) {
        usize offset = 0;
        StringView word;
        while (NextStyleWord(style, offset, word)) {
            if (EqualsIgnoringAsciiCase(wanted, word)) {
                ++count;
                break;
            }
        }
    }

    return count;
}

} // namespace

ResolvedCompositeFont::ResolvedCompositeFont(Allocator& allocator, FontFaceCache& faces) noexcept
    : allocator_(allocator), faces_(faces), held_(allocator), defaultTypeface_(allocator),
      fallbackTypeface_(allocator), subTypefaces_(allocator), culture_(allocator) {
}

ResolvedCompositeFont::~ResolvedCompositeFont() noexcept {
    for (const FontFaceId face : held_) {
        faces_.Release(face);
    }
}

Result<FontFaceId> ResolvedCompositeFont::HoldFace(const FontFaceDesc& desc) noexcept {
    // 목록 자리를 먼저 잡는다(얻은 칸을 놓을 곳이 없는 일이 없게).
    if (auto reserved = held_.TryEnsureCapacity(held_.Size() + 1); !reserved) {
        return Result<FontFaceId>::Failure(reserved.Error());
    }

    auto face = faces_.Acquire(desc);
    if (face) {
        (void)held_.TryPushBack(face.Value());
    }

    return face;
}

Result<void> ResolvedCompositeFont::AddTypeface(Span<const CompositeTypefaceEntry> entries,
                                                float scalingFactor,
                                                CompositeFontTypeface& out) noexcept {
    if (!(scalingFactor > 0.0f)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out.scalingFactor = scalingFactor;
    if (auto reserved = out.entries.TryReserve(entries.Size()); !reserved) {
        return reserved;
    }

    for (const CompositeTypefaceEntry& source : entries) {
        auto entry = out.entries.TryEmplaceBack(allocator_);
        if (!entry) {
            return Result<void>::Failure(entry.Error());
        }

        if (auto named = entry.Value()->name.TryAssign(source.name); !named) {
            return named;
        }

        auto face = HoldFace(source.face);
        if (!face) {
            return Result<void>::Failure(face.Error());
        }

        entry.Value()->face = face.Value();
    }

    return Result<void>::Success();
}

Result<void> ResolvedCompositeFont::OpenAll() noexcept {
    Result<void> first = Result<void>::Success();
    for (const FontFaceId face : held_) {
        if (auto opened = faces_.OpenBlocking(face); !opened && first) {
            first = Result<void>::Failure(opened.Error());
        }
    }

    return first;
}

Result<void> ResolvedCompositeFont::OpenTypeface(StringView name) noexcept {
    const CompositeFontEntry* const entry = FindTypefaceEntry(defaultTypeface_, name);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto opened = faces_.OpenBlocking(entry->face);
    return opened ? Result<void>::Success() : Result<void>::Failure(opened.Error());
}

Result<UniquePtr<ResolvedCompositeFont>>
ResolvedCompositeFont::TryCreate(Allocator& allocator, FontFaceCache& faces,
                                 const CompositeFontSpec& spec) noexcept {
    using Created = Result<UniquePtr<ResolvedCompositeFont>>;
    if (spec.defaultTypeface.Size() == 0) {
        return Created::Failure(ErrorCode::InvalidArgument);
    }

    auto made = UniquePtr<ResolvedCompositeFont>::TryMake(allocator, allocator, faces);
    if (!made) {
        return Created::Failure(made.Error());
    }

    ResolvedCompositeFont& font = *made.Value();
    if (auto added = font.AddTypeface(spec.defaultTypeface, 1.0f, font.defaultTypeface_); !added) {
        return Created::Failure(added.Error());
    }

    if (auto added = font.AddTypeface(spec.fallbackTypeface, spec.fallbackScalingFactor,
                                      font.fallbackTypeface_);
        !added) {
        return Created::Failure(added.Error());
    }

    if (auto reserved = font.subTypefaces_.TryReserve(spec.subTypefaces.Size()); !reserved) {
        return Created::Failure(reserved.Error());
    }

    for (usize index = 0; index < spec.subTypefaces.Size(); ++index) {
        const CompositeSubTypeface& source = spec.subTypefaces[index];
        auto sub = font.subTypefaces_.TryEmplaceBack(allocator);
        if (!sub) {
            return Created::Failure(sub.Error());
        }

        if (source.typeface.Size() == 0) {
            return Created::Failure(ErrorCode::InvalidArgument);
        }

        if (auto added =
                font.AddTypeface(source.typeface, source.scalingFactor, sub.Value()->typeface);
            !added) {
            return Created::Failure(added.Error());
        }

        for (usize range = 0; range < source.ranges.Size(); ++range) {
            const CodePointRange value = source.ranges[range];
            if (value.first > value.last || value.last > MaxCodePoint) {
                return Created::Failure(ErrorCode::InvalidArgument);
            }

            if (auto added = sub.Value()->ranges.TryPushBack(value); !added) {
                return Created::Failure(added.Error());
            }
        }

        for (usize culture = 0; culture < source.cultures.Size(); ++culture) {
            auto entry = sub.Value()->cultures.TryEmplaceBack(allocator);
            if (!entry) {
                return Created::Failure(entry.Error());
            }

            if (auto copied = entry.Value()->TryAssign(source.cultures[culture]); !copied) {
                return Created::Failure(copied.Error());
            }
        }
    }

    if (spec.lastResort.data.Get() != nullptr) {
        auto face = font.HoldFace(spec.lastResort);
        if (!face) {
            return Created::Failure(face.Error());
        }

        font.lastResort_ = face.Value();
    }

    // culture 없이 시작한다(일반 구간 표만 — culture 지정 보조 typeface는 무시).
    if (auto built = font.SetCulture(StringView()); !built) {
        return Created::Failure(built.Error());
    }

    return Created::Success(Move(made.Value()));
}

Result<void> ResolvedCompositeFont::SetCulture(StringView culture) noexcept {
    auto built = BuildCulture(culture);
    if (!built) {
        return Result<void>::Failure(built.Error());
    }

    ApplyCulture(Move(built.Value()));
    return Result<void>::Success();
}

Result<CompositeFontCulture>
ResolvedCompositeFont::BuildCulture(StringView culture) const noexcept {
    using Built = Result<CompositeFontCulture>;
    CompositeFontCulture made(allocator_);
    made.owner = this;
    uint32 order = 0;
    for (usize sub = 0; sub < subTypefaces_.Size(); ++sub) {
        const CompositeFontSubTypeface& value = subTypefaces_[sub];
        Array<CompositeFontRange>* target = nullptr;
        if (value.cultures.Size() == 0) {
            target = &made.generalRanges;
        } else if (culture.ByteCount() != 0 && MatchesCulture(value.cultures, culture)) {
            target = &made.priorityRanges;
        }

        for (usize range = 0; range < value.ranges.Size(); ++range, ++order) {
            if (target == nullptr) {
                continue;
            }

            const CompositeFontRange entry{value.ranges[range].first, value.ranges[range].last,
                                           static_cast<int32>(sub), order};
            if (auto added = target->TryPushBack(entry); !added) {
                return Built::Failure(added.Error());
            }
        }
    }

    if (auto copied = made.culture.TryAssign(culture); !copied) {
        return Built::Failure(copied.Error());
    }

    return Built::Success(Move(made));
}

void ResolvedCompositeFont::ApplyCulture(CompositeFontCulture&& prepared) noexcept {
    ROCKS_ASSERT(prepared.owner == this);
    culture_ = Move(prepared);
}

int32 ResolvedCompositeFont::FindRange(const Array<CompositeFontRange>& ranges,
                                       uint32 codePoint) const noexcept {
    // 덮는 구간 중 가장 작은 구간(크기가 같으면 먼저 선언한 구간)이 이긴다(UE 394–406행).
    int32 best = -1;
    uint32 bestSize = 0;
    uint32 bestOrder = 0;
    for (usize index = 0; index < ranges.Size(); ++index) {
        const CompositeFontRange& range = ranges[index];
        if (codePoint < range.first || codePoint > range.last) {
            continue;
        }

        const uint32 size = range.last - range.first;
        if (best < 0 || size < bestSize || (size == bestSize && range.order < bestOrder)) {
            best = range.subTypeface;
            bestSize = size;
            bestOrder = range.order;
        }
    }

    return best;
}

bool ResolvedCompositeFont::FindGlyph(Search& search, FontFaceId face, uint32& glyph) noexcept {
    auto opened = faces_.Open(face);
    auto found = opened ? opened.Value()->GlyphIndex(search.codePoint)
                        : Result<uint32>::Failure(opened.Error());
    if (!found) {
        search.error = found.Error();
        search.stopped = FontFaceCache::IsRetryable(found.Error());
        return false;
    }

    glyph = found.Value();
    return true;
}

const CompositeFontEntry*
ResolvedCompositeFont::MatchStyle(Search& search, const CompositeFontTypeface& typeface,
                                  const CompositeFontEntry& reference) noexcept {
    if (typeface.entries.Size() == 1) {
        return &typeface.entries[0];
    }

    const auto styleOf = [this, &search](FontFaceId face, StringView& style) noexcept {
        auto found = faces_.StyleName(face);
        if (!found) {
            search.error = found.Error();
            search.stopped = FontFaceCache::IsRetryable(found.Error());
            return false;
        }

        style = found.Value();
        return true;
    };
    // 기준 face를 열지 못하면 맞출 style이 없다(첫 entry를 본다).
    StringView wanted;
    if (!styleOf(reference.face, wanted)) {
        return nullptr;
    }

    const CompositeFontEntry* best = nullptr;
    uint32 bestCount = 0;
    for (const CompositeFontEntry& entry : typeface.entries) {
        StringView style;
        if (!styleOf(entry.face, style)) {
            if (search.stopped) {
                return nullptr;
            }

            continue;
        }

        const uint32 count = CountSharedStyleWords(wanted, style);
        if (best == nullptr || count > bestCount) {
            best = &entry;
            bestCount = count;
        }
    }

    return best;
}

bool ResolvedCompositeFont::FindInTypeface(Search& search, const CompositeFontTypeface& typeface,
                                           StringView typefaceName, bool matchDefaultStyle,
                                           bool anyFace, FontSelection& out) noexcept {
    if (search.stopped || typeface.entries.Size() == 0) {
        return false;
    }

    const auto accept = [&](const CompositeFontEntry& entry) noexcept {
        uint32 glyph = 0;
        if (!FindGlyph(search, entry.face, glyph) || (glyph == 0 && !anyFace)) {
            return false;
        }

        out = {entry.face, typeface.scalingFactor, glyph, search.codePoint};
        return true;
    };
    const CompositeFontEntry* const named = FindTypefaceEntry(typeface, typefaceName);
    if (named != nullptr && accept(*named)) {
        return true;
    }

    const CompositeFontEntry* matched = nullptr;
    if (!search.stopped && matchDefaultStyle && &typeface != &defaultTypeface_) {
        const CompositeFontEntry* const reference =
            FindTypefaceEntry(defaultTypeface_, typefaceName);
        matched = reference != nullptr ? MatchStyle(search, typeface, *reference) : nullptr;
        if (matched != nullptr && matched != named && accept(*matched)) {
            return true;
        }
    }

    // 이미 본 entry는 다시 보지 않는다.
    const CompositeFontEntry* const primary = &typeface.entries[0];
    return !search.stopped && primary != named && primary != matched && accept(*primary);
}

FontSelection ResolvedCompositeFont::SelectOnce(uint32 codePoint, StringView typefaceName,
                                                FontFallback fallback) noexcept {
    const CompositeFontTypeface* chosen = &defaultTypeface_;
    int32 sub = FindRange(culture_.priorityRanges, codePoint);
    if (sub < 0) {
        sub = FindRange(culture_.generalRanges, codePoint);
    }

    if (sub >= 0) {
        chosen = &subTypefaces_[static_cast<usize>(sub)].typeface;
    }

    Search search{.codePoint = codePoint};
    FontSelection selection;
    if (FindInTypeface(search, *chosen, typefaceName, true, false, selection)) {
        return selection;
    }

    // 보조 typeface에 글자가 없을 수 있다.
    if (chosen != &defaultTypeface_ &&
        FindInTypeface(search, defaultTypeface_, typefaceName, false, false, selection)) {
        return selection;
    }

    // fallback typeface는 글리프 검사 없이 받는다(UE 662행). 그 face에도 글리프가 없으면 아래
    // 마지막 fallback을 본다(UE SlateFontRenderer.cpp 390–403행 — Docs/Design/Font 6.3절 5항).
    // fallback이 없으면 기본 typeface의 .notdef고(UE 670행), 기본 face를 열지 못했으면 고른
    // typeface의 것이다.
    const bool placed =
        FindInTypeface(search, fallbackTypeface_, typefaceName, true, true, selection) ||
        FindInTypeface(search, defaultTypeface_, typefaceName, false, true, selection) ||
        FindInTypeface(search, *chosen, typefaceName, true, true, selection);
    if (placed && selection.glyphIndex != 0) {
        return selection;
    }

    if (!search.stopped && fallback != FontFallback::None && !lastResort_.IsNull()) {
        uint32 glyph = 0;
        if (FindGlyph(search, lastResort_, glyph) && (glyph != 0 || !placed)) {
            return {lastResort_, 1.0f, glyph, codePoint};
        }
    }

    if (placed && !search.stopped) {
        return selection;
    }

    return {.codePoint = codePoint, .error = search.error};
}

FontSelection ResolvedCompositeFont::Select(uint32 codePoint, StringView typefaceName,
                                            FontFallback fallback) noexcept {
    const auto isRetryable = [](const FontSelection& selection) noexcept {
        return selection.face.IsNull() && FontFaceCache::IsRetryable(selection.error);
    };
    const FontSelection first = SelectOnce(codePoint, typefaceName, fallback);
    if (first.glyphIndex != 0 || codePoint == ReplacementCharacter || isRetryable(first)) {
        return first;
    }

    // 어디에도 글리프가 없으면 U+FFFD로 다시 고른다(UE SlateTextShaper 599–604행).
    const FontSelection replacement = SelectOnce(ReplacementCharacter, typefaceName, fallback);
    return replacement.glyphIndex != 0 || isRetryable(replacement) ? replacement : first;
}

Result<FontMetrics> ResolvedCompositeFont::LineMetrics(StringView typefaceName, float size,
                                                       float scale) noexcept {
    return RetryLostFaces(faces_, [&]() noexcept -> Result<FontMetrics> {
        const FontSelection selection =
            Select(LineMetricsCodePoint, typefaceName, FontFallback::None);
        if (selection.face.IsNull()) {
            return Result<FontMetrics>::Failure(selection.error);
        }

        auto face = faces_.Open(selection.face);
        return face ? face.Value()->Metrics(size, scale)
                    : Result<FontMetrics>::Failure(face.Error());
    });
}

} // namespace rocks::text
