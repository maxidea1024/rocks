#include "SparseVolumeCookTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <TestSupport/NFailAllocator.h>

// SVT 쿠킹 처리기 시험이다(Docs/Design/Renderer 48.11절 9 SVT5d).
using namespace rocks;
namespace sparse_volume_texture_cook_tests_file {

using namespace rocks::sparse_volume_cook_test;

namespace {

// 쿠킹이 끝난 에디터 객체의 쿠킹 칸이 비어 있고 크기가 size 그대로인지다.
bool Untouched(const SparseVolumeTexture& texture, const IntVec3& size, int32 mipCount) noexcept {
    return texture.frames.IsEmpty() && texture.volumeResolution == size &&
           texture.mipCount == mipCount;
}

class RejectingSink final : public PackageSink {
public:
    Result<void> Append(Span<const uint8>) noexcept override {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    Result<void> WriteAt(uint64, Span<const uint8>) noexcept override {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }
};

} // namespace

// 쿠킹 패키지의 모든 프레임이 빌더를 직접 부른 결과와 같고, 원본은 들어가지 않으며, 에디터 객체는
// 그대로다. sidecar 출력이 있으면 streamable만 그리로 간다.
TEST(SparseVolumeCook_MatchesBuilder) {
    CookScene scene("svt-cook");
    REQUIRE(scene.ready && PutSmoke(scene, "s"));
    const StringView settings[] = {"addressY=Mirror", "streamingPoolSizeFactor=2.0"};
    REQUIRE(scene.Import("/Game/S", "s_1.vdb", {}, settings));
    SparseVolumeTextureCookProcessor processor;
    const SparseVolumeTexture* texture = scene.Open();
    REQUIRE(texture != nullptr && texture->sourceFrames.Size() == 3);
    const IntVec3 size = texture->volumeResolution;
    const int32 mipCount = texture->mipCount;
    CookOutput inside(scene.allocator);
    CookOutput split(scene.allocator);
    CookWith noSidecar;
    noSidecar.sidecar = false;
    REQUIRE(scene.Cook(processor, inside, noSidecar) && scene.Cook(processor, split));
    CHECK(processor.Builds() == 6 && Untouched(*texture, size, mipCount));
    CHECK(inside.warnings.IsEmpty() && inside.sidecar.Bytes().IsEmpty() &&
          !split.sidecar.Bytes().IsEmpty());

    CookedPackage insidePackage(scene);
    CookedPackage splitPackage(scene);
    const SparseVolumeTexture* cooked = insidePackage.Load(inside.sink.Bytes());
    const SparseVolumeTexture* streamed = splitPackage.Load(split.sink.Bytes());
    REQUIRE(cooked != nullptr && streamed != nullptr);
    CHECK(cooked->volumeResolution == size && cooked->mipCount == mipCount && mipCount > 1);
    CHECK(cooked->formatA == texture->formatA && cooked->formatB == texture->formatB &&
          cooked->fallbackB.x == 0.25f && cooked->addressY == TextureAddress::Mirror &&
          cooked->streamingPoolSizeFactor == 2.0f);
    CHECK(cooked->sourceFrames.IsEmpty());
    REQUIRE(cooked->frames.Size() == 3 && streamed->frames.Size() == 3);
    bool anyStreamable = false;
    for (usize index = 0; index < 3; ++index) {
        SparseVolumeTextureFrameData expected(scene.allocator);
        Array<uint8> streamable(scene.allocator);
        Array<uint8> resident(scene.allocator);
        REQUIRE(scene.BuildDirect(*texture, index, expected, streamable) &&
                EncodeSparseVolumeTextureFrame(expected, resident));
        const SparseVolumeTextureFrame& frame = cooked->frames[index];
        CHECK(SameBytes(insidePackage.Bulk(frame.resident), resident.View()));
        CHECK(frame.streamableMips.IsEmpty() == streamable.IsEmpty());
        CHECK(streamable.IsEmpty() ||
              SameBytes(insidePackage.Bulk(frame.streamableMips), streamable.View()));
        CHECK(frame.header.virtualAabbMin == expected.header.virtualAabbMin &&
              frame.header.virtualAabbMax == expected.header.virtualAabbMax &&
              frame.header.virtualResolution == expected.header.virtualResolution &&
              frame.header.pageTableAabbMin == expected.header.pageTableAabbMin &&
              frame.header.pageTableAabbMax == expected.header.pageTableAabbMax &&
              frame.header.pageTableResolution == expected.header.pageTableResolution &&
              frame.header.formatA == expected.header.formatA &&
              frame.header.formatB == expected.header.formatB &&
              frame.header.fallbackB.x == expected.header.fallbackB.x);
        CHECK(frame.transform.scale.x == 2.0 &&
              frame.transform.translation.x ==
                  texture->sourceFrames[index].transform.translation.x);
        SparseVolumeTextureFrameData decoded(scene.allocator);
        CHECK(DecodeSparseVolumeTextureFrame(frame.header, insidePackage.Bulk(frame.resident),
                                             frame.streamableMips.rawBytes, decoded));

        const SparseVolumeTextureFrame& other = streamed->frames[index];
        CHECK(SameBytes(splitPackage.Bulk(other.resident), resident.View()));
        CHECK(other.streamableMips.SameContent(frame.streamableMips) &&
              splitPackage.Bulk(other.streamableMips).IsEmpty());
        anyStreamable = anyStreamable || !streamable.IsEmpty();
    }

    CHECK(anyStreamable && cooked->frames[2].streamableMips.IsEmpty());
}

// 적중은 만들지 않고 같은 패키지를 낸다. 결과에 영향을 주는 값은 키를 바꾸고, 변환은 바꾸지 않는다.
TEST(SparseVolumeCook_NuggetHitsAndKey) {
    CookScene scene("svt-cook-hit");
    NuggetStore store(scene.allocator, "svt-cook-hit-store");
    REQUIRE(scene.ready && store.ready && PutSmoke(scene, "s") &&
            scene.Import("/Game/S", "s_1.vdb"));
    SparseVolumeTextureCookProcessor processor;
    CookOutput first(scene.allocator);
    REQUIRE(scene.Cook(processor, first, {store.cache.Get()}) && processor.Builds() == 3);

    const auto builds = [&](bool verify) noexcept {
        const uint64 before = processor.Builds();
        CookOutput again(scene.allocator);
        CHECK(scene.Cook(processor, again, {store.cache.Get(), verify}));
        CHECK(again.warnings.IsEmpty());
        CHECK(SameBytes(again.sink.Bytes(), first.sink.Bytes()) &&
              SameBytes(again.sidecar.Bytes(), first.sidecar.Bytes()));
        return processor.Builds() - before;
    };
    CHECK(builds(false) == 0);
    REQUIRE(store.Reopen());
    CHECK(builds(false) == 0);
    // 검증은 적중이 있어도 다시 만들어 대조한다.
    CHECK(builds(true) == 3);

    const auto rebuilds = [&](uint64 expected) noexcept {
        const uint64 before = processor.Builds();
        CookOutput other(scene.allocator);
        return scene.Cook(processor, other, {store.cache.Get()}) &&
               processor.Builds() - before == expected;
    };
    SparseVolumeTexture* texture = scene.Open();
    REQUIRE(texture != nullptr);
    texture->sourceFrames[0].transform.translation.x += 5.0;
    CHECK(rebuilds(0));
    for (TextureAddress* address : {&texture->addressX, &texture->addressY, &texture->addressZ}) {
        *address = TextureAddress::Wrap;
        CHECK(rebuilds(3));
        *address = TextureAddress::Mirror;
        CHECK(rebuilds(3));
        *address = TextureAddress::Clamp;
        CHECK(rebuilds(0));
    }

    texture->fallbackA.x = 0.5f;
    CHECK(rebuilds(3));
    texture->fallbackA.x = 0.0f;
    // 볼륨이 커지면(다른 프레임이 정한다) 모든 프레임의 주소 계산이 달라진다.
    texture->sourceFrames[2].aabbMax.x += 100;
    CHECK(rebuilds(3));
}

// 손상된 적중은 치우고 다시 만든다. 형식은 맞지만 다른 값인 적중은 검증 쿠킹이 잡는다.
TEST(SparseVolumeCook_NuggetDamage) {
    CookScene scene("svt-cook-bad");
    NuggetStore store(scene.allocator, "svt-cook-bad-store");
    TestGrid grid(scene.allocator);
    for (int32 index = 0; index < 40; ++index) {
        grid.Voxel(IntVec3(index, 0, 0), static_cast<float>(index + 1) / 40.0f);
    }

    const TestGrid* grids[] = {&grid};
    REQUIRE(scene.ready && store.ready && scene.PutGrids("t.vdb", grids) &&
            scene.Import("/Game/T", "t.vdb"));
    SparseVolumeTextureCookProcessor processor;
    CookOutput first(scene.allocator);
    REQUIRE(scene.Cook(processor, first, {store.cache.Get()}) && processor.Builds() == 1);
    const ContentHash key = processor.LastNuggetKey();
    const SparseVolumeTexture* texture = scene.Open();
    SparseVolumeTextureFrameData data(scene.allocator);
    Array<uint8> resident(scene.allocator);
    Array<uint8> streamable(scene.allocator);
    REQUIRE(texture != nullptr && scene.BuildDirect(*texture, 0, data, streamable) &&
            EncodeSparseVolumeTextureFrame(data, resident) && streamable.Size() > 1);

    const Span<const uint8> none;
    const Span<const uint8> cases[][2] = {
        {none, streamable.View()},
        {resident.View().Slice(0, resident.Size() - 1), streamable.View()},
        {resident.View(), streamable.View().Slice(0, streamable.Size() - 1)}};
    for (const auto& damaged : cases) {
        REQUIRE(store.Replace(key, damaged[0], damaged[1]));
        const uint64 before = processor.Builds();
        CookOutput again(scene.allocator);
        REQUIRE(scene.Cook(processor, again, {store.cache.Get()}));
        CHECK(processor.Builds() == before + 1 && again.warnings.IsEmpty() &&
              SameBytes(again.sink.Bytes(), first.sink.Bytes()));
        // 다시 만든 값이 들어갔다.
        CookOutput healed(scene.allocator);
        CHECK(scene.Cook(processor, healed, {store.cache.Get()}) &&
              processor.Builds() == before + 1);
    }

    streamable[streamable.Size() - 1] ^= 1;
    REQUIRE(store.Replace(key, resident.View(), streamable.View()));
    CookOutput mismatched(scene.allocator);
    CHECK(scene.Cook(processor, mismatched, {store.cache.Get(), true}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(mismatched.failure.code == AssetDiagnosticCode::NuggetMismatch);
}

// 캐시를 읽거나 쓰지 못하면 만들어 쓰고, 반드시 쓰라는 설정이면 실패한다.
TEST(SparseVolumeCook_NuggetFailures) {
    CookScene scene("svt-cook-required");
    REQUIRE(scene.ready && PutSmoke(scene, "s") && scene.Import("/Game/S", "s_1.vdb"));
    const platform::FileStatus denied{platform::FileCode::AccessDenied, 5};
    for (const bool required : {false, true}) {
        // 처음에는 쓰기가, 채운 뒤에는 읽기가 실패한다.
        NuggetStore store(scene.allocator, "svt-cook-required-store", required, true);
        REQUIRE(store.ready);
        SparseVolumeTextureCookProcessor processor;
        for (const bool reading : {false, true}) {
            if (reading) {
                // 쓰기가 실패해도 메모리 계층은 값을 쥔다. 디스크를 채우려고 새로 연다.
                CookOutput filled(scene.allocator);
                REQUIRE(store.Reopen() && scene.Cook(processor, filled, {store.cache.Get()}) &&
                        store.Reopen());
                store.memory->faults.readFailFrom = 0;
            } else {
                store.memory->faults.create = denied;
            }

            const uint64 before = processor.Builds();
            CookOutput out(scene.allocator);
            const Result<void> cooked = scene.Cook(processor, out, {store.cache.Get()});
            store.memory->faults.readFailFrom = asset_database_test::MemoryNoReadLimit;
            store.memory->faults.create = {};
            CHECK(static_cast<bool>(cooked) != required);
            CHECK(!required || (out.failure.error == cooked.Error() &&
                                out.failure.code == AssetDiagnosticCode::None));
            // 쓰기 실패는 첫 프레임을 만든 뒤에, 읽기 실패는 만들기 전에 안다.
            CHECK(processor.Builds() - before == (required ? (reading ? 0u : 1u) : 3u));
        }
    }
}

// 메모리 상한을 넘은 프레임은 너겟에서 다시 읽거나 다시 만들고, 결과 byte는 상한과 무관하다. 원본은
// 언제나 저장소에 남지 않는 읽기로 읽는다.
TEST(SparseVolumeCook_ResidentLimit) {
    CookScene scene("svt-cook-limit");
    REQUIRE(scene.ready && PutSmoke(scene, "s") && scene.Import("/Game/S", "s_1.vdb") &&
            scene.Open() != nullptr);
    SparseVolumeTextureCookProcessor unlimited;
    CookOutput expected(scene.allocator);
    REQUIRE(scene.Cook(unlimited, expected));
    for (const uint64 limit : {uint64{0}, uint64{2000}, uint64{12000}}) {
        for (const bool cached : {false, true}) {
            NuggetStore store(scene.allocator, "svt-cook-limit-store");
            CountingBulkSource bulk(*scene.Bulk());
            SparseVolumeTextureCookProcessor processor(limit);
            CookWith with;
            with.nuggets = cached ? store.cache.Get() : nullptr;
            with.bulk = &bulk;
            CookOutput out(scene.allocator);
            REQUIRE(store.ready && scene.Cook(processor, out, with));
            CHECK(SameBytes(out.sink.Bytes(), expected.sink.Bytes()) &&
                  SameBytes(out.sidecar.Bytes(), expected.sidecar.Bytes()));
            CHECK(bulk.kept == 0 && bulk.transient == processor.Builds());
            CHECK(cached ? processor.Builds() == 3 : processor.Builds() > 3 || limit != 0);
        }
    }

    // 상주 bulk를 모두 쥘 수 있으면 너겟이 없어도 놓은 streamable만 한 번씩 다시 만든다.
    CookedPackage package(scene);
    const SparseVolumeTexture* cooked = package.Load(expected.sink.Bytes());
    REQUIRE(cooked != nullptr && cooked->frames.Size() == 3);
    uint64 residentBytes = 0;
    uint64 streamed = 0;
    for (const SparseVolumeTextureFrame& frame : cooked->frames) {
        residentBytes += frame.resident.rawBytes;
        streamed += frame.streamableMips.IsEmpty() ? 0 : 1;
    }

    SparseVolumeTextureCookProcessor residents(residentBytes);
    CookOutput tight(scene.allocator);
    REQUIRE(streamed != 0 && scene.Cook(residents, tight));
    CHECK(SameBytes(tight.sink.Bytes(), expected.sink.Bytes()) &&
          SameBytes(tight.sidecar.Bytes(), expected.sidecar.Bytes()) &&
          residents.Builds() == 3 + streamed);

    // 쓰는 도중 너겟이 사라져도(다른 프로세스가 지움) 다시 만들어 끝낸다. 닫힌 캐시가 그 자리다.
    NuggetStore closed(scene.allocator, "svt-cook-limit-closed");
    closed.cache->Shutdown(0);
    SparseVolumeTextureCookProcessor processor(0);
    CookOutput out(scene.allocator);
    REQUIRE(scene.Cook(processor, out, {closed.cache.Get()}));
    CHECK(SameBytes(out.sink.Bytes(), expected.sink.Bytes()) && processor.Builds() > 3);
}

// 상주 데이터 합이 객체 섹션 상한(64 MiB)을 넘는 시퀀스도 쿠킹되고 읽힌다.
TEST(SparseVolumeCook_LongSequence) {
    CookScene scene("svt-cook-long");
    REQUIRE(scene.ready);
    TestGrid a(scene.allocator, "a", 4);
    TestGrid b(scene.allocator, "b", 4);
    for (int32 voxel = 0; voxel < 16 * 16 * 16; ++voxel) {
        const IntVec3 at(voxel % 16, voxel / 16 % 16, voxel / 256);
        const float value = static_cast<float>(voxel + 1);
        a.Voxel(at, value, value, value, value);
        b.Voxel(at, value, value, value, value);
    }

    const TestGrid* grids[] = {&a, &b};
    const StringView settings[] = {"attributesA.format=Float32", "attributesB.format=Float32",
                                   "attributesA.x=a.X",          "attributesA.y=a.Y",
                                   "attributesA.z=a.Z",          "attributesA.w=a.W",
                                   "attributesB.x=b.X",          "attributesB.y=b.Y",
                                   "attributesB.z=b.Z",          "attributesB.w=b.W"};
    REQUIRE(scene.PutGrids("t.vdb", grids) &&
            scene.Import("/Game/T", "t.vdb", SparseVolumeSequenceImporterName, settings));
    SparseVolumeTexture* texture = scene.Open();
    REQUIRE(texture != nullptr);
    // 원본 하나를 여러 프레임이 같이 쓰게 해서 큰 시퀀스를 빨리 만든다.
    constexpr usize Frames = 600;
    const SparseVolumeTextureSourceFrame source = texture->sourceFrames[0];
    while (texture->sourceFrames.Size() < Frames) {
        REQUIRE(texture->sourceFrames.TryPushBack(source));
    }

    NuggetStore store(scene.allocator, "svt-cook-long-store");
    SparseVolumeTextureCookProcessor processor(uint64{8} * 1024 * 1024);
    CookOutput out(scene.allocator);
    REQUIRE(store.ready && scene.Cook(processor, out, {store.cache.Get()}));
    CHECK(processor.Builds() == 1 && out.sink.Bytes().Size() > PackageMaxSectionBytes);
    CookedPackage package(scene);
    const SparseVolumeTexture* cooked = package.Load(out.sink.Bytes());
    REQUIRE(cooked != nullptr && cooked->frames.Size() == Frames);
    uint64 residentBytes = 0;
    for (const SparseVolumeTextureFrame& frame : cooked->frames) {
        residentBytes += frame.resident.rawBytes;
    }

    CHECK(residentBytes > PackageMaxSectionBytes);
    SparseVolumeTextureFrameData data(scene.allocator);
    const SparseVolumeTextureFrame& last = cooked->frames[Frames - 1];
    CHECK(DecodeSparseVolumeTextureFrame(last.header, package.Bulk(last.resident),
                                         last.streamableMips.rawBytes, data));
}

// 렌더링하지 않는 서버의 쿠킹은 크기와 변환만 남기고 원본을 읽지 않는다.
TEST(SparseVolumeCook_ServerProfile) {
    CookScene scene("svt-cook-server");
    REQUIRE(scene.ready && PutSmoke(scene, "s") && scene.Import("/Game/S", "s_1.vdb"));
    const SparseVolumeTexture* texture = scene.Open();
    REQUIRE(texture != nullptr);
    scene.profile.graphicsBackends.Clear();
    CountingBulkSource bulk(*scene.Bulk());
    SparseVolumeTextureCookProcessor processor;
    CookOutput out(scene.allocator);
    CookWith with;
    with.bulk = &bulk;
    REQUIRE(scene.Cook(processor, out, with));
    CHECK(processor.Builds() == 0 && bulk.kept == 0 && bulk.transient == 0);
    CookedPackage package(scene);
    const SparseVolumeTexture* cooked = package.Load(out.sink.Bytes());
    REQUIRE(cooked != nullptr && cooked->frames.Size() == 3);
    CHECK(cooked->volumeResolution == texture->volumeResolution &&
          cooked->mipCount == texture->mipCount);
    for (usize index = 0; index < 3; ++index) {
        const SparseVolumeTextureFrame& frame = cooked->frames[index];
        CHECK(frame.resident.IsEmpty() && frame.streamableMips.IsEmpty() &&
              frame.header.virtualAabbMax == texture->sourceFrames[index].aabbMax &&
              frame.transform.scale.x == 2.0);
    }
}

// 틀린 에셋은 까닭과 프레임 번호로 실패하고, 실패한 쿠킹은 에디터 객체를 바꾸지 않는다.
TEST(SparseVolumeCook_Errors) {
    CookScene scene("svt-cook-errors");
    REQUIRE(scene.ready && PutSmoke(scene, "s") && scene.Import("/Game/S", "s_1.vdb"));
    SparseVolumeTexture* texture = scene.Open();
    REQUIRE(texture != nullptr);
    const IntVec3 size = texture->volumeResolution;
    const int32 mipCount = texture->mipCount;
    SparseVolumeTextureCookProcessor processor;
    const auto fails = [&](AssetDiagnosticCode code, ErrorCode error, uint64 detail) noexcept {
        CookOutput out(scene.allocator);
        const Result<void> cooked = scene.Cook(processor, out);
        return !cooked && cooked.Error() == error && out.failure.code == code &&
               out.failure.error == error && out.failure.detail == detail &&
               out.failure.asset == scene.asset && Untouched(*texture, size, mipCount);
    };
    texture->addressZ = TextureAddress::Border;
    CHECK(fails(AssetDiagnosticCode::InvalidSetting, ErrorCode::InvalidArgument, 0));
    texture->addressZ = TextureAddress::Clamp;

    const uint8 formatB = texture->formatB;
    texture->formatB = 250;
    CHECK(fails(AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument, 0));
    // 형식이 바뀌면 원본 크기가 맞지 않는다.
    texture->formatB = 0;
    CHECK(fails(AssetDiagnosticCode::InvalidSource, ErrorCode::CorruptData, 0));
    texture->formatB = formatB;

    SparseVolumeTextureSourceFrame& second = texture->sourceFrames[1];
    const SparseVolumeTextureSourceFrame whole = second;
    // 패키지에 없는 원본 bulk다.
    second.bulk.bulkId = 1000;
    CHECK(fails(AssetDiagnosticCode::InvalidSource, ErrorCode::NotFound, 1));
    second = whole;
    second.bulk = BulkDataRef{};
    CHECK(fails(AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument, 1));
    second = whole;
    second.aabbMin.x = second.aabbMax.x;
    CHECK(fails(AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument, 1));
    second = whole;
    second.aabbMax.y = 1;
    CHECK(fails(AssetDiagnosticCode::InvalidSource, ErrorCode::CorruptData, 1));
    second = whole;

    Array<SparseVolumeTextureSourceFrame> frames = rocks::Move(texture->sourceFrames);
    texture->sourceFrames = Array<SparseVolumeTextureSourceFrame>(scene.allocator);
    CHECK(fails(AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument, 0));
    texture->sourceFrames = rocks::Move(frames);

    RejectingSink rejecting;
    CookOutput out(scene.allocator);
    CookWith with;
    with.sink = &rejecting;
    CHECK(scene.Cook(processor, out, with).Error() == ErrorCode::CapacityExceeded &&
          Untouched(*texture, size, mipCount));
    CHECK(scene.Cook(processor, out));
}

// 할당이 어디서 실패해도 OutOfMemory이고 에디터 객체는 그대로다.
TEST(SparseVolumeCook_OutOfMemory) {
    CookScene scene("svt-cook-oom");
    TestGrid grid(scene.allocator);
    grid.Voxel(IntVec3(0, 0, 0), 1.0f).Voxel(IntVec3(20, 0, 0), 0.5f);
    const TestGrid* grids[] = {&grid};
    REQUIRE(scene.ready && scene.PutGrids("t.vdb", grids) && scene.Import("/Game/T", "t.vdb"));
    const SparseVolumeTexture* texture = scene.Open();
    REQUIRE(texture != nullptr);
    SparseVolumeTextureCookProcessor processor(0);
    test::NFailAllocator failing(scene.allocator);
    CookWith with;
    with.allocator = &failing;
    bool finished = false;
    uint32 attempt = 0;
    while (!finished && ++attempt < 2000) {
        CookOutput out(scene.allocator);
        failing.FailOnAttempt(attempt);
        const Result<void> cooked = scene.Cook(processor, out, with);
        failing.DisableFailure();
        finished = static_cast<bool>(cooked);
        CHECK(finished || cooked.Error() == ErrorCode::OutOfMemory);
        CHECK(Untouched(*texture, IntVec3(21, 1, 1), 2));
    }

    CHECK(finished && attempt > 10);
}

// 저장하지 않은 재임포트도 메모리의 새 원본으로 쿠킹한다.
TEST(SparseVolumeCook_AfterOpenReimport) {
    CookScene scene("svt-cook-open");
    REQUIRE(scene.ready && PutSmoke(scene, "s") && scene.Import("/Game/S", "s_1.vdb") &&
            scene.Open() != nullptr);
    SparseVolumeTextureCookProcessor processor;
    CookOutput before(scene.allocator);
    REQUIRE(scene.Cook(processor, before));
    REQUIRE(PutSmoke(scene, "s", 0.5f));
    IgnoreWrites observer;
    AssetReimportOpenResult result(scene.allocator);
    REQUIRE(scene.service->ReimportOpen(scene.lock, "/Game/S", {}, {}, observer, scene.diagnostics,
                                        result));
    CHECK(observer.writes == 1);
    const SparseVolumeTexture* texture = scene.Open();
    CookOutput after(scene.allocator);
    CookWith noSidecar;
    noSidecar.sidecar = false;
    REQUIRE(texture != nullptr && scene.Cook(processor, after, noSidecar));
    CookedPackage package(scene);
    const SparseVolumeTexture* cooked = package.Load(after.sink.Bytes());
    REQUIRE(cooked != nullptr && cooked->frames.Size() == 3);
    SparseVolumeTextureFrameData data(scene.allocator);
    Array<uint8> streamable(scene.allocator);
    REQUIRE(scene.BuildDirect(*texture, 0, data, streamable) && !streamable.IsEmpty());
    CHECK(SameBytes(package.Bulk(cooked->frames[0].streamableMips), streamable.View()));
}

// 처리기는 정적·애니메이션 둘에 쓰인다.
TEST(SparseVolumeCook_Registration) {
    CookScene scene("svt-cook-register");
    REQUIRE(scene.ready);
    const DefaultCookProcessor fallback;
    CookProcessorTable table(scene.allocator, scene.types, fallback);
    SparseVolumeTextureCookProcessor processor;
    CHECK(RegisterSparseVolumeTextureCookProcessor(nullptr, table).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(RegisterSparseVolumeTextureCookProcessor(&processor, table));
    for (const TypeId type :
         {TypeIdOf<StaticSparseVolumeTexture>(), TypeIdOf<AnimatedSparseVolumeTexture>()}) {
        auto found = table.Find(type);
        CHECK(found && found.Value() == &processor);
    }

    CHECK(RegisterSparseVolumeTextureCookProcessor(&processor, table).Error() ==
          ErrorCode::AlreadyExists);
}

} // namespace sparse_volume_texture_cook_tests_file
