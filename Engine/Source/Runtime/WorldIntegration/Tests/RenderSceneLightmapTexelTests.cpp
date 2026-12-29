#include "RenderSceneTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

// 보기 모드 LightmapTexels의 상태 목록을 렌더 장면에 싣는 시험이다(Docs/Design/Ignis 14.19.6절):
// 묶기, 쓰는 atlas만 싣기, atlas가 드나들 때, 거부된 packet, 연결을 다시 붙일 때, World 둘.
using namespace rocks;
namespace render_scene_lightmap_texel_tests {

using namespace rocks::test::render_scene_test_support;
using render::RenderLightmapTexelMark;

constexpr uint64 HighId = 0x71;
constexpr uint64 LowId = 0x72;
constexpr uint64 OtherId = 0x73;
constexpr uint32 Width = 5;
constexpr uint32 Height = 2;
constexpr usize TexelCount = usize{Width} * Height;

constexpr AssetId TextureId(uint64 low) noexcept {
    constexpr uint64 High = 0x544558454c000000ull;
    return AssetId{Guid{High, low}};
}

RenderLightmapAtlasKey KeyOf(uint64 coefficients) noexcept {
    RenderLightmapAtlasKey key;
    key.coefficients = TextureId(coefficients);
    return key;
}

struct TexelRig {
    bool Begin() noexcept {
        return rig.Begin() && rig.AttachSecondWorld() && rig.Frame(frame) && Commit(true);
    }

    bool Commit(bool accepted) noexcept {
        rig.connection->Commit(accepted);
        return true;
    }

    // scene에 실은 목록이다. 싣지 않았으면 null이다.
    const render::SceneChangeList* Sent(const RenderSceneSubsystem& scene) const noexcept {
        for (const render::RendererFramePacket& packet : frame.packets) {
            if (packet.scene == scene.SceneId() && packet.changes.lightmapTexelMarksChanged) {
                return &packet.changes;
            }
        }

        return nullptr;
    }

    // 한 프레임을 돌리고 첫 World의 목록 크기를 준다. 싣지 않았으면 −1이다. 둘째 World에는 언제나
    // 싣지 않는다.
    int32 Send(bool accepted = true) noexcept {
        const bool built = rig.Frame(frame);
        CHECK(built);
        const render::SceneChangeList* sent = built ? Sent(*rig.scene) : nullptr;
        CHECK(Sent(*rig.secondScene) == nullptr);
        const int32 count =
            sent != nullptr ? static_cast<int32>(sent->lightmapTexelMarks.Size()) : -1;
        (void)Commit(accepted);
        return count;
    }

    SceneRig rig;
    RenderSceneFrame frame;
};

RenderLightmapTexelSource SourceOf(uint64 high, uint64 low, Span<const uint8> marks) noexcept {
    RenderLightmapTexelSource source;
    source.hqCoefficients = high != 0 ? TextureId(high) : AssetId{};
    source.lqCoefficients = low != 0 ? TextureId(low) : AssetId{};
    source.width = Width;
    source.height = Height;
    source.marks = marks;
    return source;
}

// 4 bit씩 낮은 쪽부터 묶고, 모르는 값은 Unknown이다. 렌더러의 atlas 번호를 붙인다.
TEST(WorldIntegration_LightmapTexelMarksArePacked) {
    TexelRig texels;
    REQUIRE(texels.Begin());
    auto atlas = texels.rig.connection->UseLightmapAtlas(KeyOf(HighId));
    REQUIRE(static_cast<bool>(atlas));
    CHECK(texels.Send() == -1);
    const uint8 marks[TexelCount] = {0, 1, 2, 3, 4, 5, 6, 200, 2, 3};
    const RenderLightmapTexelSource source = SourceOf(HighId, LowId, marks);
    REQUIRE(texels.rig.scene->SetLightmapTexelMarks({&source, 1}));
    REQUIRE(texels.rig.Frame(texels.frame));
    const render::SceneChangeList* sent = texels.Sent(*texels.rig.scene);
    REQUIRE((sent != nullptr && sent->lightmapTexelMarks.Size() == 1u));
    const render::RenderLightmapTexelMarks& packed = sent->lightmapTexelMarks[0];
    CHECK((packed.atlas == atlas.Value() && packed.width == Width && packed.height == Height));
    REQUIRE(packed.words.Size() == 2u);
    CHECK((packed.words[0] == 0x55543210u && packed.words[1] == 0x32u));
    (void)texels.Commit(true);
    CHECK(texels.Send() == -1);
    texels.rig.connection->UnuseLightmapAtlas(KeyOf(HighId));
}

// 틀린 목록은 통째로 거부하고 앞 목록을 둔다.
TEST(WorldIntegration_LightmapTexelMarksAreChecked) {
    TexelRig texels;
    REQUIRE(texels.Begin());
    REQUIRE(texels.rig.connection->UseLightmapAtlas(KeyOf(HighId)));
    const uint8 marks[TexelCount] = {};
    const RenderLightmapTexelSource good = SourceOf(HighId, 0, marks);
    REQUIRE(texels.rig.scene->SetLightmapTexelMarks({&good, 1}));
    CHECK(texels.Send() == 1);

    RenderLightmapTexelSource noTexture = good;
    noTexture.hqCoefficients = {};
    RenderLightmapTexelSource noSize = good;
    noSize.width = 0;
    noSize.marks = {};
    RenderLightmapTexelSource tooWide = good;
    tooWide.width = render::RenderLightmapTexelMaxSize + 1;
    RenderLightmapTexelSource tooFew = good;
    tooFew.marks = Span<const uint8>(marks, TexelCount - 1);
    for (const RenderLightmapTexelSource& wrong : {noTexture, noSize, tooWide, tooFew}) {
        const RenderLightmapTexelSource list[] = {good, wrong};
        CHECK(texels.rig.scene->SetLightmapTexelMarks(list).Error() == ErrorCode::InvalidArgument);
    }

    CHECK(texels.Send() == -1);
    texels.rig.connection->UnuseLightmapAtlas(KeyOf(HighId));
}

// 쓰는 atlas가 드나들면 목록을 다시 싣는다. 상태가 없는 atlas가 드나드는 것은 상관없다. 화면이
// 저품질 계수를 쓰면 그 텍스처로 찾는다.
TEST(WorldIntegration_LightmapTexelMarksFollowTheAtlases) {
    TexelRig texels;
    REQUIRE(texels.Begin());
    RenderSceneConnection& connection = *texels.rig.connection;
    uint8 marks[TexelCount] = {};
    marks[0] = static_cast<uint8>(RenderLightmapTexelMark::Valid);
    const RenderLightmapTexelSource source = SourceOf(HighId, LowId, marks);
    REQUIRE(texels.rig.scene->SetLightmapTexelMarks({&source, 1}));
    // 아직 쓰는 atlas가 없다.
    CHECK(texels.Send() == 0);
    CHECK(texels.Send() == -1);
    REQUIRE(connection.UseLightmapAtlas(KeyOf(OtherId)));
    CHECK(texels.Send() == -1);

    auto low = connection.UseLightmapAtlas(KeyOf(LowId));
    REQUIRE(static_cast<bool>(low));
    REQUIRE(texels.rig.Frame(texels.frame));
    const render::SceneChangeList* sent = texels.Sent(*texels.rig.scene);
    REQUIRE((sent != nullptr && sent->lightmapTexelMarks.Size() == 1u));
    CHECK(sent->lightmapTexelMarks[0].atlas == low.Value());
    // 거부된 packet의 목록은 다시 싣는다.
    (void)texels.Commit(false);
    CHECK(texels.Send(false) == 1);
    CHECK(texels.Send() == 1);
    CHECK(texels.Send() == -1);

    // 고품질과 저품질을 함께 쓰면 둘 다 같은 상태다.
    REQUIRE(connection.UseLightmapAtlas(KeyOf(HighId)));
    CHECK(texels.Send() == 2);
    connection.UnuseLightmapAtlas(KeyOf(HighId));
    CHECK(texels.Send() == 1);
    connection.UnuseLightmapAtlas(KeyOf(LowId));
    CHECK(texels.Send() == 0);
    connection.UnuseLightmapAtlas(KeyOf(OtherId));
    CHECK(texels.Send() == -1);
}

// 연결을 다시 붙이면 새 장면에 다시 싣는다. 비우면 빈 목록을 한 번 싣는다.
TEST(WorldIntegration_LightmapTexelMarksSurviveReattach) {
    TexelRig texels;
    REQUIRE(texels.Begin());
    RenderSceneSubsystem& scene = *texels.rig.scene;
    REQUIRE(texels.rig.connection->UseLightmapAtlas(KeyOf(HighId)));
    const uint8 marks[TexelCount] = {};
    const RenderLightmapTexelSource source = SourceOf(HighId, 0, marks);
    REQUIRE(scene.SetLightmapTexelMarks({&source, 1}));
    CHECK(texels.Send() == 1);
    REQUIRE(scene.AttachConnection(nullptr));
    REQUIRE(scene.AttachConnection(texels.rig.connection.Get()));
    CHECK(texels.Send() == 1);
    scene.ClearLightmapTexelMarks();
    scene.ClearLightmapTexelMarks();
    CHECK(texels.Send() == 0);
    CHECK(texels.Send() == -1);

    // 비어 있으면 다시 붙여도 싣지 않는다.
    REQUIRE(scene.AttachConnection(nullptr));
    REQUIRE(scene.AttachConnection(texels.rig.connection.Get()));
    CHECK(texels.Send() == -1);
    texels.rig.connection->UnuseLightmapAtlas(KeyOf(HighId));
}

} // namespace render_scene_lightmap_texel_tests
