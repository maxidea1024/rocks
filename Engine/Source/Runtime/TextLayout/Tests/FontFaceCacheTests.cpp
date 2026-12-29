#include "FontSourceTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <Platform/Thread.h>
#include <TestSupport/Test.h>
#include <TextLayout/CompositeFont.h>
#include <TextLayout/FontFaceCache.h>
#include <TextLayout/GlyphCache.h>
#include <TextLayout/TextParagraphShaper.h>
#include <TextLayout/TextShaper.h>

using namespace rocks;
namespace font_face_cache_tests_file {

// face를 처음 쓸 때 여는 cache와 조합 글꼴이 face를 고르는 차례의 시험이다(Docs/Design/Font 13.3절
// FT3a). 가짜 backend가 하위 face 번호마다 정해진 style·글자·오류를 가진 face를 열고 연 횟수를
// 세므로, 어떤 face를 열었는지까지 단언한다.

namespace {

// 가짜 face 하나의 정의다.
struct FakeFaceDef {
    StringView style = "Regular";
    // 글리프가 있는 ASCII 글자다.
    StringView characters = {};
    // None이 아니면 여는 데 실패한다.
    ErrorCode error = ErrorCode::None;
    // None이 아니면 연 face가 다음에 원본을 읽을 때(metric·셰이핑·래스터·윤곽) 이 오류로 실패한다.
    // 다시 시도할 수 없는 오류면 face를 잃는다.
    ErrorCode readError = ErrorCode::None;
    // 0이 아니면 이 글자의 글리프 번호를 찾다가 IoError로 face를 잃는다.
    uint32 lostAtCodePoint = 0;
};

constexpr usize MaxFakeFaces = 8;
constexpr uint32 Replacement = 0xFFFD;

class FakeStyledFace final : public text::BackendFace {
public:
    // def는 이 face보다 오래 산다(backend의 배열). 연 뒤에 바꾼 readError도 본다.
    explicit FakeStyledFace(const FakeFaceDef& def) noexcept : def_(def), live_(def) {
    }

    ErrorCode Failure() const noexcept override {
        return failure_;
    }

    Result<void> Info(text::FontFaceInfo& out) noexcept override {
        return out.style.TryAssign(def_.style);
    }

    Result<text::FontMetrics> Metrics(float, float) noexcept override {
        // 어느 face의 metric인지 알게 줄 높이가 글자 수다.
        const float height = static_cast<float>(def_.characters.ByteCount());
        const Result<void> read = ReadSource();
        return read ? Result<text::FontMetrics>::Success({.lineHeight = height})
                    : Result<text::FontMetrics>::Failure(read.Error());
    }

    Result<uint32> GlyphIndex(uint32 codePoint) noexcept override {
        if (def_.lostAtCodePoint != 0 && codePoint == def_.lostAtCodePoint) {
            failure_ = ErrorCode::IoError;
        }

        if (failure_ != ErrorCode::None) {
            return Result<uint32>::Failure(failure_);
        }

        for (usize index = 0; index < def_.characters.ByteCount(); ++index) {
            if (static_cast<uint8>(def_.characters.Data()[index]) == codePoint) {
                return Result<uint32>::Success(codePoint);
            }
        }

        return Result<uint32>::Success(0);
    }

    Result<void> Shape(const text::ShapeRunRequest& request,
                       Array<text::ShapedGlyph>& out) noexcept override {
        if (auto read = ReadSource(); !read) {
            return read;
        }

        for (usize index = 0; index < request.text.ByteCount(); ++index) {
            text::ShapedGlyph glyph;
            glyph.glyphIndex = static_cast<uint8>(request.text.Data()[index]);
            glyph.cluster = request.clusterBase + static_cast<uint32>(index);
            if (auto added = out.TryPushBack(glyph); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    Result<void> Rasterize(const text::GlyphRasterRequest&, text::GlyphBitmap&) noexcept override {
        const Result<void> read = ReadSource();
        return Result<void>::Failure(read ? ErrorCode::Unsupported : read.Error());
    }

    Result<void> ExtractGeometry(uint32, text::GlyphGeometry&) noexcept override {
        const Result<void> read = ReadSource();
        return Result<void>::Failure(read ? ErrorCode::Unsupported : read.Error());
    }

private:
    Result<void> ReadSource() noexcept {
        if (failure_ == ErrorCode::None && !text::IsRetryableFontError(live_.readError)) {
            failure_ = live_.readError;
        }

        const ErrorCode error = failure_ != ErrorCode::None ? failure_ : live_.readError;
        return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
    }

    FakeFaceDef def_;
    const FakeFaceDef& live_;
    ErrorCode failure_ = ErrorCode::None;
};

// 하위 face 번호로 defs의 face를 연다. 경계는 글자마다, 방향은 왼쪽부터다(ASCII 글만 받는다).
class FakeStyledBackend final : public text::TextBackend {
public:
    explicit FakeStyledBackend(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<int32> CountSubFaces(const text::FontFaceData&) noexcept override {
        return Result<int32>::Success(static_cast<int32>(MaxFakeFaces));
    }

    Result<UniquePtr<text::BackendFace>>
    OpenFace(const text::FontFaceDesc& desc) noexcept override {
        using Opened = Result<UniquePtr<text::BackendFace>>;
        const usize index = static_cast<usize>(desc.subFaceIndex);
        ++opens[index];
        if (defs[index].error != ErrorCode::None) {
            return Opened::Failure(defs[index].error);
        }

        auto made = UniquePtr<FakeStyledFace>::TryMake(allocator_, defs[index]);
        return made ? Opened::Success(Move(made.Value())) : Opened::Failure(made.Error());
    }

    Result<void> FindBoundaries(text::TextBoundaryKind, StringView utf8, StringView,
                                Array<usize>& out) noexcept override {
        out.Clear();
        for (usize index = 1; index <= utf8.ByteCount(); ++index) {
            if (auto added = out.TryPushBack(index); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    Result<void> ResolveBidi(StringView utf8, text::TextBaseDirection, Array<text::BidiRun>& out,
                             bool& rightToLeft) noexcept override {
        rightToLeft = false;
        out.Clear();
        return out.TryPushBack({0, utf8.ByteCount(), false});
    }

    Result<void> GenerateDistanceField(const text::GlyphGeometry&,
                                       const text::DistanceFieldRequest&,
                                       text::GlyphBitmap&) const noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    uint32 TotalOpens() const noexcept {
        uint32 total = 0;
        for (const uint32 count : opens) {
            total += count;
        }

        return total;
    }

    FakeFaceDef defs[MaxFakeFaces];
    uint32 opens[MaxFakeFaces] = {};

private:
    Allocator& allocator_;
};

struct Scene {
    Scene() noexcept {
        const uint8 bytes[] = {1};
        auto loaded = text::FontFaceData::TryCreate(allocator, bytes);
        auto made = UniquePtr<FakeStyledBackend>::TryMake(allocator, allocator);
        REQUIRE(loaded && made);
        data = Move(loaded.Value());
        backend = made.Value().Get();
        auto created = text::FontFaceCache::TryCreate(allocator, Move(made.Value()));
        REQUIRE(created);
        faces = Move(created.Value());
    }

    text::FontFaceDesc Desc(int32 index) const noexcept {
        return {.data = data, .subFaceIndex = index};
    }

    text::CompositeTypefaceEntry Entry(StringView name, int32 index) const noexcept {
        return {.name = name, .face = Desc(index)};
    }

    UniquePtr<text::ResolvedCompositeFont> Resolve(const text::CompositeFontSpec& spec) noexcept {
        auto font = text::ResolvedCompositeFont::TryCreate(allocator, *faces, spec);
        return font ? Move(font.Value()) : UniquePtr<text::ResolvedCompositeFont>();
    }

    // face가 번호 index의 정의를 연 칸인지다(같은 기술은 같은 칸이다).
    bool IsFace(text::FontFaceId face, int32 index) noexcept {
        auto acquired = faces->Acquire(Desc(index));
        if (!acquired) {
            return false;
        }

        faces->Release(acquired.Value());
        return acquired.Value() == face;
    }

    SystemAllocator allocator;
    SharedPtr<const text::FontFaceData> data;
    UniquePtr<text::FontFaceCache> faces;
    // faces가 소유한다.
    FakeStyledBackend* backend = nullptr;
};

// 보조 typeface가 맡는 소문자 구간이다.
constexpr text::CodePointRange LowerLatin{'a', 'z'};

} // namespace

// 조합 글꼴은 만들 때 face를 열지 않고, 글자가 필요로 하는 face만 연다.
TEST(TextLayout_FontFacesOpenOnFirstUse) {
    Scene scene;
    REQUIRE(scene.faces);
    scene.backend->defs[0].characters = "AB";
    scene.backend->defs[1].characters = "AB";
    scene.backend->defs[2].characters = "ab";
    const text::CompositeTypefaceEntry base[] = {scene.Entry("Regular", 0), scene.Entry("Bold", 1)};
    const text::CompositeTypefaceEntry lower[] = {scene.Entry("Regular", 2)};
    const text::CodePointRange ranges[] = {LowerLatin};
    const text::CompositeSubTypeface subs[] = {{.typeface = lower, .ranges = ranges}};
    auto font = scene.Resolve({.defaultTypeface = base, .subTypefaces = subs});
    REQUIRE(font);
    CHECK(scene.faces->FaceCount() == 3 && scene.faces->OpenFaceCount() == 0);
    CHECK(scene.backend->TotalOpens() == 0);

    CHECK(scene.IsFace(font->Select('A', "Bold", text::FontFallback::None).face, 1));
    CHECK(scene.backend->opens[1] == 1 && scene.backend->TotalOpens() == 1);
    CHECK(scene.IsFace(font->Select('B', "Bold", text::FontFallback::None).face, 1));
    CHECK(scene.backend->TotalOpens() == 1);
    // 보조 typeface의 entry가 하나면 style을 비교하려고 기본 face를 열지 않는다.
    CHECK(scene.IsFace(font->Select('a', "Bold", text::FontFallback::None).face, 2));
    CHECK(scene.backend->opens[0] == 0 && scene.backend->TotalOpens() == 2);

    REQUIRE(font->OpenAll());
    CHECK(scene.faces->OpenFaceCount() == 3 && scene.backend->TotalOpens() == 3);
}

// typeface 하나에서 고르는 차례다(UE FontCacheCompositeFont.cpp 614–650행): 이름이 맞는 entry →
// 기본 typeface의 같은 이름 face와 style 낱말이 가장 많이 맞는 entry → 첫 entry.
TEST(TextLayout_FontSelectionFollowsTheUnrealOrder) {
    Scene scene;
    REQUIRE(scene.faces);
    // 기본: Heavy는 style이 "Bold Italic"인 face다.
    scene.backend->defs[0] = {"Regular", "A"};
    scene.backend->defs[1] = {"Bold Italic", "A"};
    // 보조: Regular, "bold", "Italic BOLD"(대소문자·순서가 달라도 낱말 둘이 맞는다).
    scene.backend->defs[2] = {"Regular", "abc"};
    scene.backend->defs[3] = {"bold", "ab"};
    scene.backend->defs[4] = {"Italic BOLD", "a"};
    const text::CompositeTypefaceEntry base[] = {scene.Entry("Regular", 0),
                                                 scene.Entry("Heavy", 1)};
    const text::CompositeTypefaceEntry lower[] = {scene.Entry("Plain", 2), scene.Entry("Strong", 3),
                                                  scene.Entry("Slanted", 4)};
    const text::CodePointRange ranges[] = {LowerLatin};
    const text::CompositeSubTypeface subs[] = {{.typeface = lower, .ranges = ranges}};
    auto font = scene.Resolve({.defaultTypeface = base, .subTypefaces = subs});
    REQUIRE(font);

    // 1. 이름이 맞는 entry다. style을 비교하지 않으므로 다른 face를 열지 않는다.
    CHECK(scene.IsFace(font->Select('a', "Strong", text::FontFallback::None).face, 3));
    CHECK(scene.backend->TotalOpens() == 1);
    // 이름이 맞아도 글리프가 없으면 첫 entry로 간다(기본 typeface에는 "Slanted"가 없다).
    CHECK(scene.IsFace(font->Select('b', "Slanted", text::FontFallback::None).face, 2));
    // 2. 이름은 기본 typeface에만 있다. 그 face의 style과 가장 많이 맞는 entry다.
    CHECK(scene.IsFace(font->Select('a', "Heavy", text::FontFallback::None).face, 4));
    // 3. 맞춘 entry에 글리프가 없으면 첫 entry다(다음으로 비슷한 entry는 보지 않는다).
    CHECK(scene.IsFace(font->Select('b', "Heavy", text::FontFallback::None).face, 2));
    // 기본 typeface에도 없는 이름은 첫 entry다.
    CHECK(scene.IsFace(font->Select('a', "Unknown", text::FontFallback::None).face, 2));
    // 기본 typeface 안에서는 style을 비교하지 않는다.
    CHECK(scene.IsFace(font->Select('A', "Unknown", text::FontFallback::None).face, 0));
}

// 어디에도 없는 글자는 fallback typeface를 글리프 검사 없이 받고, 그것도 없으면 기본 typeface의
// .notdef다. 대체 문자(U+FFFD)가 없는 글꼴이라 원래 글자의 선택이 남는다.
TEST(TextLayout_FontSelectionFallsBackToNotdef) {
    Scene scene;
    REQUIRE(scene.faces);
    scene.backend->defs[0].characters = "A";
    scene.backend->defs[1].characters = "a";
    const text::CompositeTypefaceEntry base[] = {scene.Entry("Regular", 0)};
    const text::CompositeTypefaceEntry fallback[] = {scene.Entry("Regular", 1)};
    auto plain = scene.Resolve({.defaultTypeface = base});
    auto backed = scene.Resolve({.defaultTypeface = base, .fallbackTypeface = fallback});
    REQUIRE(plain && backed);
    const text::FontSelection missing = plain->Select('z', "Regular", text::FontFallback::None);
    CHECK(scene.IsFace(missing.face, 0) && missing.glyphIndex == 0 && missing.codePoint == 'z');
    const text::FontSelection placed = backed->Select('z', "Regular", text::FontFallback::None);
    CHECK(scene.IsFace(placed.face, 1) && placed.glyphIndex == 0);
    CHECK(scene.IsFace(backed->Select('a', "Regular", text::FontFallback::None).face, 1));
    CHECK(plain->Select(Replacement, "Regular", text::FontFallback::None).glyphIndex == 0);
}

// 기술이 같으면 조합 글꼴이 달라도 face와 글리프를 함께 쓴다.
TEST(TextLayout_CompositeFontsShareFaces) {
    Scene scene;
    REQUIRE(scene.faces);
    scene.backend->defs[0].characters = "A";
    const text::CompositeTypefaceEntry base[] = {scene.Entry("Regular", 0)};
    auto first = scene.Resolve({.defaultTypeface = base});
    auto second = scene.Resolve({.defaultTypeface = base});
    REQUIRE(first && second);
    const text::FontFaceId face = first->Select('A', "Regular", text::FontFallback::None).face;
    CHECK(second->Select('A', "Regular", text::FontFallback::None).face == face);
    CHECK(scene.faces->FaceCount() == 1 && scene.backend->opens[0] == 1);

    // 하나가 없어져도 다른 하나가 칸을 쥔다. 둘 다 없어지면 다음 정리가 칸을 없앤다.
    first.Reset();
    scene.faces->ReleaseUnused(true);
    CHECK(scene.faces->Contains(face) && scene.faces->OpenFaceCount() == 1);
    second.Reset();
    CHECK(scene.faces->Contains(face));
    scene.faces->ReleaseUnused(false);
    CHECK(!scene.faces->Contains(face) && scene.faces->FaceCount() == 0);

    // 옛 번호는 같은 자리에 든 새 face로 읽히지 않는다.
    auto reused = scene.faces->Acquire(scene.Desc(1));
    REQUIRE(reused);
    CHECK(reused.Value().index == face.index && reused.Value() != face);
    CHECK(scene.faces->Open(face).Error() == ErrorCode::NotFound);
    CHECK(scene.faces->StyleName(face).Error() == ErrorCode::NotFound);
    auto glyphs = text::GlyphCache::TryCreate(scene.allocator, *scene.faces, {});
    REQUIRE(glyphs);
    CHECK(glyphs.Value()->FindOrAdd({.face = face, .size = 12.0f}).Error() == ErrorCode::NotFound);
    scene.faces->Release(reused.Value());
}

// 정리는 앞 정리 뒤로 쓰지 않은 face만 닫고, 번호는 그대로 둔다. 닫은 face는 다시 쓰면 열린다.
TEST(TextLayout_ReleaseUnusedClosesIdleFaces) {
    Scene scene;
    REQUIRE(scene.faces);
    auto used = scene.faces->Acquire(scene.Desc(0));
    auto idle = scene.faces->Acquire(scene.Desc(1));
    REQUIRE(used && idle);
    // 이름은 연 뒤에 알고, 닫아도 남는다.
    CHECK(scene.faces->Name(idle.Value()).style.IsEmpty());
    REQUIRE(scene.faces->Open(used.Value()) && scene.faces->Open(idle.Value()));
    CHECK(!scene.faces->Name(idle.Value()).style.IsEmpty());
    // 첫 정리 앞에서는 둘 다 썼다.
    scene.faces->ReleaseUnused(true);
    CHECK(scene.faces->OpenFaceCount() == 2);
    REQUIRE(scene.faces->Open(used.Value()));
    // 닫지 않는 정리도 새 구간을 시작한다.
    scene.faces->ReleaseUnused(false);
    CHECK(scene.faces->OpenFaceCount() == 2);
    REQUIRE(scene.faces->Open(used.Value()));
    scene.faces->ReleaseUnused(true);
    CHECK(scene.faces->OpenFaceCount() == 1 && scene.faces->Contains(idle.Value()));
    CHECK(!scene.faces->Name(idle.Value()).style.IsEmpty());
    CHECK(scene.faces->OpenFaceCount() == 1 && scene.faces->Name({}).style.IsEmpty());
    REQUIRE(scene.faces->Open(idle.Value()));
    CHECK(scene.backend->opens[0] == 1 && scene.backend->opens[1] == 2);
    scene.faces->Release(used.Value());
    scene.faces->Release(idle.Value());
}

// 파일·형식 오류는 한 번만 읽고 기억한다. 다시 시도할 수 있는 오류 셋은 기억하지 않는다.
TEST(TextLayout_FontFaceCacheRemembersPermanentFailures) {
    Scene scene;
    REQUIRE(scene.faces);
    auto face = scene.faces->Acquire(scene.Desc(0));
    REQUIRE(face);
    scene.backend->defs[0].error = ErrorCode::OutOfMemory;
    CHECK(scene.faces->Open(face.Value()).Error() == ErrorCode::OutOfMemory);
    scene.backend->defs[0].error = ErrorCode::Cancelled;
    CHECK(scene.faces->Open(face.Value()).Error() == ErrorCode::Cancelled);
    scene.backend->defs[0].error = ErrorCode::ShuttingDown;
    CHECK(scene.faces->Open(face.Value()).Error() == ErrorCode::ShuttingDown);
    CHECK(scene.backend->opens[0] == 3);

    scene.backend->defs[0].error = ErrorCode::CorruptData;
    CHECK(scene.faces->Open(face.Value()).Error() == ErrorCode::CorruptData);
    scene.backend->defs[0].error = ErrorCode::None;
    CHECK(scene.faces->Open(face.Value()).Error() == ErrorCode::CorruptData);
    scene.faces->ReleaseUnused(true);
    CHECK(scene.faces->Open(face.Value()).Error() == ErrorCode::CorruptData);
    CHECK(scene.backend->opens[0] == 4);

    // 글리프 cache는 기억된 실패를 그리지 않는 글리프로 기억하고, 다시 시도할 오류는 그대로 낸다.
    auto retry = scene.faces->Acquire(scene.Desc(1));
    auto glyphs = text::GlyphCache::TryCreate(scene.allocator, *scene.faces, {});
    REQUIRE(retry && glyphs);
    auto broken = glyphs.Value()->FindOrAdd({.face = face.Value(), .size = 12.0f});
    CHECK(broken && !broken.Value().valid);
    scene.backend->defs[1].error = ErrorCode::OutOfMemory;
    CHECK(glyphs.Value()->FindOrAdd({.face = retry.Value(), .size = 12.0f}).Error() ==
          ErrorCode::OutOfMemory);
    CHECK(glyphs.Value()->Stats().glyphs == 1);
    scene.faces->Release(face.Value());
    scene.faces->Release(retry.Value());
}

// 열지 못한 face는 글리프가 없는 것으로 보고 다음으로 간다. 모두 실패하면 셰이핑이 그 오류로
// 실패한다. 잠깐의 실패는 다른 글꼴로 넘어가지 않고 바로 실패한다.
TEST(TextLayout_FailedFacesFallThroughOrFailTheShaping) {
    Scene scene;
    REQUIRE(scene.faces);
    scene.backend->defs[0] = {"Regular", "A", ErrorCode::CorruptData};
    scene.backend->defs[1] = {"Regular", "AB "};
    const text::CompositeTypefaceEntry base[] = {scene.Entry("Regular", 0)};
    const text::CompositeTypefaceEntry fallback[] = {scene.Entry("Regular", 1)};
    auto backed = scene.Resolve({.defaultTypeface = base, .fallbackTypeface = fallback});
    REQUIRE(backed);
    CHECK(backed->OpenAll().Error() == ErrorCode::CorruptData);
    // 실패한 face를 만난 뒤에도 나머지는 열었다.
    CHECK(scene.faces->OpenFaceCount() == 1);
    Array<text::ShapedGlyph> glyphs(scene.allocator);
    // 맨 앞 공백은 물려받을 face가 없어 스스로 고르고, 뒤의 공백은 앞 글자의 face를 쓴다.
    REQUIRE(text::ShapeText(scene.faces->Backend(), *backed, " A B", {}, glyphs));
    REQUIRE(glyphs.Size() == 4);
    for (const text::ShapedGlyph& glyph : glyphs) {
        CHECK(scene.IsFace(glyph.face, 1));
    }

    CHECK(scene.backend->opens[0] == 1);

    auto alone = scene.Resolve({.defaultTypeface = base});
    REQUIRE(alone);
    const text::FontSelection none = alone->Select('A', "Regular", text::FontFallback::All);
    CHECK(none.face.IsNull() && none.error == ErrorCode::CorruptData);
    CHECK(text::ShapeText(scene.faces->Backend(), *alone, " A", {}, glyphs).Error() ==
          ErrorCode::CorruptData);

    // 글자를 가진 fallback이 있어도 다시 시도할 오류면 멈춘다. 회복하면 원래 face다.
    scene.backend->defs[2] = {"Regular", "A", ErrorCode::OutOfMemory};
    const text::CompositeTypefaceEntry shaky[] = {scene.Entry("Regular", 2)};
    auto retried = scene.Resolve({.defaultTypeface = shaky, .fallbackTypeface = fallback});
    REQUIRE(retried);
    const text::FontSelection stopped = retried->Select('A', "Regular", text::FontFallback::All);
    CHECK(stopped.face.IsNull() && stopped.error == ErrorCode::OutOfMemory);
    scene.backend->defs[2].error = ErrorCode::None;
    CHECK(scene.IsFace(retried->Select('A', "Regular", text::FontFallback::All).face, 2));
}

// 연 뒤에 읽기 오류로 face를 잃으면 셰이핑·줄 metric이 그 자리에서 다른 face로 다시 하고, 칸은 열기
// 실패처럼 기억한다(FT3b). 이미 돌려준 face 객체는 다음 정리까지 남는다.
TEST(TextLayout_LostFacesAreReplacedWhileShaping) {
    Scene scene;
    REQUIRE(scene.faces);
    scene.backend->defs[0] = {"Regular", "A"};
    scene.backend->defs[1] = {"Regular", "ABC"};
    const text::CompositeTypefaceEntry base[] = {scene.Entry("Regular", 0)};
    const text::CompositeTypefaceEntry fallback[] = {scene.Entry("Regular", 1)};
    auto font = scene.Resolve({.defaultTypeface = base, .fallbackTypeface = fallback});
    REQUIRE(font);
    Array<text::ShapedGlyph> glyphs(scene.allocator);
    REQUIRE(text::ShapeText(scene.faces->Backend(), *font, "AB", {}, glyphs));
    REQUIRE(glyphs.Size() == 2);
    const text::FontFaceId lost = glyphs[0].face;
    CHECK(scene.IsFace(lost, 0) && scene.IsFace(glyphs[1].face, 1));
    CHECK(scene.faces->CollectLostFaces() == 0 && scene.faces->LostFaceCount() == 0);
    auto before = font->LineMetrics("Regular", 12.0f, 1.0f);
    CHECK(before && before.Value().lineHeight == 1.0f);

    // 다시 시도할 수 있는 읽기 오류는 그 셰이핑만 실패한다. face는 그대로다.
    scene.backend->defs[0].readError = ErrorCode::Cancelled;
    CHECK(text::ShapeText(scene.faces->Backend(), *font, "AB", {}, glyphs).Error() ==
          ErrorCode::Cancelled);
    CHECK(font->LineMetrics("Regular", 12.0f, 1.0f).Error() == ErrorCode::Cancelled);
    CHECK(scene.faces->LostFaceCount() == 0);

    // 첫 글자의 face를 셰이핑 도중에 잃는다. 결과는 처음부터 다시 한 것이라 글리프가 겹치지 않는다.
    scene.backend->defs[0].readError = ErrorCode::IoError;
    REQUIRE(text::ShapeText(scene.faces->Backend(), *font, "AB", {}, glyphs));
    REQUIRE(glyphs.Size() == 2);
    CHECK(scene.IsFace(glyphs[0].face, 1) && scene.IsFace(glyphs[1].face, 1));
    CHECK(scene.faces->LostFaceCount() == 1 && scene.faces->CollectLostFaces() == 0);
    CHECK(scene.faces->Open(lost).Error() == ErrorCode::IoError);
    CHECK(scene.faces->OpenFaceCount() == 1 && scene.backend->opens[0] == 1);
    auto after = font->LineMetrics("Regular", 12.0f, 1.0f);
    CHECK(after && after.Value().lineHeight == 3.0f);

    // 정리해도 실패는 남고 다시 열지 않는다.
    scene.faces->ReleaseUnused(false);
    CHECK(scene.faces->Contains(lost) && scene.faces->Open(lost).Error() == ErrorCode::IoError);
    CHECK(scene.backend->opens[0] == 1 && scene.faces->LostFaceCount() == 1);

    // 남은 face까지 잃으면 되풀이가 끝나고, 마지막으로 본 face(기본 typeface)의 오류로 실패한다.
    scene.backend->defs[1].readError = ErrorCode::CorruptData;
    CHECK(text::ShapeText(scene.faces->Backend(), *font, "AB", {}, glyphs).Error() ==
          ErrorCode::IoError);
    CHECK(scene.faces->LostFaceCount() == 2);
}

// 글리프 번호를 찾다가 face를 잃으면 뒤의 Open이 손실을 먼저 거둔다. 그래도 다시 고른다.
TEST(TextLayout_FacesLostWhileSelectingAreReplaced) {
    Scene scene;
    REQUIRE(scene.faces);
    scene.backend->defs[0] = {"Regular", "A"};
    scene.backend->defs[0].lostAtCodePoint = 'B';
    scene.backend->defs[1] = {"Regular", "AB"};
    const text::CompositeTypefaceEntry base[] = {scene.Entry("Regular", 0)};
    const text::CompositeTypefaceEntry fallback[] = {scene.Entry("Regular", 1)};
    auto font = scene.Resolve({.defaultTypeface = base, .fallbackTypeface = fallback});
    REQUIRE(font);
    Array<text::ShapedGlyph> glyphs(scene.allocator);
    REQUIRE(text::ShapeText(scene.faces->Backend(), *font, "AB", {}, glyphs));
    REQUIRE(glyphs.Size() == 2);
    CHECK(scene.IsFace(glyphs[0].face, 1) && scene.IsFace(glyphs[1].face, 1));
    CHECK(scene.faces->LostFaceCount() == 1);
}

// 문단은 줄 metric까지 다시 계산한다. 앞에서 읽은 잃은 face의 metric이 남지 않는다.
TEST(TextLayout_ParagraphsRestartAfterLosingAFace) {
    Scene scene;
    REQUIRE(scene.faces);
    scene.backend->defs[0] = {"Regular", "A"};
    scene.backend->defs[0].lostAtCodePoint = 'B';
    scene.backend->defs[1] = {"Regular", "ABC"};
    const text::CompositeTypefaceEntry base[] = {scene.Entry("Regular", 0)};
    const text::CompositeTypefaceEntry fallback[] = {scene.Entry("Regular", 1)};
    auto font = scene.Resolve({.defaultTypeface = base, .fallbackTypeface = fallback});
    REQUIRE(font);
    const text::ParagraphRun runs[] = {{.byteEnd = 1, .typeface = "Regular", .size = 10},
                                       {.byteEnd = 2, .typeface = "Regular", .size = 10}};
    text::ShapedParagraph shaped(scene.allocator);
    REQUIRE(text::ShapeParagraphRuns(scene.faces->Backend(), *font, "AB", runs,
                                     {.defaultTypeface = "Regular", .defaultSize = 10}, shaped));
    CHECK(shaped.paragraph.lineHeight == 3.0f);
    REQUIRE(shaped.runMetrics.Size() == 2 && shaped.glyphs.Size() == 2);
    CHECK(shaped.runMetrics[0].lineHeight == 3.0f && shaped.runMetrics[1].lineHeight == 3.0f);
    CHECK(scene.IsFace(shaped.glyphs[0].glyph.face, 1));
    CHECK(scene.IsFace(shaped.glyphs[1].glyph.face, 1));
    CHECK(shaped.clusters.Size() == 2 && scene.faces->LostFaceCount() == 1);
}

// 줄 metric을 읽다가 face를 잃어도 다음 face의 값을 준다.
TEST(TextLayout_LineMetricsSkipLostFaces) {
    Scene scene;
    REQUIRE(scene.faces);
    scene.backend->defs[0] = {"Regular", "A", ErrorCode::None, ErrorCode::IoError};
    scene.backend->defs[1] = {"Regular", "ABC"};
    const text::CompositeTypefaceEntry base[] = {scene.Entry("Regular", 0)};
    const text::CompositeTypefaceEntry fallback[] = {scene.Entry("Regular", 1)};
    auto font = scene.Resolve({.defaultTypeface = base, .fallbackTypeface = fallback});
    REQUIRE(font);
    auto metrics = font->LineMetrics("Regular", 12.0f, 1.0f);
    CHECK(metrics && metrics.Value().lineHeight == 3.0f);
    CHECK(scene.faces->LostFaceCount() == 1);
}

// 글리프 cache는 원본을 읽지 못해 만들지 못한 글리프를 기억하지 않는다(비트맵·거리장 윤곽 모두).
TEST(TextLayout_GlyphCacheForgetsReadFailures) {
    Scene scene;
    REQUIRE(scene.faces);
    auto face = scene.faces->Acquire(scene.Desc(0));
    auto glyphs = text::GlyphCache::TryCreate(scene.allocator, *scene.faces, {});
    REQUIRE(face && glyphs);
    const text::GlyphKey bitmap{.face = face.Value(), .glyphIndex = 7, .size = 12.0f};
    text::GlyphKey field = bitmap;
    field.mode = text::FontRasterMode::Msdf;
    field.distanceFieldPpem = 32;
    scene.backend->defs[0].readError = ErrorCode::Cancelled;
    CHECK(glyphs.Value()->FindOrAdd(bitmap).Error() == ErrorCode::Cancelled);
    CHECK(glyphs.Value()->FindOrAdd(field).Error() == ErrorCode::Cancelled);
    CHECK(glyphs.Value()->Stats().glyphs == 0);

    // face를 잃은 호출도 기억하지 않는다. 칸이 기억한 뒤에는 열지 못한 face와 같다(그리지 않는다).
    scene.backend->defs[0].readError = ErrorCode::IoError;
    CHECK(glyphs.Value()->FindOrAdd(field).Error() == ErrorCode::IoError);
    CHECK(glyphs.Value()->Stats().glyphs == 0);
    auto drawn = glyphs.Value()->FindOrAdd(bitmap);
    CHECK(drawn && !drawn.Value().valid && scene.faces->LostFaceCount() == 1);
    scene.faces->Release(face.Value());
}

// 만든 스레드 밖에서는 칸을 얻거나 열 수 없다. 잘못된 기술은 거절한다.
TEST(TextLayout_FontFaceCacheRejectsOtherThreadsAndBadDescs) {
    Scene scene;
    REQUIRE(scene.faces);
    CHECK(text::FontFaceCache::TryCreate(scene.allocator, {}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(scene.faces->Acquire({}).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.faces->Open({}).Error() == ErrorCode::NotFound);
    auto face = scene.faces->Acquire(scene.Desc(0));
    REQUIRE(face);

    struct Attempt {
        text::FontFaceCache& faces;
        text::FontFaceDesc desc;
        text::FontFaceId face;
        ErrorCode acquired = ErrorCode::None;
        ErrorCode opened = ErrorCode::None;
    };
    Attempt attempt{*scene.faces, scene.Desc(1), face.Value()};
    platform::Thread thread;
    REQUIRE(thread.Start(
                [](void* context) noexcept {
                    auto& active = *static_cast<Attempt*>(context);
                    active.acquired = active.faces.Acquire(active.desc).Error();
                    active.opened = active.faces.Open(active.face).Error();
                },
                &attempt) == platform::ThreadStatus::Success);
    CHECK(thread.Join() == platform::ThreadStatus::Success);
    CHECK(attempt.acquired == ErrorCode::WrongThread && attempt.opened == ErrorCode::WrongThread);
    CHECK(scene.faces->FaceCount() == 1 && scene.backend->TotalOpens() == 0);
    scene.faces->Release(face.Value());
}

// 비동기 읽기를 켜면 읽는 동안 face를 열지 않고 다른 face로 넘어가지도 않는다. 자료가 같은 칸은
// 읽기 하나를 함께 쓴다. 끝나면 한 번만 거두고, 그 뒤의 열기는 평소와 같다.
TEST(TextLayout_AsyncFacesWaitWithoutFallingBack) {
    const uint8 bytes[] = {1, 2, 3};
    textlayouttest::FontReadGate gate(bytes);
    textlayouttest::FontReadGate slow(bytes);
    Scene scene;
    REQUIRE(scene.faces);
    scene.backend->defs[0].characters = "A";
    scene.backend->defs[1].characters = "AB";
    scene.backend->defs[2].characters = "C";
    const auto data = textlayouttest::GatedFontSource::MakeDeferred(scene.allocator, gate);
    const auto other = textlayouttest::GatedFontSource::MakeDeferred(scene.allocator, slow);
    REQUIRE(data && other);
    const text::CompositeTypefaceEntry base[] = {{.name = "Regular", .face = {.data = data}},
                                                 scene.Entry("Memory", 1)};
    const text::CompositeTypefaceEntry fallback[] = {scene.Entry("Regular", 1)};
    auto font = scene.Resolve({.defaultTypeface = base, .fallbackTypeface = fallback});
    auto shared = scene.faces->Acquire({.data = data, .subFaceIndex = 2});
    auto late = scene.faces->Acquire({.data = other, .subFaceIndex = 3});
    REQUIRE(font && shared && late);
    scene.faces->SetAsyncLoading(true, nullptr);

    for (uint32 again = 0; again < 2; ++again) {
        const text::FontSelection waiting = font->Select('B', "Regular", text::FontFallback::All);
        CHECK(waiting.face.IsNull() && waiting.error == ErrorCode::NotReady);
    }

    Array<text::ShapedGlyph> glyphs(scene.allocator);
    CHECK(text::ShapeText(scene.faces->Backend(), *font, "B", {}, glyphs).Error() ==
          ErrorCode::NotReady);
    CHECK(font->LineMetrics("Regular", 10, 1).Error() == ErrorCode::NotReady);
    CHECK(scene.faces->Open(shared.Value()).Error() == ErrorCode::NotReady);
    CHECK(scene.faces->Open(late.Value()).Error() == ErrorCode::NotReady);
    CHECK(gate.begun == 1 && slow.begun == 1 && scene.backend->TotalOpens() == 0);
    // 메모리에 든 자료는 기다리지 않는다.
    CHECK(scene.IsFace(font->Select('A', "Memory", text::FontFallback::None).face, 1));

    CHECK(scene.faces->IsLoading() && scene.faces->CollectLoadedFaces() == 0);
    gate.CompleteAll();
    // 거두기 전에는 여전히 기다리는 중이다.
    CHECK(scene.faces->IsLoading() && scene.faces->CollectLoadedFaces() == 2);
    CHECK(scene.faces->CollectLoadedFaces() == 0 && scene.faces->IsLoading());
    const text::FontSelection ready = font->Select('A', "Regular", text::FontFallback::All);
    CHECK(ready.glyphIndex == 'A' && scene.backend->opens[0] == 1);
    CHECK(scene.faces->Open(shared.Value()) && gate.begun == 1);
    REQUIRE(text::ShapeText(scene.faces->Backend(), *font, "B", {}, glyphs));

    // 실패도 거둔 뒤의 열기가 알린다. 다시 시도할 수 있으면 그다음 열기가 새로 읽는다.
    slow.CompleteAll(ErrorCode::Cancelled);
    CHECK(scene.faces->CollectLoadedFaces() == 1 && !scene.faces->IsLoading());
    CHECK(scene.faces->Open(late.Value()).Error() == ErrorCode::Cancelled);
    CHECK(scene.faces->Open(late.Value()).Error() == ErrorCode::NotReady && slow.begun == 2);

    // 끄면 다음 열기가 진행 중인 읽기를 기다린다. 가짜 backend는 자료를 읽지 않으므로 바로 연다.
    slow.CompleteAll();
    scene.faces->WaitForLoads();
    scene.faces->SetAsyncLoading(false, nullptr);
    CHECK(scene.faces->Open(late.Value()) && slow.begun == 2);
    CHECK(scene.faces->CollectLoadedFaces() == 1);
    scene.faces->Release(shared.Value());
    scene.faces->Release(late.Value());
}

// OpenAll은 비동기 읽기를 켰어도 읽기를 부탁하고 돌아오지 않는다.
TEST(TextLayout_OpenAllIgnoresAsyncLoading) {
    const uint8 bytes[] = {1, 2, 3};
    textlayouttest::FontReadGate gate(bytes);
    Scene scene;
    REQUIRE(scene.faces);
    const auto data = textlayouttest::GatedFontSource::MakeDeferred(scene.allocator, gate);
    REQUIRE(data);
    const text::CompositeTypefaceEntry base[] = {{.name = "Regular", .face = {.data = data}}};
    auto font = scene.Resolve({.defaultTypeface = base});
    REQUIRE(font);
    scene.faces->SetAsyncLoading(true, nullptr);
    // 가짜 backend는 자료를 읽지 않으므로 바로 연다.
    REQUIRE(font->OpenAll());
    CHECK(gate.begun == 0 && !scene.faces->IsLoading() && scene.faces->OpenFaceCount() == 1);
}

} // namespace font_face_cache_tests_file
