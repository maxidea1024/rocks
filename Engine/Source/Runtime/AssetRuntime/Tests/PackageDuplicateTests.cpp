#include "AssetTestSupport.h"

#include <AssetRuntime/DuplicatedTextId.h>
#include <AssetRuntime/PackageReader.h>
#include <AssetRuntime/PackageWriter.h>
#include <AssetTestFixtures/TestAssets.h>
#include <Localization/Text.h>
#include <Platform/Fatal.h>
#include <TestSupport/NFailAllocator.h>

// writer 복제 옵션 시험이다(Docs/Design/AssetSystem 7.1절 17 A2e3b — PackageWriteOptions::
// duplicateId): 헤더 id는 사본 id, DuplicateTransient·NonTryoutDuplicateTransient 필드는(struct
// 필드·원소 배열 안의 멤버도) 쓰지 않아 로드가 클래스 기본값, 자기 패키지를 가리키는 Soft 참조는
// 사본 id(자기 의존이 아니다), 다른 Soft 참조는 그대로, 에셋 문구(Localized Text)는 새 id(같은 옛
// id는 같은 새 id — Docs/Design/Localization 6.4절 "LZ5c2 구현 규칙"). 복제가 아닌 쓰기는 모두
// 그대로다. 쿠킹·지금 id와 같은 사본 id는 InvalidArgument.
using namespace rocks;
namespace package_duplicate_tests_file {

using namespace rocks::asset_test;
using asset_fixture::DuplicableAsset;

namespace {

constexpr uint64 SourceId = 0xd00;
constexpr uint64 CopyId = 0xd01;
constexpr uint64 OtherId = 0xd02;
constexpr int32 Kept = 11;
constexpr int32 Cache = 22;
constexpr int32 Instance = 33;
constexpr TextId TitleId{0xd7e1, 1};
constexpr TextId LineId{0xd7e1, 2};
constexpr uint64 TitleRevision = 3;
constexpr uint64 LineRevision = 5;

Text MakeLocalized(TextId id, uint64 revision, StringView source) noexcept {
    auto made = Text::Localized(id, revision, source);
    if (!made) {
        platform::Fatal("test text creation failed");
    }

    return Move(made.Value());
}

// 시험 데이터 Invariant Text다(원문은 데이터 값이다).
Text MakeInvariant(StringView source) noexcept {
    return Text::FromValue(source);
}

// text의 영속 형태가 기대와 같은지다.
bool HasForm(const Text& text, TextPersistentForm form, StringView source, TextId id = {},
             uint64 revision = 0) noexcept {
    TextPersistentView view;
    return text.TryGetPersistentForm(view) && view.form == form && view.source == source &&
           view.id == id && view.sourceRevision == revision;
}

TextId IdOf(const Text& text) noexcept {
    TextPersistentView view;
    return text.TryGetPersistentForm(view) ? view.id : TextId{};
}

// bytes를 env.target에 로드해 대표 에셋 값을 준다(실패하면 null).
const DuplicableAsset* LoadAsset(AssetEnv& env, const Array<uint8>& bytes, RootRef<Object>& root,
                                 ObjectHandle& handle) noexcept {
    Array<uint8> files[1] = {Copy(env.allocator, bytes.View())};
    if (!LoadAll(env, *env.target, Span<Array<uint8>>(files, 1), PackageKind::Editor, nullptr,
                 Span<RootRef<Object>>(&root, 1), Span<ObjectHandle>(&handle, 1))) {
        return nullptr;
    }

    auto representative = env.target->FindChild(env.target->OwnerAccess(), handle, "");
    return representative ? Pointer<DuplicableAsset>(*env.target, representative.Value()) : nullptr;
}

} // namespace

TEST(AssetPackage_DuplicateWrite) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ObjectRegistry& registry = *env.source;
    auto made =
        NewPackage(registry, registry.OwnerAccess(), FixedId(SourceId), PackageKind::Editor);
    REQUIRE(made);
    RootRef<Package> package = Move(made.Value());
    const ObjectHandle asset =
        Make<DuplicableAsset>(registry, GeneratedType<DuplicableAsset>::Id(), package.Handle(), "");
    DuplicableAsset* value = Pointer<DuplicableAsset>(registry, asset);
    REQUIRE(value != nullptr);
    value->kept = Kept;
    value->cache = Cache;
    value->instance = Instance;
    REQUIRE(value->self.TryAssign(FixedId(SourceId), ""));
    REQUIRE(value->other.TryAssign(FixedId(OtherId), ""));
    // struct 필드·원소 배열 안의 제외 멤버.
    value->slot.kept = Kept;
    value->slot.cache = Cache;
    const asset_fixture::DuplicableSlot element{Kept, Cache};
    REQUIRE(value->slots.TryPushBack(element) && value->slots.TryPushBack(element));
    // 에셋 문구: title·titleCopy는 같은 id(에셋 안 복사본), lines는 다른 id 하나와 Invariant.
    value->title = MakeLocalized(TitleId, TitleRevision, "Title");
    value->titleCopy = MakeLocalized(TitleId, TitleRevision, "Title");
    REQUIRE(value->lines.TryPushBack(MakeLocalized(LineId, LineRevision, "Line")));
    REQUIRE(value->lines.TryPushBack(MakeInvariant("fixed")));
    value->plain = MakeInvariant("plain");
    // 클래스 소유 문구: classTitle은 기본값 그대로, classLines는 기본 원소(클래스 id) 뒤에 에셋
    // 문구.
    REQUIRE(value->classLines.TryPushBack(MakeLocalized(TitleId, TitleRevision, "Title")));

    // 복제가 아닌 쓰기: 자기 Soft 참조는 의존이 아니고 값은 모두 그대로다.
    const Array<uint8> plainBytes =
        Write(env.allocator, registry, package.Handle(), EditorOptions());
    REQUIRE(!plainBytes.IsEmpty());
    auto plainRead =
        ReadPackage(env.allocator, plainBytes.View(), LoadOptions(PackageKind::Editor).read);
    REQUIRE(plainRead);
    CHECK(plainRead.Value().header.assetId == FixedId(SourceId));
    REQUIRE(plainRead.Value().dependencies.Size() == 1);
    CHECK(plainRead.Value().dependencies[0].asset == FixedId(OtherId) &&
          plainRead.Value().dependencies[0].kind == PackageDependencyKind::Soft);
    // 복제가 아닌 쓰기는 문구 id를 그대로 쓴다.
    {
        RootRef<Object> plainRoot;
        ObjectHandle plainHandle;
        const DuplicableAsset* kept = LoadAsset(env, plainBytes, plainRoot, plainHandle);
        REQUIRE(kept != nullptr);
        CHECK(HasForm(kept->title, TextPersistentForm::Localized, "Title", TitleId, TitleRevision));
        CHECK(HasForm(kept->titleCopy, TextPersistentForm::Localized, "Title", TitleId,
                      TitleRevision));
        REQUIRE(kept->lines.Size() == 2);
        CHECK(HasForm(kept->lines[0], TextPersistentForm::Localized, "Line", LineId, LineRevision));
        CHECK(HasForm(kept->lines[1], TextPersistentForm::Invariant, "fixed"));
        CHECK(HasForm(kept->plain, TextPersistentForm::Invariant, "plain"));
        CHECK(IdOf(kept->classTitle) == asset_fixture::DuplicableClassTitleId);
        REQUIRE(kept->classLines.Size() == 2);
        CHECK(IdOf(kept->classLines[1]) == TitleId);
    }

    // 복제 쓰기.
    PackageWriteOptions duplicate = EditorOptions();
    duplicate.duplicateId = FixedId(CopyId);
    const Array<uint8> copied = Write(env.allocator, registry, package.Handle(), duplicate);
    REQUIRE(!copied.IsEmpty());
    auto copiedRead =
        ReadPackage(env.allocator, copied.View(), LoadOptions(PackageKind::Editor).read);
    REQUIRE(copiedRead);
    CHECK(copiedRead.Value().header.assetId == FixedId(CopyId));
    REQUIRE(copiedRead.Value().dependencies.Size() == 1);
    CHECK(copiedRead.Value().dependencies[0].asset == FixedId(OtherId));
    // 원본 객체는 바뀌지 않는다(저장은 객체를 바꾸지 않는다).
    CHECK(value->cache == Cache && value->self.asset == FixedId(SourceId));

    RootRef<Object> root;
    ObjectHandle handle;
    const DuplicableAsset* loaded = LoadAsset(env, copied, root, handle);
    REQUIRE(loaded != nullptr);
    CHECK(loaded->kept == Kept && loaded->cache == 0 && loaded->instance == 0);
    CHECK(loaded->self.asset == FixedId(CopyId) && loaded->self.objectPath.View().IsEmpty());
    CHECK(loaded->other.asset == FixedId(OtherId));
    CHECK(loaded->slot.kept == Kept && loaded->slot.cache == 0);
    REQUIRE(loaded->slots.Size() == 2);
    CHECK(loaded->slots[0].kept == Kept && loaded->slots[0].cache == 0 &&
          loaded->slots[1].kept == Kept && loaded->slots[1].cache == 0);
    // 에셋 문구는 새 id를 받는다(Docs/Design/Localization 6.4절 "LZ5c2 구현 규칙"): 같은 옛 id는
    // 같은 새 id, 다른 옛 id는 다른 새 id, 원문·revision은 그대로, Invariant는 그대로다.
    const TextId newTitle = IdOf(loaded->title);
    CHECK(newTitle != TextId{} && newTitle != TitleId && newTitle != LineId);
    CHECK(HasForm(loaded->title, TextPersistentForm::Localized, "Title", newTitle, TitleRevision));
    CHECK(HasForm(loaded->titleCopy, TextPersistentForm::Localized, "Title", newTitle,
                  TitleRevision));
    REQUIRE(loaded->lines.Size() == 2);
    const TextId newLine = IdOf(loaded->lines[0]);
    CHECK(newLine != TextId{} && newLine != LineId && newLine != TitleId && newLine != newTitle);
    CHECK(HasForm(loaded->lines[0], TextPersistentForm::Localized, "Line", newLine, LineRevision));
    CHECK(HasForm(loaded->lines[1], TextPersistentForm::Invariant, "fixed"));
    CHECK(HasForm(loaded->plain, TextPersistentForm::Invariant, "plain"));
    // 클래스 소유 문구(기준 레코드의 같은 자리가 같은 id)는 그대로다: 기본값과 같은 classTitle은
    // 생략되어 클래스 기본값을 따르고, 바뀐 배열의 기본 원소도 클래스 id, 더한 원소는 title과 같은
    // 새 id다.
    CHECK(HasForm(loaded->classTitle, TextPersistentForm::Localized, "Class title",
                  asset_fixture::DuplicableClassTitleId, asset_fixture::DuplicableClassRevision));
    REQUIRE(loaded->classLines.Size() == 2);
    CHECK(HasForm(loaded->classLines[0], TextPersistentForm::Localized, "Class line",
                  asset_fixture::DuplicableClassLineId, asset_fixture::DuplicableClassRevision));
    CHECK(HasForm(loaded->classLines[1], TextPersistentForm::Localized, "Title", newTitle,
                  TitleRevision));
    // 새 id는 사본 id에서 파생한 결정적 값이다(LevelPackage 4.2절 LZ5c2a2 — 값 그래프 본문의
    // 복제 hook과 묶음 기록 hook이 같은 값을 쓴다). 파생 도메인은 바꾸지 않는다(같은 원본·같은 사본
    // id의 복제 결과가 달라진다).
    CHECK(DuplicatedTextDomain == StringView("Rocks.Asset.DuplicatedText.v1"));
    CHECK(newTitle == DeriveDuplicatedTextId(FixedId(CopyId), TitleId));
    CHECK(newLine == DeriveDuplicatedTextId(FixedId(CopyId), LineId));
    CHECK(DeriveDuplicatedTextId(FixedId(OtherId), TitleId) != newTitle);
    // 같은 사본 id로 다시 쓰면 같은 byte다.
    const Array<uint8> copiedAgain = Write(env.allocator, registry, package.Handle(), duplicate);
    REQUIRE(copiedAgain.Size() == copied.Size());
    bool sameBytes = true;
    for (usize index = 0; index < copied.Size(); ++index) {
        sameBytes = sameBytes && copied[index] == copiedAgain[index];
    }

    CHECK(sameBytes);
    // 원본 객체의 문구 id는 바뀌지 않는다.
    CHECK(IdOf(value->title) == TitleId && IdOf(value->lines[0]) == LineId);

    // 할당 실패(쓰기의 모든 할당 지점)는 OutOfMemory로 쓰기 실패다.
    {
        test::NFailAllocator failing(env.allocator);
        uint32 writeFailures = 0;
        for (uint64 attempt = 1;; ++attempt) {
            failing.FailOnAttempt(attempt);
            MemoryPackageSink attemptSink(env.allocator);
            AssetDiagnostic attemptFailure;
            auto result = WritePackage(failing, registry, registry.OwnerAccess(), package.Handle(),
                                       duplicate, attemptSink, &attemptFailure);
            if (failing.Attempts() < attempt) {
                REQUIRE(result);
                break;
            }

            CHECK(!result && result.Error() == ErrorCode::OutOfMemory);
            ++writeFailures;
        }

        CHECK(writeFailures > 0u);
    }

    // 거부: 지금 id와 같은 사본 id, 쿠킹 패키지의 복제.
    AssetDiagnostic failure;
    MemoryPackageSink sink(env.allocator);
    PackageWriteOptions same = EditorOptions();
    same.duplicateId = FixedId(SourceId);
    CHECK(WritePackage(env.allocator, registry, registry.OwnerAccess(), package.Handle(), same,
                       sink, &failure)
              .Error() == ErrorCode::InvalidArgument);
    PackageWriteOptions cooked = CookedOptions();
    cooked.duplicateId = FixedId(CopyId);
    MemoryPackageSink cookedSink(env.allocator);
    CHECK(WritePackage(env.allocator, registry, registry.OwnerAccess(), package.Handle(), cooked,
                       cookedSink, &failure)
              .Error() == ErrorCode::InvalidArgument);
}

// 고른 id 판정(Docs/Design/Localization 7.3절 "LZ5c3e2b1 구현 규칙"): 빈 목록은 모든 id(복제와
// 같은 값), 든 id만 파생 값, 안 든 id는 그대로다. 목록 꼴은 GuidLess 엄격 오름차순·null 없음이다.
TEST(AssetPackage_ChosenTextIdFilter) {
    const AssetId owner = FixedId(SourceId);
    const Guid derivedTitle = DeriveDuplicatedTextId(owner, TitleId);
    CHECK(DeriveChosenTextId(owner, Span<const Guid>(), TitleId) == derivedTitle);
    const Guid chosen[] = {TitleId};
    CHECK(DeriveChosenTextId(owner, Span<const Guid>(chosen), TitleId) == derivedTitle);
    CHECK(DeriveChosenTextId(owner, Span<const Guid>(chosen), LineId) == LineId);
    const Guid both[] = {TitleId, LineId};
    CHECK(DeriveChosenTextId(owner, Span<const Guid>(both), LineId) ==
          DeriveDuplicatedTextId(owner, LineId));

    CHECK(IsChosenTextIdList(Span<const Guid>()));
    CHECK(IsChosenTextIdList(Span<const Guid>(both)));
    const Guid unsorted[] = {LineId, TitleId};
    CHECK(!IsChosenTextIdList(Span<const Guid>(unsorted)));
    const Guid repeated[] = {TitleId, TitleId};
    CHECK(!IsChosenTextIdList(Span<const Guid>(repeated)));
    const Guid withNull[] = {Guid{}, TitleId};
    CHECK(!IsChosenTextIdList(Span<const Guid>(withNull)));
}

// 제자리 재발급 쓰기(PackageWriteOptions::reissueTextIds — LZ5c3e2b1): 목록의 id만 자기 id에서
// 파생한 값이고(같은 옛 id의 모든 자리 — 에셋 안 복사본·배열 원소), 다른 문구·클래스 소유 문구·
// AssetId·DuplicateTransient 필드는 그대로다. 복제와 함께·쿠킹·목록 꼴이 아니면 InvalidArgument.
TEST(AssetPackage_ReissueChosenTextIds) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ObjectRegistry& registry = *env.source;
    auto made =
        NewPackage(registry, registry.OwnerAccess(), FixedId(SourceId), PackageKind::Editor);
    REQUIRE(made);
    RootRef<Package> package = Move(made.Value());
    const ObjectHandle asset =
        Make<DuplicableAsset>(registry, GeneratedType<DuplicableAsset>::Id(), package.Handle(), "");
    DuplicableAsset* value = Pointer<DuplicableAsset>(registry, asset);
    REQUIRE(value != nullptr);
    value->cache = Cache;
    value->instance = Instance;
    value->title = MakeLocalized(TitleId, TitleRevision, "Title");
    value->titleCopy = MakeLocalized(TitleId, TitleRevision, "Title");
    REQUIRE(value->lines.TryPushBack(MakeLocalized(LineId, LineRevision, "Line")));
    REQUIRE(value->classLines.TryPushBack(MakeLocalized(TitleId, TitleRevision, "Title")));

    const Guid chosen[] = {TitleId};
    PackageWriteOptions reissue = EditorOptions();
    reissue.reissueTextIds = Span<const Guid>(chosen);
    const Array<uint8> bytes = Write(env.allocator, registry, package.Handle(), reissue);
    REQUIRE(!bytes.IsEmpty());
    auto read = ReadPackage(env.allocator, bytes.View(), LoadOptions(PackageKind::Editor).read);
    REQUIRE(read);
    CHECK(read.Value().header.assetId == FixedId(SourceId));

    RootRef<Object> root;
    ObjectHandle handle;
    const DuplicableAsset* loaded = LoadAsset(env, bytes, root, handle);
    REQUIRE(loaded != nullptr);
    const TextId fresh = DeriveDuplicatedTextId(FixedId(SourceId), TitleId);
    CHECK(HasForm(loaded->title, TextPersistentForm::Localized, "Title", fresh, TitleRevision));
    CHECK(HasForm(loaded->titleCopy, TextPersistentForm::Localized, "Title", fresh, TitleRevision));
    REQUIRE(loaded->lines.Size() == 1);
    CHECK(HasForm(loaded->lines[0], TextPersistentForm::Localized, "Line", LineId, LineRevision));
    CHECK(IdOf(loaded->classTitle) == asset_fixture::DuplicableClassTitleId);
    REQUIRE(loaded->classLines.Size() == 2);
    CHECK(IdOf(loaded->classLines[0]) == asset_fixture::DuplicableClassLineId);
    CHECK(IdOf(loaded->classLines[1]) == fresh);
    // 복제가 아니므로 DuplicateTransient 필드는 쓴다.
    CHECK(loaded->cache == Cache && loaded->instance == Instance);
    // 원본 객체는 바뀌지 않는다.
    CHECK(IdOf(value->title) == TitleId);

    // 결과는 바꿨는지를 알린다(고른 id가 그래프에 없으면 false — 집합 연산의 NotFound 판정, 목록
    // 없는 쓰기도 false). 제자리 재발급 쓰기는 bulk 대체 테이블을 받는다(값 그래프 본문 — e2b1c).
    struct NoReissueReplacement final : PackageBulkReplacement {
        const BulkDataRef* Find(const BulkDataRef&) const noexcept override {
            return nullptr;
        }
    } replacement;
    PackageWriteOptions withReplacement = reissue;
    withReplacement.bulkReplacement = &replacement;
    MemoryPackageSink hitSink(env.allocator);
    auto hit = WritePackage(env.allocator, registry, registry.OwnerAccess(), package.Handle(),
                            withReplacement, hitSink);
    REQUIRE(hit);
    CHECK(hit.Value().reissuedTexts);
    constexpr Guid AbsentTextId{0xab5e, 1};
    const Guid absent[] = {AbsentTextId};
    PackageWriteOptions missing = EditorOptions();
    missing.reissueTextIds = Span<const Guid>(absent);
    MemoryPackageSink missSink(env.allocator);
    auto miss = WritePackage(env.allocator, registry, registry.OwnerAccess(), package.Handle(),
                             missing, missSink);
    REQUIRE(miss);
    CHECK(!miss.Value().reissuedTexts);
    MemoryPackageSink plainSink(env.allocator);
    auto plain = WritePackage(env.allocator, registry, registry.OwnerAccess(), package.Handle(),
                              EditorOptions(), plainSink);
    REQUIRE(plain);
    CHECK(!plain.Value().reissuedTexts);

    // 거부: 복제와 함께, 쿠킹, 정렬 안 됨, null.
    AssetDiagnostic failure;
    PackageWriteOptions withDuplicate = reissue;
    withDuplicate.duplicateId = FixedId(CopyId);
    MemoryPackageSink duplicateSink(env.allocator);
    CHECK(WritePackage(env.allocator, registry, registry.OwnerAccess(), package.Handle(),
                       withDuplicate, duplicateSink, &failure)
              .Error() == ErrorCode::InvalidArgument);
    PackageWriteOptions cooked = CookedOptions();
    cooked.reissueTextIds = Span<const Guid>(chosen);
    MemoryPackageSink cookedSink(env.allocator);
    CHECK(WritePackage(env.allocator, registry, registry.OwnerAccess(), package.Handle(), cooked,
                       cookedSink, &failure)
              .Error() == ErrorCode::InvalidArgument);
    const Guid unsorted[] = {LineId, TitleId};
    PackageWriteOptions badOrder = EditorOptions();
    badOrder.reissueTextIds = Span<const Guid>(unsorted);
    MemoryPackageSink orderSink(env.allocator);
    CHECK(WritePackage(env.allocator, registry, registry.OwnerAccess(), package.Handle(), badOrder,
                       orderSink, &failure)
              .Error() == ErrorCode::InvalidArgument);
    const Guid withNull[] = {Guid{}};
    PackageWriteOptions nullId = EditorOptions();
    nullId.reissueTextIds = Span<const Guid>(withNull);
    MemoryPackageSink nullSink(env.allocator);
    CHECK(WritePackage(env.allocator, registry, registry.OwnerAccess(), package.Handle(), nullId,
                       nullSink, &failure)
              .Error() == ErrorCode::InvalidArgument);
}

} // namespace package_duplicate_tests_file
