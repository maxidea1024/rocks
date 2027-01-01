// worker 없이 묶음 파일과 사건을 넣어 보는 미리보기의
// 시험이다(Docs/Design/Ignis 14.20.7·14.20.10절): 모든 단위가 와야 켤 수 있고, 깨진 파일은 버리고,
// 막대는 끄면 사라지고, 취소·완료·실패에서 화면이 돌아갈 곳이 있다.
#include "../../IgnisRunner/Tests/BakeRunFolder.h"
#include "../Private/Preview/BakePreviewFeed.h"
#include "../Private/Preview/MakePreviewVolume.h"
#include "BakedVolumeTestData.h"
#include "LightBakePreviewFixture.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Ignis/BakeWorkerRunDesc.h>
#include <IgnisCore/Backend/BakeWorkUnit.h>
#include <IgnisCore/Estimate/BakeSampleCounts.h>
#include <IgnisCore/Lightmap/ListRelevantStaticLights.h>
#include <IgnisCore/Preview/BakePreviewEvent.h>
#include <IgnisCore/Preview/BakePreviewFile.h>
#include <IgnisCore/Preview/BakePriority.h>
#include <IgnisCore/Volume/BakedVolumeFile.h>
#include <IgnisCore/Worker/BakeWorkerFiles.h>
#include <WorldIntegration/Rendering/LightmapPreviewLimits.h>
#include <WorldIntegration/WorldIntegrationSettings.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks::bake_preview_feed_tests_file {

namespace {

using namespace rocks::light_bake_preview_test;
using bake_preview::BakePreviewFeed;
using ignis::BakePreviewEventKind;

// tile 넷(64와 32)으로 나뉘는 해상도다.
constexpr int32 LargeResolution = 96;
constexpr uint32 LargeSide = LargeResolution;
// 한 변이 이보다 큰 그림은 1 MiB를 넘는다(RGBA16F 둘).
constexpr int32 HugeResolution = 512;
// tile 81개라 한 번에 다 옮기지 못한다.
constexpr int32 SpreadResolution = 576;
constexpr usize Channels = ignis::BakePreviewChannels;

// 할당 하나의 texel마다 다른 값이다. round는 다시 받은 그림이다.
uint16 TexelBits(uint32 x, uint32 y, uint32 round) noexcept {
    return static_cast<uint16>(1 + y * LargeSide + x + round * 0x2800);
}

// 추출한 Cornell box와 그 미리보기다. 큰 할당 하나만 tile이 여럿이다.
struct FeedRig {
    explicit FeedRig(const char* tag) noexcept
        : scene(tag), folder(scene.env.allocator), units(scene.env.allocator) {
    }

    bool Prepare(int32 resolution = LargeResolution) noexcept {
        if (!scene.ready || !scene.EditFirstMesh(scene.mainLevel, resolution)) {
            return false;
        }

        BakeExtractOptions options;
        options.buildLevels = Span<const ObjectHandle>(&scene.mainLevel, 1);
        options.packages = &scene.service.Packages();
        options.profile = &scene.profile;
        options.formats = Span<const shader::ShaderFormatFacts>(&scene.facts, 1);
        if (!ExtractBakeScene(scene.GetWorld(), options, extracted) ||
            extracted.status != BakeExtractStatus::Ok) {
            return false;
        }

        auto hash = BakeSceneRevision(extracted.scene);
        auto listed = ignis::ListBakeWorkUnits(extracted.scene, 0, scene.env.allocator);
        auto source = CancelSource::Create(scene.env.allocator);
        if (!hash || !listed || !source) {
            return false;
        }

        revision = hash.Value();
        cancel = Move(source.Value());
        for (const ignis::BakeWorkUnit& unit : listed.Value()) {
            if (unit.kind == ignis::BakeWorkUnitKind::Lightmap && !units.TryPushBack(unit)) {
                return false;
            }
        }

        for (usize index = 0; index < extracted.scene.allocations.Size(); ++index) {
            if (extracted.scene.allocations[index].resolution == LargeSide) {
                large = static_cast<uint32>(index);
            }
        }

        target = ignis::BakeTargetSamples(extracted.scene.settings);
        return true;
    }

    void Begin() noexcept {
        bake_preview::PreparedBakePreview prepared;
        PrepareBakePreview(extracted, MaximumLightmapPreviewBytes(), cancel.Token(), prepared);
        feed.Begin(scene.GetWorld(), extracted, revision, folder.Out(), Move(prepared), cancel);
        feed.Connect(desc);
    }

    ignis::BakePreviewTile MakeTile(const ignis::BakeWorkUnit& unit, uint32 round,
                                    uint32 samples) noexcept {
        ignis::BakePreviewTile tile(scene.env.allocator);
        tile.allocation = unit.allocation;
        tile.rect = unit.rect;
        tile.sampleCount = samples;
        const usize skyTexels = hasSky ? unit.rect.TexelCount() : 0;
        for (usize texel = 0; texel < skyTexels; ++texel) {
            CHECK(tile.skyOcclusion.TryPushBack(Color(static_cast<uint8>(round + 1), 0, 0, 0)));
        }

        for (uint32 y = unit.rect.y; y < unit.rect.y + unit.rect.height; ++y) {
            for (uint32 x = unit.rect.x; x < unit.rect.x + unit.rect.width; ++x) {
                for (usize channel = 0; channel < Channels; ++channel) {
                    const auto value = Float16::FromBits(TexelBits(x, y, round));
                    CHECK((tile.color.TryPushBack(value) && tile.direction.TryPushBack(value)));
                }
            }
        }

        return tile;
    }

    // units의 [first, first + count)를 number번 파일로 쓰고 알린다. isBroken이면 파일을 망친다.
    void SendTiles(uint32 number, usize first, usize count, uint32 round = 0, uint32 samples = 1,
                   bool isBroken = false) noexcept {
        ignis::BakePreviewFile file(scene.env.allocator);
        file.sceneRevision = revision;
        file.number = number;
        for (usize index = first; index < first + count; ++index) {
            CHECK(file.tiles.TryPushBack(MakeTile(units[index], round, samples)));
        }

        SendFile(file, isBroken);
    }

    void SendFile(const ignis::BakePreviewFile& file, bool isBroken = false) noexcept {
        Array<uint8> bytes(scene.env.allocator);
        CHECK(ignis::WriteBakePreviewFile(file, bytes));
        if (isBroken) {
            bytes[bytes.Size() / 2] ^= 1;
        }

        CHECK(folder.WriteOut(TilesName(file.number).View(), bytes.View()));
        Send(BakePreviewEventKind::Tiles, file.number);
        // 읽지 않은 것도 지운다.
        CHECK(!folder.Has(TilesName(file.number).View()));
    }

    // 단계 1까지 나눈 작은 볼륨이다.
    ignis::BakedVolume MakeVolume(uint32 seed) noexcept {
        ignis::BakedVolume baked(scene.env.allocator);
        baked.key.sceneRevision = revision;
        baked.cellSize = 25.0;
        baked.indexCells = IntVec3(16, 16, 16);
        baked_volume_test::AddTestBricks(baked, 0, [](const IntVec3&) noexcept { return 0u; });
        baked_volume_test::FillTestTexels(baked, seed);
        return baked;
    }

    void SendVolume(uint32 number, const ignis::BakedVolume& baked) noexcept {
        Array<uint8> bytes(scene.env.allocator);
        CHECK(ignis::WriteBakedVolumeFile(baked, bytes));
        auto name = ignis::BakePreviewVolumeFileName(number, scene.env.allocator);
        CHECK(name);
        const String path = InPreviewFolder(name.Value().View());
        CHECK(folder.WriteOut(path.View(), bytes.View()));
        Send(BakePreviewEventKind::Volume, number);
        CHECK(!folder.Has(path.View()));
    }

    // 미리보기의 볼륨이 baked로 만든 것인지다.
    bool HasVolume(const ignis::BakedVolume& baked) noexcept {
        auto expected = bake_preview::MakePreviewVolume(baked);
        const auto& volume = scene.Preview()->Volume();
        return expected && volume && volume->bytes == expected.Value()->bytes;
    }

    String TilesName(uint32 number) noexcept {
        auto name = ignis::BakePreviewTilesFileName(number, scene.env.allocator);
        CHECK(name);
        return InPreviewFolder(name.Value().View());
    }

    String InPreviewFolder(StringView name) noexcept {
        auto path = TryFormat(scene.env.allocator, "{}/{}", ignis::BakePreviewFolderName, name);
        CHECK(path);
        return Move(path.Value());
    }

    void Send(BakePreviewEventKind kind, uint32 number = 0) noexcept {
        auto text = ignis::FormatBakePreviewEvent({kind, number}, scene.env.allocator);
        CHECK(text);
        desc.extension(desc.extensionContext, ignis::BakePreviewEventName, text.Value().View());
    }

    // 모든 단위의 초벌을 보내고 옮긴다.
    bool ShowDraft() noexcept {
        SendTiles(1, 0, units.Size());
        Send(BakePreviewEventKind::Initial);
        feed.Update(&scene.GetWorld());
        return State() == LightBakePreviewState::Ready;
    }

    LightBakePreviewState State() const noexcept {
        return feed.Status().state;
    }

    // worker에 보낼 다음 목록이다. 없으면 빈 글자다.
    String TakePriority() noexcept {
        String line(scene.env.allocator);
        String text(scene.env.allocator);
        (void)desc.control->TakeLine(line);
        const usize at = line.View().Find(ignis::BakePriorityCommandName);
        if (at != StringView::NotFound) {
            // 이름과 빈칸, 끝 줄바꿈을 뺀다.
            const usize first = at + ignis::BakePriorityCommandName.ByteCount() + 1;
            CHECK(text.TryAssign(line.View().SliceBytes(first, line.ByteCount() - first - 1)));
        }

        return text;
    }

    // unit의 왼쪽 위 안쪽 texel이 round의 그림인지다.
    bool IsRound(const ignis::BakeWorkUnit& unit, uint32 round) noexcept {
        LightmapPreview& preview = *scene.Preview();
        const LightmapPreviewEntry& entry = preview.Desc().entries[unit.allocation];
        const LightmapPreviewDesc::AtlasSize& size = preview.Desc().atlases[entry.atlas];
        const Vec4& bias = entry.coordinateScaleBias;
        const auto left = static_cast<uint32>(bias.z * static_cast<float>(size.width) + 0.5f) - 1;
        const auto top = static_cast<uint32>(bias.w * static_cast<float>(size.height) + 0.5f) - 1;
        const uint32 x = unit.rect.x + 1;
        const uint32 y = unit.rect.y + 1;
        const LightmapPreviewRegion region{entry.atlas, left + x, top + y, 1, 1};
        uint8 bytes[LightmapPreview::CoefficientTexelBytes];
        preview.CopyCoefficients(region, 0, Span<uint8>(bytes));
        uint16 bits = 0;
        memcpy(&bits, bytes, sizeof(bits));
        if (hasSky) {
            uint8 sky[4];
            preview.CopySkyOcclusion(region, Span<uint8>(sky));
            if (sky[0] != round + 1) {
                return false;
            }
        }

        return bits == TexelBits(x, y, round);
    }

    // 큰 할당의 (x, y)에 지금 올라갈 색이다(막대 포함).
    bool ReadLarge(Array<Float16>& out) noexcept {
        LightmapPreview& preview = *scene.Preview();
        const LightmapPreviewEntry& entry = preview.Desc().entries[large];
        const LightmapPreviewDesc::AtlasSize& size = preview.Desc().atlases[entry.atlas];
        const Vec4& bias = entry.coordinateScaleBias;
        // 배율과 자리는 여백 1 texel을 뺀 것이다.
        const auto left = static_cast<uint32>(bias.z * static_cast<float>(size.width) + 0.5f) - 1;
        const auto top = static_cast<uint32>(bias.w * static_cast<float>(size.height) + 0.5f) - 1;
        if (!out.TryResize(LargeSide * LargeSide)) {
            return false;
        }

        preview.MarkAllChanged();
        LightmapPreviewRegion region;
        Array<uint8> bytes(scene.env.allocator);
        while (preview.TakeChanged(region)) {
            if (region.atlas != entry.atlas ||
                !bytes.TryResize(region.TexelCount() * LightmapPreview::CoefficientTexelBytes)) {
                continue;
            }

            preview.CopyCoefficients(region, 0, bytes.View());
            for (uint32 y = 0; y < region.height; ++y) {
                for (uint32 x = 0; x < region.width; ++x) {
                    const uint32 column = region.x + x - left;
                    const uint32 row = region.y + y - top;
                    if (region.x + x < left || region.y + y < top || column >= LargeSide ||
                        row >= LargeSide) {
                        continue;
                    }

                    // 첫 채널만 본다. 막대의 첫 채널은 0이다.
                    memcpy(&out[row * LargeSide + column],
                           bytes.Data() + (static_cast<usize>(y) * region.width + x) *
                                              LightmapPreview::CoefficientTexelBytes,
                           sizeof(Float16));
                }
            }
        }

        return true;
    }

    // 큰 할당의 그림이 round의 것이고, 막대가 tile의 아래 두 줄에서 (samples / target)만큼인지다.
    // samples가 0이면 막대가 없다.
    bool LooksLike(uint32 round, uint32 samples = 0) noexcept {
        Array<Float16> image(scene.env.allocator);
        if (!ReadLarge(image)) {
            return false;
        }

        for (uint32 y = 0; y < LargeSide; ++y) {
            for (uint32 x = 0; x < LargeSide; ++x) {
                // 테두리는 안쪽 값이다.
                const uint32 column = math::Clamp(x, 1u, LargeSide - 2);
                const uint32 row = math::Clamp(y, 1u, LargeSide - 2);
                const bool isBar = samples != 0 && IsBar(x, y, samples);
                const uint16 expected = isBar ? 0 : TexelBits(column, row, round);
                if (image[y * LargeSide + x].bits != expected) {
                    printf("  texel (%u, %u) is %u, expected %u\n", x, y,
                           image[y * LargeSide + x].bits, expected);
                    return false;
                }
            }
        }

        return true;
    }

    // tile은 0–63과 64–95이고 안쪽은 1–63과 64–94다.
    bool IsBar(uint32 x, uint32 y, uint32 samples) const noexcept {
        const bool isBarRow = y == 62 || y == 63 || y == 93 || y == 94;
        const uint32 first = x < 64 ? 1u : 64u;
        const uint32 width = x < 64 ? 63u : 31u;
        return isBarRow && x >= first && x < first + width * samples / target;
    }

    PreviewScene scene;
    ignis::test::BakeRunFolder folder;
    BakeExtractResult extracted;
    ContentHash revision;
    CancelSource cancel;
    Array<ignis::BakeWorkUnit> units;
    BakeWorkerRunDesc desc;
    BakePreviewFeed feed;
    uint32 large = 0;
    uint32 target = 0;
    // MakeTile이 하늘 가림을 넣는다.
    bool hasSky = false;
};

} // namespace

// 단위 하나라도 오지 않았으면 켜지지 않는다. 깨진 묶음은 버리고, 그 단위의 다음 그림이 오면 켜진다.
TEST(BakePreviewFeed_WaitsForEveryUnit) {
    FeedRig rig("BakePreviewFeedUnits");
    REQUIRE(rig.Prepare());
    REQUIRE(rig.units.Size() == CornellInstances + 3);
    rig.Begin();
    REQUIRE((rig.State() == LightBakePreviewState::Preparing && rig.desc.preview));
    World& world = rig.scene.GetWorld();
    const usize last = rig.units.Size() - 1;
    rig.SendTiles(1, 0, last);
    rig.SendTiles(2, last, 1, 0, 1, true);
    rig.Send(BakePreviewEventKind::Initial);
    rig.feed.Update(&world);
    CHECK((rig.State() == LightBakePreviewState::Preparing &&
           !rig.scene.Preview()->IsInitialComplete()));

    // 없는 파일, 읽지 못하는 글자, 단위의 자리가 아닌 tile도 굽기를 멈추지 않는다.
    rig.Send(BakePreviewEventKind::Tiles, 77);
    rig.Send(BakePreviewEventKind::Volume, 78);
    rig.desc.extension(rig.desc.extensionContext, ignis::BakePreviewEventName, "nonsense");
    rig.desc.extension(rig.desc.extensionContext, "other.event", "1 tiles");
    ignis::BakePreviewFile wrong(rig.scene.env.allocator);
    wrong.sceneRevision = rig.revision;
    wrong.number = 3;
    REQUIRE(wrong.tiles.TryPushBack(rig.MakeTile(rig.units[last], 2, 1)));
    ignis::BakeWorkUnit shifted = rig.units[0];
    shifted.rect.width = 4;
    REQUIRE(wrong.tiles.TryPushBack(rig.MakeTile(shifted, 2, 1)));
    rig.SendFile(wrong);
    rig.feed.Update(&world);
    CHECK((rig.State() == LightBakePreviewState::Preparing &&
           !rig.scene.Preview()->IsInitialComplete()));

    rig.SendTiles(4, last, 1);
    rig.feed.Update(&world);
    CHECK(
        (rig.State() == LightBakePreviewState::Ready && rig.scene.Preview()->IsInitialComplete()));
    CHECK(rig.LooksLike(0));
    rig.feed.End(&world);
    CHECK((rig.scene.Preview() == nullptr && rig.State() == LightBakePreviewState::Stopped));
}

// 굽는 물체를 키 순서로 준다. LOD는 한 물체이고 상자는 world 좌표다. 멈추면 비어 있다.
TEST(BakePreviewFeed_ListsObjects) {
    FeedRig rig("BakePreviewFeedObjects");
    REQUIRE(rig.Prepare());
    CHECK(rig.feed.Objects().IsEmpty());
    BakeScene& scene = rig.extracted.scene;
    // 둘째 물체를 첫째의 LOD 1로 만들고, 장면의 원점을 옮긴다.
    BakeInstance& first = scene.instances[scene.allocations[0].instance];
    BakeInstance& second = scene.instances[scene.allocations[1].instance];
    REQUIRE((!(first.key == second.key) && first.lod == 0));
    second.key = first.key;
    second.lod = 1;
    const Vec3d shift(1000.0, -2000.0, 3000.0);
    scene.origin = scene.origin + shift;
    ignis::RelevantStaticLights lights(rig.scene.env.allocator);
    REQUIRE(ignis::ListAllRelevantStaticLights(scene, lights));
    rig.Begin();
    const Span<const LightBakePreviewObject> objects = rig.feed.Objects();
    REQUIRE(objects.Size() == CornellInstances - 1);
    const Box<double> whole = lights.bounds[0].Union(lights.bounds[1]);
    CHECK((objects[0].key == first.key && objects[0].bounds.min == whole.min + scene.origin &&
           objects[0].bounds.max == whole.max + scene.origin));
    for (usize index = 1; index < objects.Size(); ++index) {
        const BakeInstance& instance = scene.instances[scene.allocations[index + 1].instance];
        const Box<double>& local = lights.bounds[index + 1];
        CHECK((objects[index].key == instance.key && !objects[index].bounds.IsEmpty() &&
               objects[index].bounds.min == local.min + scene.origin));
        CHECK(LightBakeKeyLess(objects[index - 1].key, objects[index].key));
    }

    rig.feed.End(&rig.scene.GetWorld());
    CHECK(rig.feed.Objects().IsEmpty());
}

// 가져가기 전에 온 같은 단위는 나중 것만 남는다. 막대는 끄면 사라지고, 다 쌓이면 없다.
TEST(BakePreviewFeed_DrawsProgressBars) {
    FeedRig rig("BakePreviewFeedBars");
    REQUIRE(rig.Prepare());
    // 채운 폭을 볼 수 있을 만큼 표본을 늘린다.
    rig.extracted.scene.settings.giSamples = 8;
    rig.target = ignis::BakeTargetSamples(rig.extracted.scene.settings);
    REQUIRE(rig.target > 2);
    World& world = rig.scene.GetWorld();
    rig.feed.SetBars(true);
    rig.Begin();
    rig.SendTiles(1, 0, rig.units.Size());
    rig.SendTiles(2, 0, rig.units.Size(), 1, rig.target / 2);
    rig.Send(BakePreviewEventKind::Initial);
    rig.feed.Update(&world);
    REQUIRE(rig.State() == LightBakePreviewState::Ready);
    CHECK(rig.LooksLike(1, rig.target / 2));
    rig.feed.SetBars(false);
    rig.feed.Update(&world);
    CHECK(rig.LooksLike(1));
    rig.feed.SetBars(true);
    rig.feed.Update(&world);
    CHECK(rig.LooksLike(1, rig.target / 2));
    rig.SendTiles(3, 0, rig.units.Size(), 2, rig.target);
    rig.feed.Update(&world);
    CHECK(rig.LooksLike(2));

    // 감춰도 그림은 계속 받는다.
    rig.feed.SetHidden(true);
    rig.SendTiles(4, 0, rig.units.Size(), 0, rig.target);
    rig.feed.Update(&world);
    CHECK((rig.scene.Preview()->IsHidden() && rig.LooksLike(0)));
    rig.feed.SetHidden(false);
    rig.feed.Update(&world);
    CHECK(!rig.scene.Preview()->IsHidden());
}

// 게시를 마치면 게시한 Level만 기다린다. 켜지 않은 미리보기는 기다리지 않는다.
TEST(BakePreviewFeed_FinishHandsOverPublishedLevels) {
    BakePublishLevelResult published[3];
    published[0].level = FixedId(MainLevelId);
    published[0].isPublished = true;
    published[0].publishId = Guid{1, 2};
    // 게시하지 못한 것과 World에 없는 것이다.
    published[1].level = FixedId(SubLevelId);
    published[2].level = AssetId{Guid{9, 9}};
    published[2].isPublished = true;
    const Span<const BakePublishLevelResult> levels(published);
    for (const bool isShown : {true, false}) {
        FeedRig rig("BakePreviewFeedFinish");
        REQUIRE(rig.Prepare());
        World& world = rig.scene.GetWorld();
        rig.Begin();
        REQUIRE(rig.ShowDraft());
        if (isShown) {
            rig.scene.NoteShown(2);
            rig.feed.Update(&world);
            CHECK((rig.feed.Status().isShown && rig.feed.Status().blockedEntries == 2));
        }

        rig.feed.Finish(&world, levels);
        CHECK(rig.State() == LightBakePreviewState::Off);
        CHECK(rig.scene.Registry()->IsPreviewFinishing() == isShown);
        CHECK(rig.scene.FinishedPublishes() == (isShown ? 1u : 0u));
        CHECK((rig.scene.Preview() != nullptr) == isShown);
        // 넘긴 뒤에는 세션이 끝나도 남는다.
        rig.feed.End(&world);
        CHECK((rig.scene.Preview() != nullptr) == isShown);
    }
}

// 취소, World가 사라짐, worker가 멈춤, 텍스처 실패에서 앞의 모습으로 돌아간다. 뒤에 온 파일은
// 지우기만 한다.
TEST(BakePreviewFeed_StopsForEveryReason) {
    enum class Reason : uint8 {
        Cancel,
        OtherWorld,
        WorkerStopped,
        DisplayError,
        NewPreview
    };
    for (const Reason reason : {Reason::Cancel, Reason::OtherWorld, Reason::WorkerStopped,
                                Reason::DisplayError, Reason::NewPreview}) {
        FeedRig rig("BakePreviewFeedStop");
        REQUIRE(rig.Prepare());
        World& world = rig.scene.GetWorld();
        rig.Begin();
        REQUIRE(rig.ShowDraft());
        World* updated = &world;
        ErrorCode expected = ErrorCode::None;
        if (reason == Reason::Cancel) {
            rig.cancel.Cancel();
        } else if (reason == Reason::OtherWorld) {
            updated = nullptr;
        } else if (reason == Reason::WorkerStopped) {
            rig.Send(BakePreviewEventKind::Stopped);
        } else if (reason == Reason::DisplayError) {
            expected = ErrorCode::NotReady;
            rig.scene.NoteShown(0, expected);
        } else {
            LightmapPreviewDesc other(rig.scene.env.allocator);
            REQUIRE(rig.scene.Registry()->BeginPreview(Move(other)));
        }

        rig.feed.Update(updated);
        CHECK(rig.State() == LightBakePreviewState::Stopped);
        CHECK((rig.feed.Status().error == expected && !rig.feed.Status().isShown));
        // World를 볼 수 없으면 등록부가 다음 갱신에서 놓는다. 남의 미리보기는 건드리지 않는다.
        const bool isKept = reason == Reason::OtherWorld || reason == Reason::NewPreview;
        CHECK((rig.scene.Preview() != nullptr) == isKept);
        rig.SendTiles(9, 0, 1);
        rig.feed.Update(&world);
        CHECK(rig.State() == LightBakePreviewState::Stopped);
        REQUIRE(rig.scene.Registry()->UpdateValidity());
        CHECK((rig.scene.Preview() != nullptr) == (reason == Reason::NewPreview));
        // 이 세션의 다른 미리보기도 놓게 한다.
        CHECK(rig.cancel.IsCancellationRequested());
    }
}

// 새 장면 때문에 물러난 뒤에는 받지 않고, 받은 그림은 막대만 끈 채 화면에 둔다. 새것을 끝내면 앞의
// 것도 함께 놓는다.
TEST(BakePreviewFeed_StopsReceivingForNewScene) {
    FeedRig rig("BakePreviewFeedRetire");
    REQUIRE(rig.Prepare());
    World& world = rig.scene.GetWorld();
    LevelLightingRegistry& registry = *rig.scene.Registry();
    rig.extracted.scene.settings.giSamples = 8;
    rig.target = ignis::BakeTargetSamples(rig.extracted.scene.settings);
    REQUIRE(rig.target > 2);
    rig.feed.SetBars(true);
    rig.Begin();
    rig.SendTiles(1, 0, rig.units.Size(), 0, rig.target / 2);
    rig.Send(BakePreviewEventKind::Initial);
    rig.feed.Update(&world);
    REQUIRE((rig.State() == LightBakePreviewState::Ready && rig.LooksLike(0, rig.target / 2)));
    rig.scene.NoteShown();
    const uint64 first = rig.feed.Serial();
    rig.feed.StopReceiving(&world);
    rig.SendTiles(2, 0, rig.units.Size(), 1);
    rig.feed.Update(&world);
    CHECK((rig.State() == LightBakePreviewState::Ready && rig.feed.Status().isShown));
    CHECK(rig.LooksLike(0));

    bake_preview::PreparedBakePreview prepared;
    PrepareBakePreview(rig.extracted, MaximumLightmapPreviewBytes(), rig.cancel.Token(), prepared);
    BakePreviewFeed next;
    next.Begin(world, rig.extracted, rig.revision, rig.folder.Out(), Move(prepared), rig.cancel);
    REQUIRE((next.Status().state == LightBakePreviewState::Preparing && next.Serial() != first));
    REQUIRE((registry.Preview() != nullptr && registry.NextPreview() != nullptr));
    CHECK((registry.Preview()->Serial() == first &&
           registry.NextPreview()->Serial() == next.Serial()));
    // 화면이 넘어가 앞의 것이 없어져도 물러난 쪽은 새것을 끝내지 않는다.
    registry.SwitchPreview();
    rig.feed.Update(&world);
    CHECK((registry.Preview() != nullptr && !rig.cancel.IsCancellationRequested()));
    next.Update(&world);
    CHECK((next.Status().state == LightBakePreviewState::Preparing && !next.Status().isShown));
    next.End(&world);
    CHECK((registry.Preview() == nullptr && rig.cancel.IsCancellationRequested()));
}

// 한 번에 옮기는 양에 상한이 있다. 남은 것은 다음에 이어 옮기고, 그사이에 온 같은 단위의 새 그림이
// 나중에 쓰인다.
TEST(BakePreviewFeed_SpreadsTilesOverUpdates) {
    FeedRig rig("BakePreviewFeedSpread");
    REQUIRE(rig.Prepare(SpreadResolution));
    World& world = rig.scene.GetWorld();
    const ignis::BakeWorkUnit last = rig.units[rig.units.Size() - 1];
    rig.Begin();
    rig.SendTiles(1, 0, rig.units.Size());
    rig.Send(BakePreviewEventKind::Initial);
    rig.feed.Update(&world);
    CHECK((rig.State() == LightBakePreviewState::Preparing && rig.IsRound(rig.units[0], 0)));
    CHECK(!rig.IsRound(last, 0));
    rig.SendTiles(2, rig.units.Size() - 1, 1, 1);
    rig.feed.Update(&world);
    CHECK((rig.State() == LightBakePreviewState::Ready && rig.IsRound(last, 0)));
    rig.feed.Update(&world);
    CHECK((rig.State() == LightBakePreviewState::Ready && rig.IsRound(last, 1)));
}

// 초벌이 다 오기 전의 볼륨은 켤 때 함께 넘긴다. 켠 뒤에 온 것은 바로 바꾼다.
TEST(BakePreviewFeed_HandsOverVolumes) {
    for (const bool isEarly : {true, false}) {
        FeedRig rig("BakePreviewFeedVolume");
        REQUIRE(rig.Prepare());
        World& world = rig.scene.GetWorld();
        const ignis::BakedVolume early = rig.MakeVolume(1);
        const ignis::BakedVolume late = rig.MakeVolume(2);
        rig.Begin();
        if (isEarly) {
            // 가져가기 전에 온 것은 나중 것만 남는다.
            rig.SendVolume(1, late);
            rig.SendVolume(2, early);
            rig.feed.Update(&world);
            CHECK(!rig.scene.Preview()->Volume());
        }

        REQUIRE(rig.ShowDraft());
        CHECK((isEarly ? rig.HasVolume(early) : !rig.scene.Preview()->Volume()));
        rig.SendVolume(3, late);
        rig.feed.Update(&world);
        CHECK(rig.HasVolume(late));

        // 다른 장면의 것은 버린다.
        ignis::BakedVolume other = rig.MakeVolume(3);
        other.key.sceneRevision = ContentHash{};
        rig.SendVolume(4, other);
        rig.feed.Update(&world);
        CHECK((rig.State() == LightBakePreviewState::Ready && rig.HasVolume(late)));
    }
}

// 하늘 가림은 장면이 그 층을 둘 때만 있다. 맞지 않는 묶음은 버린다.
TEST(BakePreviewFeed_ChecksSkyOcclusion) {
    for (const bool hasSky : {true, false}) {
        FeedRig rig("BakePreviewFeedSky");
        REQUIRE(rig.Prepare());
        BakeSky sky(rig.scene.env.allocator);
        sky.mobility = BakeLightMobility::Stationary;
        sky.castShadow = hasSky;
        rig.extracted.scene.sky.Emplace(Move(sky));
        World& world = rig.scene.GetWorld();
        rig.Begin();
        REQUIRE(rig.scene.Preview() != nullptr);
        CHECK(rig.scene.Preview()->Desc().hasSkyOcclusion == hasSky);
        rig.hasSky = !hasSky;
        rig.SendTiles(1, 0, rig.units.Size());
        rig.Send(BakePreviewEventKind::Initial);
        rig.feed.Update(&world);
        REQUIRE(rig.State() == LightBakePreviewState::Preparing);
        rig.hasSky = hasSky;
        rig.SendTiles(2, 0, rig.units.Size(), 1);
        rig.feed.Update(&world);
        REQUIRE(rig.State() == LightBakePreviewState::Ready);
        for (const ignis::BakeWorkUnit& unit : rig.units) {
            CHECK(rig.IsRound(unit, 1));
        }
    }
}

// 물체를 할당 번호로 바꿔 보낸다. 모르는 물체는 건너뛰고, LOD가 여럿이면 모두 보내고, 상한에서
// 멈춘다.
TEST(BakePreviewFeed_SendsPriorityAsAllocations) {
    FeedRig rig("BakePreviewFeedPriority");
    REQUIRE(rig.Prepare());
    BakeScene& scene = rig.extracted.scene;
    REQUIRE(scene.allocations.Size() >= 5);
    BakeInstance& lod = scene.instances[scene.allocations[3].instance];
    lod.key = scene.instances[scene.allocations[2].instance].key;
    lod.lod = 1;
    const auto keyOf = [&](usize allocation) noexcept {
        return scene.instances[scene.allocations[allocation].instance].key;
    };
    // 시작하기 전에는 보내지 않는다.
    const LightBakeKey objects[] = {keyOf(4), LightBakeKey{1, 1}, keyOf(2), keyOf(0)};
    CHECK(rig.feed.SetPriority(Span<const LightBakeKey>(objects)));
    rig.Begin();
    REQUIRE(rig.desc.control != nullptr);
    CHECK(rig.TakePriority().IsEmpty());
    REQUIRE(rig.feed.SetPriority(Span<const LightBakeKey>(objects)));
    CHECK(rig.TakePriority().View() == "4 2 3 0");

    Array<LightBakeKey> many(rig.scene.env.allocator);
    for (uint32 index = 0; index < 200; ++index) {
        REQUIRE(many.TryPushBack(keyOf(2)));
    }

    REQUIRE(rig.feed.SetPriority(many.View()));
    Array<uint32> numbers(rig.scene.env.allocator);
    REQUIRE(ignis::ParseBakePriority(rig.TakePriority().View(), numbers));
    CHECK(numbers.Size() == 256);
    REQUIRE(rig.feed.SetPriority({}));
    CHECK(rig.TakePriority().IsEmpty());
}

// 그림이 상한을 넘거나 World에 등록부가 없으면 미리보기 없이 굽는다.
TEST(BakePreviewFeed_StartsOnlyWithinLimits) {
    test::config::ConfigFixture settings{test::config::DevelopmentRules()};
    config::ConfigContext& context = settings.Context();
    REQUIRE(
        (RegisterWorldIntegrationSettings(context) && context.Sync() && context.CompleteStartup()));
    REQUIRE(context.ExecuteConsoleLine("render.lightmap_preview.max_mib 1", {}));
    REQUIRE(context.Sync());
    FeedRig rig("BakePreviewFeedLimit");
    REQUIRE(rig.Prepare(HugeResolution));
    rig.Begin();
    CHECK((rig.State() == LightBakePreviewState::Stopped &&
           rig.feed.Status().error == ErrorCode::CapacityExceeded));
    CHECK((rig.scene.Preview() == nullptr && !rig.desc.preview && rig.desc.extension == nullptr));

    SessionScene plain("BakePreviewFeedPlain");
    REQUIRE(plain.ready);
    BakePreviewFeed feed;
    bake_preview::PreparedBakePreview prepared;
    PrepareBakePreview(rig.extracted, 0, rig.cancel.Token(), prepared);
    feed.Begin(plain.GetWorld(), rig.extracted, rig.revision, rig.folder.Out(), Move(prepared),
               rig.cancel);
    CHECK((feed.Status().state == LightBakePreviewState::Stopped &&
           feed.Status().error == ErrorCode::NotFound));
}

} // namespace rocks::bake_preview_feed_tests_file

#endif
