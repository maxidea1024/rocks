#include "AssetImportSequenceTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Progress/ProgressBinding.h>
#include <Progress/ProgressHub.h>
#include <Progress/ProgressSnapshot.h>
#include <TestSupport/NFailAllocator.h>

// 원본을 하나씩 읽는 임포트 시험이다(Docs/Design/AssetSystem 7.1절 28 A2m 3항): 쥐는 원본 하나,
// 다시 읽기, 도중 변경, 읽지 않은 원본, 파일 상한, 기록, 진행과 취소, 할당 실패.
using namespace rocks;
namespace asset_import_on_demand_tests_file {

using namespace rocks::import_sequence_test;

namespace {

// 두 프레임(값 1·20)의 시퀀스를 둔 장면이다.
struct TwoFrames : SequenceScene {
    TwoFrames(AssetEnv& env, Sources& sources, const char* tag,
              AssetImporterInfo sequenceInfo = FrameInfo(true)) noexcept
        : SequenceScene(env, sources, tag, FrameInfo(false), sequenceInfo),
          service(env.allocator, base.layout, base.Config(env)) {
        ready = ready && service.Initialize() && Put("F_1.tframe", 1) && Put("F_2.tframe", 20);
    }

    AssetService service;
};

// 원본 at을 읽은 직후 파일을 바꾼다.
class ReplaceFile final : public FrameReadHook {
public:
    ReplaceFile(TwoFrames& scene, usize at, StringView name, int32 value) noexcept
        : scene_(scene), name_(name), at_(at), value_(value) {
    }

    void OnRead(AssetImportContext&, usize index) noexcept override {
        if (index == at_ && !done_) {
            done_ = true;
            CHECK(scene_.Put(name_, value_));
        }
    }

private:
    TwoFrames& scene_;
    StringView name_;
    usize at_;
    int32 value_;
    bool done_ = false;
};

// 원본 at을 읽은 직후 진행 작업을 취소한다.
class CancelTask final : public FrameReadHook {
public:
    CancelTask(ProgressTaskId task, usize at) noexcept : task_(task), at_(at) {
    }

    void OnRead(AssetImportContext&, usize index) noexcept override {
        if (index == at_) {
            CHECK(ProgressHub::Get().RequestCancel(task_));
        }
    }

private:
    ProgressTaskId task_;
    usize at_;
};

constexpr usize LargeSourceBytes = usize{1} << 20;

// LargeSourceBytes 이상인 할당 가운데 살아 있는 수를 센다.
class LargeBlocks final : public Allocator {
public:
    explicit LargeBlocks(Allocator& inner) noexcept : inner_(inner) {
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag = 0) noexcept override {
        auto made = inner_.Allocate(bytes, alignment, tag);
        for (void*& block : blocks_) {
            if (made && bytes >= LargeSourceBytes && block == nullptr) {
                block = made.Value();
                ++live;
                break;
            }
        }

        return made;
    }

    Result<void> Deallocate(void* address) noexcept override {
        for (void*& block : blocks_) {
            if (address != nullptr && block == address) {
                block = nullptr;
                --live;
            }
        }

        return inner_.Deallocate(address);
    }

    usize live = 0;

private:
    static constexpr usize MaxBlocks = 64;

    Allocator& inner_;
    void* blocks_[MaxBlocks] = {};
};

// 첫 원본과 둘째 원본을 읽은 직후 살아 있는 큰 할당 수를 적는다.
class CountLargeBlocks final : public FrameReadHook {
public:
    explicit CountLargeBlocks(const LargeBlocks& blocks) noexcept : blocks_(blocks) {
    }

    void OnRead(AssetImportContext&, usize index) noexcept override {
        (index == 0 ? atFirst : atSecond) = blocks_.live;
    }

    usize atFirst = 0;
    usize atSecond = 0;

private:
    const LargeBlocks& blocks_;
};

// 읽을 때마다 작업의 진행 비율을 적는다.
class RecordFraction final : public FrameReadHook {
public:
    RecordFraction(Allocator& allocator, ProgressTaskId task) noexcept
        : allocator_(allocator), task_(task) {
    }

    double Fraction() noexcept {
        ProgressSnapshot snapshot(allocator_);
        uint64 cursor = 0;
        CHECK(ProgressHub::Get().Snapshot(snapshot, cursor));
        for (const ProgressTaskView& view : snapshot.tasks) {
            if (view.id == task_) {
                return view.selfFraction;
            }
        }

        return -1.0;
    }

    void OnRead(AssetImportContext&, usize index) noexcept override {
        if (index < 2) {
            fractions[index] = Fraction();
        }
    }

    double fractions[2] = {};

private:
    Allocator& allocator_;
    ProgressTaskId task_;
};

// 이 스레드에 바인딩한 취소할 수 있는 작업이다.
struct BoundImportTask {
    explicit BoundImportTask(Allocator& allocator) noexcept {
        if (!ProgressHub::Get().Initialize(allocator, {})) {
            return;
        }

        const Text title = Text::FromValue("Importing");
        ProgressTaskDesc desc;
        desc.title = &title;
        desc.cancel = ProgressCancel::UserCancellable;
        if (auto begun = ProgressHub::Get().Begin(desc)) {
            task = rocks::Move(begun.Value());
        }
    }

    ~BoundImportTask() {
        if (task.IsValid()) {
            CHECK(task.Finish(ProgressOutcome::Succeeded));
        }

        ProgressHub::Get().Shutdown();
    }

    ProgressTaskHandle task;
};

} // namespace

// 기록의 해시와 크기는 읽을 때 정해지고, 원본을 한꺼번에 읽는 임포터의 기록과 같다.
TEST(AssetImportOnDemand_RecordMatchesWholeRead) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    AssetImporterInfo whole = FrameInfo(true);
    whole.readsSourcesOnDemand = false;
    TwoFrames onDemand(env, sources, "demand-record");
    TwoFrames together(env, sources, "demand-record-whole", whole);
    REQUIRE(onDemand.ready && together.ready);
    REQUIRE(onDemand.Import(onDemand.service, "/Game/F", "F_1.tframe"));
    REQUIRE(together.Import(together.service, "/Game/F", "F_1.tframe"));
    CHECK(onDemand.Value(onDemand.service) == 21 && together.Value(together.service) == 21);
    CHECK(together.sequence.numbers[0] == 1 && together.sequence.numbers[1] == 2);
    auto left = onDemand.Record("Content/F.rasset");
    auto right = together.Record("Content/F.rasset");
    REQUIRE(left && right && left.Value().sources.Size() == 2 && right.Value().sources.Size() == 2);
    for (usize index = 0; index < 2; ++index) {
        const ImportSource& one = left.Value().sources[index];
        const ImportSource& other = right.Value().sources[index];
        CHECK(one.hash == other.hash && one.bytes == other.bytes && one.bytes != 0 &&
              one.role.View() == other.role.View());
    }
}

// 같은 원본을 다시 읽어도 된다. 그사이 내용이 바뀌면 InvalidSource / Busy이고, 아직 읽지 않은
// 파일이 바뀐 것은 새 내용을 읽을 뿐이다. 도중에 사라진 파일은 MissingSource다.
TEST(AssetImportOnDemand_ReadsAgain) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    TwoFrames scene(env, sources, "demand-again");
    REQUIRE(scene.ready);
    scene.sequence.readTimes = 2;
    REQUIRE(scene.Import(scene.service, "/Game/F", "F_1.tframe"));
    CHECK(scene.Value(scene.service) == 21);
    const usize packages = PackageFiles(scene.base);

    {
        ReplaceFile change(scene, 1, "F_2.tframe", 21);
        scene.sequence.hook = &change;
        CHECK(scene.Failed(scene.Import(scene.service, "/Game/G", "F_1.tframe"),
                           AssetDiagnosticCode::InvalidSource, ErrorCode::Busy, 1));
        CHECK(scene.sequence.lastReadError == ErrorCode::Busy &&
              PackageFiles(scene.base) == packages);
    }

    {
        ReplaceFile change(scene, 0, "F_2.tframe", 500);
        scene.sequence.hook = &change;
        REQUIRE(scene.Import(scene.service, "/Game/H", "F_1.tframe"));
        CHECK(scene.Value(scene.service) == 501);
    }

    class RemoveFile final : public FrameReadHook {
    public:
        explicit RemoveFile(TwoFrames& scene) noexcept : scene_(scene) {
        }

        void OnRead(AssetImportContext&, usize) noexcept override {
            scene_.Remove("F_2.tframe");
        }

    private:
        TwoFrames& scene_;
    };
    RemoveFile remove(scene);
    scene.sequence.hook = &remove;
    CHECK(scene.Failed(scene.Import(scene.service, "/Game/I", "F_1.tframe"),
                       AssetDiagnosticCode::MissingSource, ErrorCode::NotFound, 1));
    CHECK(Matches(env, scene.base, scene.service.Index()));
}

// 한꺼번에 읽는 임포터가 미리 보고 하나씩 읽는 임포터에 넘기면, 미리 볼 때 읽은 byte를 임포트 동안
// 쥐지 않는다.
TEST(AssetImportOnDemand_HandedOverSourceIsReleased) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    AssetImporterInfo whole = FrameInfo(false);
    whole.readsSourcesOnDemand = false;
    SequenceScene scene(env, sources, "demand-hand", whole);
    String text(env.allocator);
    REQUIRE(text.TryAssign("value=1\n"));
    while (text.ByteCount() < LargeSourceBytes) {
        REQUIRE(text.TryAppend("################################################################"));
    }

    REQUIRE(scene.ready && scene.base.PutSource("SourceArt/Seq/F_1.tframe", text.View()) &&
            scene.Put("F_2.tframe", 20));
    LargeBlocks blocks(env.allocator);
    AssetService service(blocks, scene.base.layout, scene.base.Config(env));
    REQUIRE(service.Initialize());
    CountLargeBlocks hook(blocks);
    scene.sequence.hook = &hook;
    REQUIRE(scene.Import(service, "/Game/F", "F_1.tframe"));
    CHECK(scene.single.lastInspectBytes >= LargeSourceBytes && scene.sequence.lastSources == 2);
    CHECK(hook.atFirst == 1 && hook.atSecond == 0);
    CHECK(scene.Value(service) == 21);
}

// 읽지 않은 원본이 있으면 실패한다(기록에 쓸 해시가 없다). 파일 상한은 임포터의 것이다.
TEST(AssetImportOnDemand_Refusals) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    AssetImporterInfo limited = FrameInfo(true);
    // "value=20"이 여덟 byte다.
    limited.maxSourceBytes = 8;
    TwoFrames scene(env, sources, "demand-refuse", limited);
    REQUIRE(scene.ready);
    const usize packages = PackageFiles(scene.base);
    scene.sequence.readLimit = 1;
    CHECK(scene.Failed(scene.Import(scene.service, "/Game/F", "F_1.tframe"),
                       AssetDiagnosticCode::None, ErrorCode::InvalidArgument, 1));
    CHECK(PackageFiles(scene.base) == packages);

    scene.sequence.readLimit = MaxSize;
    REQUIRE(scene.Import(scene.service, "/Game/F", "F_1.tframe"));
    REQUIRE(scene.Put("F_2.tframe", 200));
    CHECK(scene.Failed(scene.Reimport(scene.service, "/Game/F"), AssetDiagnosticCode::InvalidSource,
                       ErrorCode::CapacityExceeded, 1));
    CHECK(scene.Value(scene.service) == 21);
    CHECK(Matches(env, scene.base, scene.service.Index()));
}

// 진행은 바인딩된 작업에 원본 수만큼 나뉘어 보인다. 취소하면 새 임포트는 아무것도 남기지 않고
// 재임포트는 옛 에셋을 둔다. 바인딩이 없으면 그냥 돈다.
TEST(AssetImportOnDemand_ProgressAndCancel) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    TwoFrames scene(env, sources, "demand-progress");
    REQUIRE(scene.ready);
    REQUIRE(scene.Import(scene.service, "/Game/F", "F_1.tframe"));
    const usize packages = PackageFiles(scene.base);
    {
        BoundImportTask bound(env.allocator);
        REQUIRE(bound.task.IsValid());
        auto binding = ProgressBinding::Bind(bound.task.Id(), ProgressBindingRole::Primary);
        REQUIRE(binding);
        RecordFraction record(env.allocator, bound.task.Id());
        scene.sequence.hook = &record;
        REQUIRE(scene.Import(scene.service, "/Game/G", "F_1.tframe"));
        CHECK(record.fractions[0] == 0.0 && record.fractions[1] == 0.5 && record.Fraction() == 1.0);
    }

    CHECK(PackageFiles(scene.base) == packages + 1);
    REQUIRE(scene.Put("F_2.tframe", 900));
    {
        BoundImportTask bound(env.allocator);
        REQUIRE(bound.task.IsValid());
        auto binding = ProgressBinding::Bind(bound.task.Id(), ProgressBindingRole::Primary);
        REQUIRE(binding);
        CancelTask cancel(bound.task.Id(), 0);
        scene.sequence.hook = &cancel;
        CHECK(scene.Failed(scene.Import(scene.service, "/Game/H", "F_1.tframe"),
                           AssetDiagnosticCode::None, ErrorCode::Cancelled));
        CHECK(PackageFiles(scene.base) == packages + 1);
        CHECK(scene.Failed(scene.Reimport(scene.service, "/Game/F"), AssetDiagnosticCode::None,
                           ErrorCode::Cancelled));
    }

    scene.sequence.hook = nullptr;
    REQUIRE(scene.Reimport(scene.service, "/Game/F"));
    CHECK(scene.Value(scene.service) == 901);
    CHECK(Matches(env, scene.base, scene.service.Index()));
}

// 프로젝트 밖의 시퀀스는 절대 경로 경고가 하나다(파일마다 알리지 않는다).
TEST(AssetImportOnDemand_OneAbsolutePathWarning) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    TwoFrames scene(env, sources, "demand-absolute");
    REQUIRE(scene.ready);
    // 프로젝트 루트를 다른 곳으로 옮겨 원본이 어느 루트 아래도 아니게 한다.
    REQUIRE(scene.base.files.AddFile("Config/AssetSources.json5",
                                     Bytes("{\"roots\": {\"Project\": \"Elsewhere\"}}")));
    REQUIRE(scene.Import(scene.service, "/Game/Far", "F_1.tframe"));
    usize absolute = 0;
    for (const EditorWarning& warning : scene.warnings) {
        absolute += warning.diagnostic.code == AssetDiagnosticCode::AbsoluteSourcePath ? 1 : 0;
    }

    CHECK(absolute == 1 && scene.sequence.lastSources == 2 && scene.Value(scene.service) == 21);
}

// 할당이 어디서 실패해도 OutOfMemory이고 새 에셋이 남지 않는다.
TEST(AssetImportOnDemand_OutOfMemory) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    TwoFrames scene(env, sources, "demand-oom");
    REQUIRE(scene.ready);
    test::NFailAllocator failing(env.allocator);
    AssetService service(failing, scene.base.layout, scene.base.Config(env));
    REQUIRE(service.Initialize());
    const usize packages = PackageFiles(scene.base);
    const String file = scene.Path("F_1.tframe");
    const AssetImportSourceInput inputs[] = {{DefaultImportSourceRole, file.View()}};
    bool finished = false;
    for (uint32 attempt = 1; attempt < 4000 && !finished; ++attempt) {
        AssetDiagnostic failure;
        failing.FailOnAttempt(attempt);
        auto tried = service.Import(scene.base.lock, "/Game/F", inputs, {}, {}, scene.diagnostics,
                                    scene.result, nullptr, &failure);
        failing.DisableFailure();
        finished = static_cast<bool>(tried);
        if (!finished) {
            CHECK(tried.Error() == ErrorCode::OutOfMemory &&
                  failure.code == AssetDiagnosticCode::None);
            CHECK(PackageFiles(scene.base) == packages);
        }
    }

    REQUIRE(finished);
    CHECK(PackageFiles(scene.base) == packages + 1);
}

} // namespace asset_import_on_demand_tests_file
