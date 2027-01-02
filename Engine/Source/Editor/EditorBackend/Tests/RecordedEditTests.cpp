#include "EditorAssetImportTestSupport.h"

#include <Base/Compiler.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/AssetEditing/RecordedEdit.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/EditObjects.h>
#include <TestSupport/Test.h>

// 객체를 통째로 기록하고 고치는 편집의 시험이다(Docs/Design/MeshEditor 11.4절 1): 기록 하나로 에셋
// 여럿을 고치고 되돌리기·다시 하기가 함께 움직인다, 고친 패키지만 dirty가 되고 문서 revision이
// 오른다, 쓰기가 실패하면 모두 되돌린다, 앞검사, 할당 실패.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace recorded_edit_tests_file {

using namespace rocks::editor_import_test;
using editor::AssetDocument;
using editor::AssetEditing;
using editor::EditDocuments;
using editor::EditorAssetSession;
using editor::EditRecorded;
using editor::RecordedWrite;

namespace {

constexpr StringView EditTitle = "Recorded";

template <class T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// 임포트한 Rock과 그 추가 출력을 연 편집이다. 둘 다 값은 3이다.
struct Fixture {
    // assetAllocator는 세션과 편집이 쓰는 할당기다(할당 실패 시험).
    Fixture(AssetEnv& env, const char* projectTag, const char* engineTag,
            Allocator& assetAllocator) noexcept
        : scene(env, projectTag, engineTag), session(assetAllocator), documents(env.allocator) {
        editor::AssetOperationReport report(env.allocator);
        ready = scene.ready && scene.PutSource("Rock.trock", "value=3\noutputs=extra\n");
        const String source = scene.SourcePath("Rock.trock");
        ready = ready && scene.scene.session.Import(source.View(), "/Game/Rock", report);
        const AssetIndexEntry* entry = ready ? scene.scene.Entry("/Game/Rock_extra") : nullptr;
        if (entry == nullptr) {
            ready = false;
            return;
        }

        ids[0] = report.id;
        ids[1] = entry->id;
        scene.scene.session.Close();
        EditorAssetSessionConfig config = scene.scene.Config(env);
        config.importers = &scene.importers;
        if (!session.Open(config)) {
            ready = false;
            return;
        }

        // 패키지 집합은 세션을 연 뒤에 생긴다.
        auto made =
            UniquePtr<AssetEditing>::TryMake(env.allocator, assetAllocator, Set(), documents);
        ready = made && made.Value()->Start() && Set().Open(ids[0]) && Set().Open(ids[1]);
        if (!ready) {
            return;
        }

        editing = Move(made.Value());
        auto opened = editing->OpenDocument(ids[0]);
        ready = opened.IsOk();
        document = ready ? opened.Value() : nullptr;
        for (usize index = 0; ready && index < 2; ++index) {
            const EditorPackageInfo* info = Set().Find(ids[index]);
            auto object = Set().Registry().FindChild(Set().Access(), info->package, "");
            ready = object.IsOk() && !object.Value().IsNull();
            objects[index] = ready ? object.Value() : ObjectHandle{};
        }
    }

    EditorPackageSet& Set() noexcept {
        return session.Packages();
    }

    TestAsset* Asset(usize index) noexcept {
        return AssetOf(Set(), Set().Find(ids[index])->package);
    }

    bool Holds(int32 value) noexcept {
        return Asset(0)->value == value && Asset(1)->value == value;
    }

    bool Dirty(usize index) noexcept {
        return Set().Find(ids[index])->dirty;
    }

    // 앞 count개의 값을 value로 고친다. failure가 있으면 다 고친 뒤 그 오류를 준다.
    Result<void> Write(usize count, int32 value, ErrorCode failure = ErrorCode::None,
                       bool* reverted = nullptr) noexcept {
        const auto write = [this, count, value, failure]() noexcept {
            for (usize index = 0; index < count; ++index) {
                Asset(index)->value = value;
            }

            ++writes;
            return failure == ErrorCode::None ? Result<void>::Success()
                                              : Result<void>::Failure(failure);
        };
        return EditRecorded(editing->History(), Set(), EditTitle,
                            Span<const ObjectHandle>(objects, count),
                            RecordedWrite::CreateLambda(write), reverted);
    }

    ImportSessionScene scene;
    EditorAssetSession session;
    EditDocuments documents;
    UniquePtr<AssetEditing> editing;
    AssetDocument* document = nullptr;
    AssetId ids[2]{};
    ObjectHandle objects[2]{};
    uint32 writes = 0;
    bool ready = false;
};

} // namespace

// 에셋 둘을 기록 하나로 고치고 함께 되돌리고 다시 한다. 문서는 그때마다 다시 읽는다.
TEST(RecordedEdit_UndoRedo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Fixture at(env, "recorded-edit", "recorded-edit-engine", env.allocator);
    REQUIRE(at.ready);
    editor::TransactionHistory& history = at.editing->History();
    uint64 revision = at.document->Revision();
    const auto moved = [&]() noexcept {
        const uint64 before = revision;
        revision = at.document->Revision();
        return revision != before;
    };
    bool reverted = false;
    REQUIRE(at.Write(2, 7, ErrorCode::None, &reverted));
    CHECK(reverted && at.writes == 1u && at.Holds(7) && at.Dirty(0) && at.Dirty(1) && moved());
    CHECK(history.UndoCount() == 1 && history.NextUndoTitle() == EditTitle && !history.IsOpen());
    REQUIRE(history.Undo());
    CHECK(at.Holds(3) && !at.Dirty(0) && !at.Dirty(1) && moved());
    REQUIRE(history.Redo());
    CHECK(at.Holds(7) && at.Dirty(0) && at.Dirty(1) && moved());

    // 준 객체만 기록한다.
    REQUIRE(history.Undo());
    REQUIRE(at.Write(1, 8));
    CHECK(at.Asset(0)->value == 8 && at.Asset(1)->value == 3 && at.Dirty(0) && !at.Dirty(1));
}

// 다 고친 뒤 실패해도 모두 되돌리고 그 오류를 준다.
TEST(RecordedEdit_FailedWriteReverts) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Fixture at(env, "recorded-edit-fail", "recorded-edit-fail-engine", env.allocator);
    REQUIRE(at.ready);
    editor::TransactionHistory& history = at.editing->History();
    REQUIRE(at.Write(1, 5));
    REQUIRE(history.Undo());
    bool reverted = false;
    CHECK(ErrorOf(at.Write(2, 9, ErrorCode::CapacityExceeded, &reverted)) ==
          ErrorCode::CapacityExceeded);
    CHECK(reverted && at.writes == 2u && at.Holds(3) && !at.Dirty(0) && !at.Dirty(1) &&
          !history.IsOpen() && history.CheckIdle() && history.UndoCount() == 0 &&
          history.RedoCount() == 1);
    REQUIRE(at.Write(2, 4));
    CHECK(at.Holds(4));
}

// 취소까지 실패하면 고친 값이 남고 reverted가 거짓이다. 닫힌 기록으로 되돌릴 수 있다.
TEST(RecordedEdit_FailedCancelKeepsWrite) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TaggedFailAllocator failing(env.allocator);
    Fixture at(env, "recorded-edit-stuck", "recorded-edit-stuck-engine", failing);
    REQUIRE(at.ready);
    editor::TransactionHistory& history = at.editing->History();
    const auto write = [&at, &failing]() noexcept {
        at.Asset(0)->value = 9;
        // 다음 할당은 첫 취소가 기억할 번호의 자리다.
        failing.FailOnAttempt(1);
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    };
    bool reverted = true;
    auto done = EditRecorded(history, at.Set(), EditTitle, Span<const ObjectHandle>(at.objects, 1),
                             RecordedWrite::CreateLambda(write), &reverted);
    const bool failed = failing.Failed();
    failing.DisableFailure();
    CHECK(ErrorOf(done) == ErrorCode::CapacityExceeded && failed && !reverted);
    CHECK(at.Asset(0)->value == 9 && !history.IsOpen() && history.CheckIdle());
    REQUIRE(history.UndoCount() == 1 && history.Undo());
    CHECK(at.Holds(3));
}

// 앞검사에서 거절하면 write를 부르지 않고, 되돌릴 것이 없으므로 reverted는 참이다.
TEST(RecordedEdit_Refusals) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Fixture at(env, "recorded-edit-refuse", "recorded-edit-refuse-engine", env.allocator);
    REQUIRE(at.ready);
    editor::TransactionHistory& history = at.editing->History();
    bool reverted = false;
    const auto refused = [&](const Result<void>& result) noexcept {
        CHECK(reverted && at.writes == 0u && at.Holds(3) && history.UndoCount() == 0);
        reverted = false;
        return ErrorOf(result);
    };
    CHECK(refused(at.Write(0, 5, ErrorCode::None, &reverted)) == ErrorCode::InvalidArgument);
    CHECK(refused(EditRecorded(history, at.Set(), EditTitle, at.objects, {}, &reverted)) ==
          ErrorCode::InvalidArgument);
    auto open = history.Begin("Outside");
    REQUIRE(open);
    CHECK(refused(at.Write(1, 5, ErrorCode::None, &reverted)) == ErrorCode::Busy);
    CHECK(history.IsOpen());
    REQUIRE(history.Cancel(open.Value()));
    // 하나라도 쓸 수 없으면 아무것도 고치지 않는다.
    REQUIRE(at.Set().MarkReadOnly(at.ids[1]));
    CHECK(refused(at.Write(2, 5, ErrorCode::None, &reverted)) == ErrorCode::PermissionDenied);
    REQUIRE(at.Write(1, 5));
}

// 몇 번째 할당이 실패해도 값이 그대로이거나 모두 바뀐다.
TEST(RecordedEdit_AllocationFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TaggedFailAllocator failing(env.allocator);
    Fixture at(env, "recorded-edit-oom", "recorded-edit-oom-engine", failing);
    REQUIRE(at.ready);
    editor::TransactionHistory& history = at.editing->History();
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        bool reverted = false;
        failing.FailOnAttempt(attempt);
        auto done = at.Write(2, 6, ErrorCode::None, &reverted);
        const bool failed = failing.Failed();
        failing.DisableFailure();
        REQUIRE(!history.IsOpen() && history.CheckIdle());
        if (done && !failed) {
            break;
        }

        if (done) {
            REQUIRE(history.Undo());
            REQUIRE(history.Reset());
        } else {
            ++failures;
            REQUIRE(done.Error() == ErrorCode::OutOfMemory && reverted && history.UndoCount() == 0);
        }

        REQUIRE(at.Holds(3) && !at.Dirty(0) && !at.Dirty(1));
    }

    CHECK(failures > 0u && at.Holds(6) && history.UndoCount() == 1);
}

// 열린 Transaction 안의 편집은 그 기록 하나에 함께 든다. 실패하면 객체만 되돌아가고 앞의 편집과
// Transaction은 남는다.
TEST(RecordedEdit_InsideTransaction) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Fixture at(env, "recorded-inside", "recorded-inside-engine", env.allocator);
    REQUIRE(at.ready);
    editor::TransactionHistory& history = at.editing->History();
    const auto edit = [&](usize index, int32 value, ErrorCode failure, bool& reverted) noexcept {
        return editor::EditInsideTransaction(
            history, at.Set(), EditTitle, Span<const ObjectHandle>(&at.objects[index], 1),
            RecordedWrite::CreateLambda([&at, index, value, failure]() noexcept {
                at.Asset(index)->value = value;
                return failure == ErrorCode::None ? Result<void>::Success()
                                                  : Result<void>::Failure(failure);
            }),
            &reverted);
    };

    bool reverted = false;
    CHECK(ErrorOf(edit(0, 9, ErrorCode::None, reverted)) == ErrorCode::NotFound);
    CHECK(reverted && at.Holds(3));

    const uint64 revision = at.document->Revision();
    auto begun = history.Begin("Outer");
    REQUIRE(begun);
    REQUIRE(edit(0, 9, ErrorCode::None, reverted));
    CHECK(ErrorOf(edit(1, 9, ErrorCode::OutOfMemory, reverted)) == ErrorCode::OutOfMemory);
    CHECK(reverted && at.Asset(0)->value == 9 && at.Asset(1)->value == 3);
    CHECK(history.OpenId() == begun.Value() && at.Dirty(0) && !at.Dirty(1));
    REQUIRE(history.End(begun.Value()));
    CHECK(history.UndoCount() == 1u && history.NextUndoTitle() == "Outer" &&
          at.document->Revision() > revision);

    REQUIRE(history.Undo());
    CHECK(at.Holds(3) && !at.Dirty(0));
    REQUIRE(history.Redo());
    CHECK(at.Asset(0)->value == 9 && at.Asset(1)->value == 3);
}

} // namespace recorded_edit_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
