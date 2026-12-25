#include "SparseVolumeImportTestSupport.h"

#include <AssetDatabase/AssetReimportObserver.h>
#include <Base/InitializerList.h>
#include <Progress/ProgressBinding.h>
#include <Progress/ProgressHub.h>
#include <TestSupport/NFailAllocator.h>

// 번호 붙은 VDB 파일들의 임포트 시험이다(Docs/Design/Renderer 48.11절 6·9 SVT5c): 프레임 순서와
// 범위, 빈 프레임, 서로 맞지 않는 프레임, 임포터 고르기, 재임포트, 취소, 할당 실패.
using namespace rocks;
namespace sparse_volume_sequence_import_tests_file {

using namespace rocks::sparse_volume_import_test;
using graphics::PixelFormat;

namespace {

// at에 value 하나만 있는 heat 파일을 둔다(16비트 float라 정수 값이 그대로 남는다).
bool PutHeat(ImportScene& scene, StringView name, const IntVec3& at, float value,
             float background = 0.0f) noexcept {
    TestGrid grid(scene.allocator, "heat");
    grid.background[0] = background;
    grid.Voxel(at, value);
    const TestGrid* grids[] = {&grid};
    return scene.PutGrids(name, grids);
}

// 프레임 셋(값 1·2·3, x 0·10·20)인 시퀀스다.
bool PutThree(ImportScene& scene) noexcept {
    return PutHeat(scene, "f_1.vdb", IntVec3(0, 0, 0), 1.0f) &&
           PutHeat(scene, "f_2.vdb", IntVec3(10, 0, 0), 2.0f) &&
           PutHeat(scene, "f_3.vdb", IntVec3(20, 0, 0), 3.0f);
}

// 원본 frame의 AABB와, 그 최소 voxel의 A.x 값이다.
bool FrameIs(ImportScene& scene, const SparseVolumeTexture& texture, usize frame,
             const IntVec3& minimum, const IntVec3& maximum, float value) noexcept {
    SparseVolumeTextureSource source(scene.allocator);
    return scene.Decode(texture, frame, source) && texture.sourceFrames[frame].aabbMin == minimum &&
           texture.sourceFrames[frame].aabbMax == maximum && Sample(source, minimum, 0) == value;
}

usize FrameCount(ImportScene& scene) noexcept {
    const SparseVolumeTexture* texture = scene.Open();
    const usize count = texture != nullptr ? texture->sourceFrames.Size() : 0;
    scene.Close();
    return count;
}

bool SameBytes(const Array<uint8>& a, const Array<uint8>& b) noexcept {
    if (a.Size() != b.Size()) {
        return false;
    }

    for (usize index = 0; index < a.Size(); ++index) {
        if (a[index] != b[index]) {
            return false;
        }
    }

    return true;
}

// 크기가 fileBytes인 할당(원본을 읽는 버퍼)을 세다가 cancelAt번째에 작업을 취소한다.
class CancelAtRead final : public Allocator {
public:
    CancelAtRead(Allocator& inner, usize fileBytes) noexcept
        : inner_(inner), fileBytes_(fileBytes) {
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag = 0) noexcept override {
        if (bytes == fileBytes_ && ++reads == cancelAt) {
            CHECK(ProgressHub::Get().RequestCancel(task));
        }

        return inner_.Allocate(bytes, alignment, tag);
    }

    Result<void> Deallocate(void* address) noexcept override {
        return inner_.Deallocate(address);
    }

    usize reads = 0;
    usize cancelAt = 0;
    ProgressTaskId task;

private:
    Allocator& inner_;
    usize fileBytes_;
};

class IgnoreWrites final : public AssetReimportObserver {
public:
    Result<void> OnBeforeWrite(AssetId, ObjectHandle) noexcept override {
        ++writes;
        return Result<void>::Success();
    }

    usize writes = 0;
};

} // namespace

// 고른 파일이 어디에 있든 프레임은 번호 순서이고, 모든 프레임이 볼륨 하나를 같이 쓴다. 에셋의
// 크기는 모든 프레임을 덮고 변환은 볼륨 최소를 되돌린다.
TEST(SparseVolumeSequence_Frames) {
    ImportScene scene("svt-seq");
    REQUIRE(scene.ready);
    REQUIRE(PutHeat(scene, "f_9.vdb", IntVec3(-7, 4, 40), 9.0f) &&
            PutHeat(scene, "f_10.vdb", IntVec3(30, -2, 41), 10.0f) &&
            PutHeat(scene, "f_11.vdb", IntVec3(0, 0, 60), 11.0f) &&
            PutHeat(scene, "f_13.vdb", IntVec3(5000, 0, 0), 13.0f));
    REQUIRE(scene.Import("/Game/F", "f_10.vdb"));
    const SparseVolumeTexture* texture = scene.Open();
    REQUIRE(texture != nullptr && scene.OpenedAs<AnimatedSparseVolumeTexture>() != nullptr);
    REQUIRE(texture->sourceFrames.Size() == 3);
    const IntVec3 minimum(-7, -2, 40);
    CHECK(FrameIs(scene, *texture, 0, IntVec3(0, 6, 0), IntVec3(1, 7, 1), 9.0f) &&
          FrameIs(scene, *texture, 1, IntVec3(37, 0, 1), IntVec3(38, 1, 2), 10.0f) &&
          FrameIs(scene, *texture, 2, IntVec3(7, 2, 20), IntVec3(8, 3, 21), 11.0f));
    CHECK(texture->volumeResolution == IntVec3(38, 7, 21) &&
          texture->mipCount == SparseVolumeTextureMipCount(IntVec3(), IntVec3(38, 7, 21)));
    CHECK(FormatOf(texture->formatA) == PixelFormat::R16Float && texture->formatB == 0);
    for (const SparseVolumeTextureSourceFrame& frame : texture->sourceFrames) {
        const Vec3d origin = frame.transform.TransformPoint(Vec3d());
        CHECK(origin.x == minimum.x && origin.y == minimum.y && origin.z == minimum.z);
    }
}

// active voxel이 없는 프레임과 grid가 없는 프레임은 [0, 1)³의 빈 프레임이고, 볼륨 크기를 바꾸지
// 않는다. grid가 없는 프레임은 처음 나온 grid의 변환을 쓴다.
TEST(SparseVolumeSequence_EmptyFrames) {
    ImportScene scene("svt-seq-empty");
    REQUIRE(scene.ready);
    TestGrid none(scene.allocator, "heat");
    none.background[0] = 0.5f;
    none.transform = Mat4d::Scale(Vec3d(3.0, 3.0, 3.0));
    TestGrid some(scene.allocator, "heat");
    some.background[0] = 0.5f;
    some.transform = Mat4d::Scale(Vec3d(2.0, 2.0, 2.0));
    some.Voxel(IntVec3(100, 100, 100), 4.0f).Voxel(IntVec3(103, 100, 100), 5.0f);
    const TestGrid* empties[] = {&none};
    const TestGrid* filled[] = {&some};
    REQUIRE(scene.PutGrids("f_0.vdb", {}) && scene.PutGrids("f_1.vdb", empties) &&
            scene.PutGrids("f_2.vdb", filled) && scene.PutGrids("f_3.vdb", {}));
    REQUIRE(scene.Import("/Game/F", "f_0.vdb"));
    const SparseVolumeTexture* texture = scene.Open();
    REQUIRE(texture != nullptr && texture->sourceFrames.Size() == 4);
    CHECK(texture->volumeResolution == IntVec3(4, 1, 1) && texture->fallbackA.x == 0.5f);
    const IntVec3 one(1, 1, 1);
    CHECK(FrameIs(scene, *texture, 0, IntVec3(), one, 0.5f) &&
          FrameIs(scene, *texture, 1, IntVec3(), one, 0.5f) &&
          FrameIs(scene, *texture, 2, IntVec3(), IntVec3(4, 1, 1), 4.0f) &&
          FrameIs(scene, *texture, 3, IntVec3(), one, 0.5f));
    // 앞의 grid 없는 프레임은 아직 변환을 모르므로 뒤에 나온 첫 grid의 변환을 쓴다.
    const double scales[] = {3.0, 3.0, 2.0, 3.0};
    for (usize frame = 0; frame < 4; ++frame) {
        const Vec3d origin = texture->sourceFrames[frame].transform.TransformPoint(Vec3d());
        CHECK(origin.x == 100.0 * scales[frame] && origin.y == origin.x && origin.z == origin.x);
    }

    scene.Close();
    const usize packages = scene.PackageCount();
    REQUIRE(scene.PutGrids("f_2.vdb", empties));
    CHECK(scene.Failed(scene.Import("/Game/G", "f_0.vdb"), AssetDiagnosticCode::InvalidSource,
                       ErrorCode::InvalidArgument));
    CHECK(scene.PackageCount() == packages);
}

// 쓰는 소스가 없거나 배경값이 다르거나 손상된 프레임은 그 번호로 실패한다. 쓰지 않는 grid는
// 프레임마다 달라도 된다.
TEST(SparseVolumeSequence_MismatchedFrames) {
    ImportScene scene("svt-seq-bad");
    REQUIRE(scene.ready && PutThree(scene));
    TestGrid other(scene.allocator, "fuel");
    other.Voxel(IntVec3(0, 0, 0), 1.0f);
    const TestGrid* others[] = {&other};
    REQUIRE(scene.PutGrids("f_3.vdb", others));
    CHECK(scene.Failed(scene.Import("/Game/F", "f_1.vdb"), AssetDiagnosticCode::InvalidSource,
                       ErrorCode::InvalidArgument, 2));
    REQUIRE(PutHeat(scene, "f_3.vdb", IntVec3(20, 0, 0), 3.0f, 0.5f));
    CHECK(scene.Failed(scene.Import("/Game/F", "f_1.vdb"), AssetDiagnosticCode::InvalidSource,
                       ErrorCode::InvalidArgument, 2));
    const uint8 garbage[] = {1, 2, 3};
    REQUIRE(scene.Put("f_3.vdb", garbage));
    CHECK(scene.Failed(scene.Import("/Game/F", "f_1.vdb"), AssetDiagnosticCode::InvalidSource,
                       ErrorCode::CorruptData, 2));
    // 진단은 문맥의 원본 번호다: 고른 파일이 0이고 나머지는 번호 순서다.
    CHECK(scene.Failed(scene.Import("/Game/F", "f_2.vdb"), AssetDiagnosticCode::InvalidSource,
                       ErrorCode::CorruptData, 2));
    REQUIRE(PutHeat(scene, "f_3.vdb", IntVec3(20, 0, 0), 3.0f) && scene.Put("f_1.vdb", garbage));
    CHECK(scene.Failed(scene.Import("/Game/F", "f_2.vdb"), AssetDiagnosticCode::InvalidSource,
                       ErrorCode::CorruptData, 1));
    REQUIRE(PutThree(scene) && scene.Put("f_2.vdb", garbage));
    CHECK(scene.Failed(scene.Import("/Game/F", "f_2.vdb"), AssetDiagnosticCode::InvalidSource,
                       ErrorCode::CorruptData));
    REQUIRE(PutThree(scene));
    CHECK(scene.PackageCount() == 0);

    TestGrid heat(scene.allocator, "heat");
    heat.Voxel(IntVec3(20, 0, 0), 3.0f);
    const TestGrid* more[] = {&other, &heat};
    REQUIRE(scene.PutGrids("f_3.vdb", more) && scene.Import("/Game/F", "f_1.vdb"));
    const SparseVolumeTexture* texture = scene.Open();
    REQUIRE(texture != nullptr && texture->sourceFrames.Size() == 3);
    CHECK(FrameIs(scene, *texture, 2, IntVec3(20, 0, 0), IntVec3(21, 1, 1), 3.0f));
}

// 프레임을 합친 볼륨이 상한을 넘으면 넘게 만든 프레임으로 실패한다.
TEST(SparseVolumeSequence_UnionTooLarge) {
    ImportScene scene("svt-seq-large");
    REQUIRE(scene.ready && PutThree(scene) &&
            PutHeat(scene, "f_2.vdb", IntVec3(0, 40000, 0), 2.0f));
    CHECK(scene.Failed(scene.Import("/Game/F", "f_1.vdb"), AssetDiagnosticCode::InvalidSource,
                       ErrorCode::CapacityExceeded, 1));
    // 최소 쪽으로 넘으면 최대를 정한 프레임이 아니라 그 프레임이다.
    REQUIRE(PutHeat(scene, "f_2.vdb", IntVec3(10, 0, 0), 2.0f) &&
            PutHeat(scene, "f_3.vdb", IntVec3(-40000, 0, 0), 3.0f));
    CHECK(scene.Failed(scene.Import("/Game/F", "f_1.vdb"), AssetDiagnosticCode::InvalidSource,
                       ErrorCode::CapacityExceeded, 2));
}

// 같은 입력과 id로 두 번 가져오면 패키지 byte가 같다.
TEST(SparseVolumeSequence_Deterministic) {
    SystemAllocator allocator;
    Array<uint8> first(allocator);
    for (uint32 pass = 0; pass < 2; ++pass) {
        ImportScene scene("svt-seq-same");
        AssetImportIds ids;
        ids.main = asset_test::FixedId(0x515655);
        REQUIRE(scene.ready && PutThree(scene) && scene.Import("/Game/F", "f_2.vdb", {}, {}, ids));
        const Array<uint8> package = scene.Package("F");
        if (pass == 0) {
            REQUIRE(!package.IsEmpty() && first.TryAppend(package.View()));
        } else {
            CHECK(SameBytes(first, package));
        }
    }
}

// 이름으로 고르면 파일 하나를 정적으로도, 프레임 하나짜리 시퀀스로도 가져온다.
TEST(SparseVolumeSequence_ChosenImporter) {
    ImportScene scene("svt-seq-choose");
    REQUIRE(scene.ready && PutThree(scene));
    REQUIRE(scene.Import("/Game/One", "f_2.vdb", SparseVolumeImporterName));
    const SparseVolumeTexture* texture = scene.Open();
    REQUIRE(texture != nullptr && scene.OpenedAs<StaticSparseVolumeTexture>() != nullptr);
    CHECK(texture->sourceFrames.Size() == 1 &&
          FrameIs(scene, *texture, 0, IntVec3(), IntVec3(1, 1, 1), 2.0f));
    scene.Close();
    // 정적 에셋은 옆에 번호 파일이 있어도 재임포트가 정적으로 남긴다.
    REQUIRE(scene.Reimport("/Game/One"));
    CHECK(FrameCount(scene) == 1);

    REQUIRE(PutHeat(scene, "lone.vdb", IntVec3(5, 5, 5), 6.0f) &&
            scene.Import("/Game/Lone", "lone.vdb", SparseVolumeSequenceImporterName));
    texture = scene.Open();
    REQUIRE(texture != nullptr && scene.OpenedAs<AnimatedSparseVolumeTexture>() != nullptr);
    CHECK(texture->sourceFrames.Size() == 1 &&
          FrameIs(scene, *texture, 0, IntVec3(), IntVec3(1, 1, 1), 6.0f));
}

// 재임포트는 늘고 준 파일을 반영하고 설정을 남긴다. 미리보기 프레임은 마지막 프레임을 넘지 않는다.
TEST(SparseVolumeSequence_ReimportFollowsFiles) {
    ImportScene scene("svt-seq-again");
    REQUIRE(scene.ready && PutThree(scene));
    const StringView settings[] = {"previewFrameIndex=2", "addressZ=Mirror"};
    REQUIRE(scene.Import("/Game/F", "f_1.vdb", {}, settings));
    REQUIRE(PutHeat(scene, "f_4.vdb", IntVec3(30, 0, 0), 4.0f) && scene.Reimport("/Game/F"));
    const auto check = [&scene](usize frames, int32 preview, int32 width) noexcept {
        const SparseVolumeTexture* texture = scene.Open();
        const auto* animated = scene.OpenedAs<AnimatedSparseVolumeTexture>();
        REQUIRE(texture != nullptr && animated != nullptr);
        CHECK(texture->sourceFrames.Size() == frames && animated->previewFrameIndex == preview &&
              texture->volumeResolution.x == width && texture->addressZ == TextureAddress::Mirror &&
              texture->addressX == TextureAddress::Clamp);
        scene.Close();
    };
    check(4, 2, 31);
    scene.Remove("f_3.vdb");
    REQUIRE(scene.Reimport("/Game/F"));
    // f_4는 빈틈 뒤라 빠진다.
    check(2, 1, 11);
}

// 열린 채 재임포트하면 열린 객체가 바뀌고, 저장해야 디스크에 남는다.
TEST(SparseVolumeSequence_ReimportOpen) {
    ImportScene scene("svt-seq-open");
    REQUIRE(scene.ready && PutThree(scene) && scene.Import("/Game/F", "f_1.vdb"));
    const Array<uint8> before = scene.Package("F");
    const SparseVolumeTexture* texture = scene.Open();
    REQUIRE(texture != nullptr && PutHeat(scene, "f_2.vdb", IntVec3(12, 0, 0), 8.0f) &&
            PutHeat(scene, "f_4.vdb", IntVec3(40, 0, 0), 4.0f));
    IgnoreWrites observer;
    AssetReimportOpenResult result(scene.allocator);
    REQUIRE(scene.service->ReimportOpen(scene.lock, "/Game/F", {}, {}, observer, scene.diagnostics,
                                        result));
    CHECK(observer.writes == 1 && scene.Open() == texture && SameBytes(before, scene.Package("F")));
    const auto check = [&scene]() noexcept {
        const SparseVolumeTexture* opened = scene.Open();
        REQUIRE(opened != nullptr && opened->sourceFrames.Size() == 4);
        CHECK(FrameIs(scene, *opened, 1, IntVec3(12, 0, 0), IntVec3(13, 1, 1), 8.0f) &&
              FrameIs(scene, *opened, 3, IntVec3(40, 0, 0), IntVec3(41, 1, 1), 4.0f));
    };
    check();
    REQUIRE(scene.service->Packages().Save(scene.asset, scene.lock, {}));
    scene.Close();
    check();
}

// 어느 프레임을 읽는 중에 취소해도 Cancelled이고 옛 에셋이 남는다. 마지막 읽기까지 두 번씩 훑는다.
TEST(SparseVolumeSequence_Cancel) {
    ImportScene scene("svt-seq-cancel");
    REQUIRE(scene.ready && PutThree(scene) && scene.Import("/Game/F", "f_1.vdb"));
    const Array<uint8> before = scene.Package("F");
    const usize fileBytes = scene.files.Bytes("SourceArt/f_1.vdb").Size();
    CancelAtRead allocator(scene.allocator, fileBytes);
    REQUIRE(scene.Start(allocator));
    constexpr usize Passes = 2;
    constexpr usize Frames = 3;
    // 판정이 주 원본을 먼저 읽어 볼 수 있으므로 취소하지 않을 때 읽는 수를 먼저 잰다.
    REQUIRE(scene.Reimport("/Game/F"));
    const usize reads = allocator.reads;
    REQUIRE(reads >= Passes * Frames);
    const Array<uint8> again = scene.Package("F");
    for (usize at = reads - Passes * Frames + 1; at <= reads; ++at) {
        REQUIRE(ProgressHub::Get().Initialize(scene.allocator, {}));
        {
            const Text title = Text::FromValue("Importing");
            ProgressTaskDesc desc;
            desc.title = &title;
            desc.cancel = ProgressCancel::UserCancellable;
            auto begun = ProgressHub::Get().Begin(desc);
            REQUIRE(begun);
            ProgressTaskHandle task = rocks::Move(begun.Value());
            auto binding = ProgressBinding::Bind(task.Id(), ProgressBindingRole::Primary);
            REQUIRE(binding);
            allocator.reads = 0;
            allocator.cancelAt = at;
            allocator.task = task.Id();
            CHECK(scene.Failed(scene.Reimport("/Game/F"), AssetDiagnosticCode::None,
                               ErrorCode::Cancelled));
            CHECK(allocator.reads == at);
        }

        ProgressHub::Get().Shutdown();
        CHECK(SameBytes(again, scene.Package("F")));
    }

    CHECK(!before.IsEmpty());
}

// 할당이 어디서 실패해도 OutOfMemory이고 옛 에셋의 파일이 그대로다. 끝까지 가면 새 내용이다.
TEST(SparseVolumeSequence_OutOfMemory) {
    ImportScene scene("svt-seq-oom");
    REQUIRE(scene.ready && PutThree(scene));
    scene.Remove("f_3.vdb");
    REQUIRE(scene.Import("/Game/F", "f_1.vdb"));
    const Array<uint8> before = scene.Package("F");
    REQUIRE(PutHeat(scene, "f_2.vdb", IntVec3(10, 0, 0), 5.0f));
    test::NFailAllocator failing(scene.allocator);
    REQUIRE(scene.Start(failing));
    bool finished = false;
    uint32 attempt = 0;
    while (!finished && ++attempt < 4000) {
        failing.FailOnAttempt(attempt);
        auto tried = scene.Reimport("/Game/F");
        failing.DisableFailure();
        finished = static_cast<bool>(tried);
        if (!finished) {
            CHECK(tried.Error() == ErrorCode::OutOfMemory &&
                  scene.failure.code == AssetDiagnosticCode::None);
            CHECK(SameBytes(before, scene.Package("F")));
        }
    }

    REQUIRE(finished && attempt > 50);
    const SparseVolumeTexture* texture = scene.Open();
    REQUIRE(texture != nullptr);
    CHECK(FrameIs(scene, *texture, 1, IntVec3(10, 0, 0), IntVec3(11, 1, 1), 5.0f));
    scene.Close();
    scene.service.Reset();
}

} // namespace sparse_volume_sequence_import_tests_file
