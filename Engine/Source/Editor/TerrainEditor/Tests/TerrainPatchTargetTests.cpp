// 텍스처 패치가 render target을 읽는 시험이다(Docs/Design/Terrain 17.10.5절 — 에디터 데이터 빌드):
// 채널의 값, 읽는 때, 다시 병합하는 때, 내부 데이터로 담기, 놓기.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Float16.h>
#include <Platform/PlatformMath.h>
#include <Terrain/Patches/TerrainPatchData.h>
#include <TerrainEditor/TerrainEditorPatchImages.h>
#include <TestSupport/Test.h>
#include <Texture/RenderTargetTexture.generated.h>

#include "../Private/RenderTargets/TerrainPatchTargets.h"
#include "TerrainEditorTexturePatchTestSupport.h"
#include "TerrainTargetMemoryStore.h"

namespace rocks::test::terrain_editor::patch_target_tests_file {

using namespace texture_patch_support;
using graphics::PixelFormat;
using target_support::MemoryTarget;
using target_support::MemoryTargetStore;

namespace {

constexpr StringView PatchTargetPath = "/Game/Terrain/RT_Patch";
constexpr AssetId PatchTargetId{Guid{0x7061746368727431ull, 1}};
constexpr AssetId OtherPatchTargetId{Guid{0x7061746368727431ull, 2}};

// 2 × 1 render target 하나와 그것을 읽는 쪽이다.
struct PatchTargetRig {
    PatchTargetRig() noexcept {
        store.Add(PatchTargetId, PixelFormat::RGBA8Unorm, 2, 1);
        store.Find(PatchTargetId)->shape.isWritten = false;
    }

    // 누가 그리고 쓰기를 끝냈다.
    template <class T>
    void Draw(Span<const T> values) noexcept {
        MemoryTarget& target = *store.Find(PatchTargetId);
        const Span<const uint8> bytes(reinterpret_cast<const uint8*>(values.Data()),
                                      values.Size() * sizeof(T));
        target.bytes.Clear();
        CHECK(target.bytes.TryAppend(bytes));
        target.shape.isWritten = true;
        ++target.shape.contentRevision;
    }

    void Reshape(PixelFormat format) noexcept {
        MemoryTarget& target = *store.Find(PatchTargetId);
        target.shape.format = format;
        target.shape.isWritten = false;
        ++target.shape.version;
    }

    ErrorCode Error() noexcept {
        auto described = targets.Describe(PatchTargetId);
        return described ? ErrorCode::None : described.Error();
    }

    ContentHash State() noexcept {
        auto described = targets.Describe(PatchTargetId);
        CHECK(described);
        return described ? described.Value().state : ContentHash{};
    }

    // 두 텍셀의 channel이 first와 second인지다.
    bool Has(TerrainPatchImageChannel channel, float first, float second) noexcept {
        auto image = targets.Decode(PatchTargetId, channel);
        return image && image.Value()->size == IntVec2(2, 1) && image.Value()->values.Size() == 2 &&
               PatchValueNear(image.Value()->values[0], first) &&
               PatchValueNear(image.Value()->values[1], second);
    }

    MemoryTargetStore store;
    TerrainPatchTargets targets{store};
};

} // namespace

// 채널의 값은 텍스처 에셋과 같다: 회색 형식은 세 색이 같고, 없는 alpha는 1이고, sRGB는 풀고,
// 유한하지 않은 값은 0이다. packed 높이는 RGBA8에서만 읽는다.
TEST(TerrainEditor_PatchTargetChannels) {
    using Channel = TerrainPatchImageChannel;
    PatchTargetRig rig;
    CHECK(rig.Error() == ErrorCode::NotReady);
    const uint8 colors[] = {51, 102, 153, 204, 255, 0, 128, 64};
    rig.Draw<uint8>(colors);
    CHECK(!rig.targets.Update());
    CHECK(rig.targets.Update());
    REQUIRE(rig.Error() == ErrorCode::None);
    CHECK(rig.targets.Describe(PatchTargetId).Value().size == IntVec2(2, 1));
    CHECK(rig.Has(Channel::Red, 0.2f, 1.0f) && rig.Has(Channel::Green, 0.4f, 0.0f));
    CHECK(rig.Has(Channel::Blue, 0.6f, 128.0f / 255.0f));
    CHECK(rig.Has(Channel::Alpha, 0.8f, 64.0f / 255.0f));
    CHECK(rig.Has(Channel::Luminance, LinearColor(0.2f, 0.4f, 0.6f, 1.0f).Luminance(),
                  LinearColor(1.0f, 0.0f, 128.0f / 255.0f, 1.0f).Luminance()));
    CHECK(rig.Has(Channel::PackedHeight, 51.0f * 256.0f + 102.0f, 255.0f * 256.0f));

    const auto redraw = [&rig](PixelFormat format, auto values) noexcept {
        rig.Reshape(format);
        rig.Draw(values);
        (void)rig.targets.Update();
        (void)rig.targets.Update();
    };
    const uint8 srgb[] = {188, 0, 0, 128, 255, 0, 0, 255};
    redraw(PixelFormat::RGBA8UnormSrgb, Span<const uint8>(srgb));
    CHECK(rig.Has(Channel::Red, LinearColor::FromSRGB(Color(188, 0, 0, 128)).r, 1.0f));
    CHECK(rig.Has(Channel::Alpha, 128.0f / 255.0f, 1.0f));
    CHECK(rig.targets.Decode(PatchTargetId, Channel::PackedHeight).Error() ==
          ErrorCode::Unsupported);

    const float heights[] = {-12.5f, platform::PlatformMath::Infinity<float>()};
    redraw(PixelFormat::R32Float, Span<const float>(heights));
    CHECK(rig.Has(Channel::Red, -12.5f, 0.0f) && rig.Has(Channel::Blue, -12.5f, 0.0f));
    CHECK(rig.Has(Channel::Luminance, -12.5f, 0.0f) && rig.Has(Channel::Alpha, 1.0f, 1.0f));

    const uint8 pairs[] = {51, 102, 153, 204};
    redraw(PixelFormat::RG8Unorm, Span<const uint8>(pairs));
    CHECK(rig.Has(Channel::Red, 0.2f, 0.6f) && rig.Has(Channel::Green, 0.4f, 0.8f));
    CHECK(rig.Has(Channel::Blue, 0.0f, 0.0f) && rig.Has(Channel::Alpha, 1.0f, 1.0f));

    const int32 integers[] = {1, 2};
    redraw(PixelFormat::R32Sint, Span<const int32>(integers));
    CHECK(rig.targets.Decode(PatchTargetId, Channel::Red).Error() == ErrorCode::Unsupported);
}

// 그린 때마다 한 번 읽는다. 같은 그림이면 상태가 그대로다.
TEST(TerrainEditor_PatchTargetReadsEachDrawing) {
    PatchTargetRig rig;
    CHECK(!rig.targets.Update() && rig.store.lastNumber == 0);
    // 처음 묻기 전에는 잡지 않는다.
    CHECK(rig.store.Users() == 0 && rig.targets.Count() == 0);
    CHECK(rig.Error() == ErrorCode::NotReady && rig.targets.IsPending(PatchTargetId));
    CHECK(rig.targets.IsBusy());
    CHECK(rig.targets.Update());
    CHECK(rig.store.Users() == 1);
    // 아무도 그리지 않았다. 기다릴 것이 없다.
    CHECK(rig.Error() == ErrorCode::NotFound && !rig.targets.IsPending(PatchTargetId));
    CHECK(!rig.targets.IsBusy() && !rig.targets.Update());

    const uint8 first[] = {1, 2, 3, 4, 5, 6, 7, 8};
    const uint8 second[] = {8, 7, 6, 5, 4, 3, 2, 1};
    rig.store.readFrames = 2;
    rig.Draw<uint8>(first);
    CHECK(rig.targets.Update());
    CHECK(rig.Error() == ErrorCode::NotReady && rig.targets.IsBusy());
    CHECK(!rig.targets.Update() && !rig.targets.Update());
    CHECK(rig.targets.Update());
    REQUIRE(rig.Error() == ErrorCode::None);
    CHECK(!rig.targets.IsBusy() && !rig.targets.Update() && rig.store.lastNumber == 1);

    // 읽는 동안에는 앞 값을 준다. 그동안 다시 그린 것은 끝난 뒤에 한 번 더 읽는다.
    const ContentHash old = rig.State();
    rig.store.readFrames = 1;
    rig.Draw<uint8>(second);
    CHECK(!rig.targets.Update());
    CHECK(rig.State() == old && rig.targets.IsBusy());
    rig.Draw<uint8>(first);
    rig.Draw<uint8>(second);
    CHECK(!rig.targets.Update() && rig.store.lastNumber == 2);
    CHECK(rig.targets.Update());
    const ContentHash now = rig.State();
    CHECK(now != old && rig.store.lastNumber == 3);
    CHECK(!rig.targets.Update());
    CHECK(rig.State() == now && !rig.targets.IsBusy());

    // 같은 그림을 다시 그렸다.
    rig.Draw<uint8>(second);
    CHECK(!rig.targets.Update() && !rig.targets.Update());
    CHECK(rig.store.lastNumber == 4 && rig.State() == now);
}

// 모양을 바꾸면 내용이 사라진다. 읽던 것은 버린다. 실패는 다음에 그릴 때까지 간다.
TEST(TerrainEditor_PatchTargetLosesContents) {
    PatchTargetRig rig;
    const uint8 values[] = {1, 2, 3, 4, 5, 6, 7, 8};
    rig.Draw<uint8>(values);
    CHECK(rig.Error() == ErrorCode::NotReady);
    // 처음부터 그려져 있으면 그린 적이 없다고 하지 않는다.
    CHECK(!rig.targets.Update());
    CHECK(rig.targets.Update());
    REQUIRE(rig.Error() == ErrorCode::None);
    const ContentHash state = rig.State();

    rig.Draw<uint8>(values);
    CHECK(!rig.targets.Update());
    rig.store.readFrames = 1;
    rig.Reshape(PixelFormat::RGBA8Unorm);
    CHECK(rig.targets.Update());
    CHECK(rig.Error() == ErrorCode::NotFound && rig.store.cancels == 1);
    CHECK(rig.targets.Decode(PatchTargetId, TerrainPatchImageChannel::Red).Error() ==
          ErrorCode::NotFound);
    rig.store.readFrames = 0;

    // 새 텍스처에 다시 그렸다.
    rig.Draw<uint8>(values);
    CHECK(rig.targets.Update() && rig.targets.Update());
    CHECK(rig.State() == state);

    rig.store.readError = ErrorCode::OutOfMemory;
    rig.Draw<uint8>(values);
    CHECK(!rig.targets.Update());
    CHECK(rig.targets.Update());
    CHECK(rig.Error() == ErrorCode::OutOfMemory && !rig.targets.IsBusy());
    rig.store.readError.Reset();
    CHECK(!rig.targets.Update());
    rig.Draw<uint8>(values);
    CHECK(rig.targets.Update() && rig.targets.Update());
    CHECK(rig.State() == state);

    // 텍스처를 다시 만드는 동안에는 쥔 내용을 쓴다. 그릴 준비가 없으면 프레임을 잇지 않는다.
    rig.store.loadFrames = 1;
    CHECK(!rig.targets.Update() && rig.State() == state);
    rig.Draw<uint8>(values);
    CHECK(!rig.targets.Update() && rig.targets.IsBusy());
    rig.store.isReady = false;
    CHECK(!rig.targets.IsBusy() && !rig.targets.Update());
    rig.store.isReady = true;
    rig.targets.Clear();
    CHECK(rig.store.Users() == 0 && !rig.store.pending && rig.targets.Count() == 0);
}

// 다시 모으는 동안 묻지 않은 것을 놓는다. 없는 에셋은 에셋이 바뀔 때까지 다시 잡지 않는다.
TEST(TerrainEditor_PatchTargetReleasesUnused) {
    PatchTargetRig rig;
    CHECK(rig.Error() == ErrorCode::NotReady);
    CHECK(rig.targets.Describe(OtherPatchTargetId).Error() == ErrorCode::NotReady);
    CHECK(rig.targets.Update());
    CHECK(rig.targets.Describe(OtherPatchTargetId).Error() == ErrorCode::NotFound);
    CHECK(!rig.targets.Update());
    rig.store.Add(OtherPatchTargetId, PixelFormat::RGBA8Unorm, 1, 1);
    CHECK(!rig.targets.Update() && rig.store.Users() == 1);
    rig.targets.RetryFailed();
    CHECK(rig.targets.IsPending(OtherPatchTargetId) && !rig.targets.IsPending(PatchTargetId));
    CHECK(!rig.targets.Update());
    CHECK(rig.store.Users() == 2 && rig.store.pending);

    rig.targets.BeginReview();
    CHECK(rig.Error() == ErrorCode::NotFound);
    rig.targets.EndReview();
    CHECK(rig.targets.Count() == 1 && rig.store.Users() == 1 && !rig.store.pending);
    rig.targets.BeginReview();
    // 끝내지 못한 다시 모으기는 놓지 않는다.
    CHECK(rig.targets.Count() == 1);
    rig.targets.BeginReview();
    rig.targets.EndReview();
    CHECK(rig.targets.Count() == 0 && rig.store.Users() == 0);
}

namespace {

// render target으로 높이를 정한 패치가 있는 열린 레벨이다.
struct PatchTargetLevel : TexturePatchLevel {
    using TexturePatchLevel::TexturePatchLevel;

    // 204인 텍스처로 병합한 뒤 그 자리에 render target을 고른다.
    bool StartTarget(AssetEnv& env) noexcept {
        if (!Start(env, 204)) {
            return false;
        }

        store.Add(PatchTargetId, PixelFormat::R8Unorm, PatchLevelSize.x, PatchLevelSize.y);
        store.Find(PatchTargetId)->shape.isWritten = false;
        setup.service.PatchImages().SetTargets(&targets);
        auto path = ParseLogicalPath(setup.level.allocator, PatchTargetPath);
        auto scope = setup.level.base.session.BeginWrite();
        return path && scope &&
               setup.Packages().Create(path.Value(), GeneratedType<RenderTargetTexture2D>::Id(),
                                       PatchTargetId);
    }

    void Choose(const AssetId& texture) noexcept {
        Edit([&texture](TerrainTexturePatch& value) noexcept {
            CHECK(value.SetHeightTexture(PatchTextureRef(texture)));
        });
    }

    template <class Change>
    void Edit(const Change& change) noexcept {
        auto unrecorded = setup.History().BeginUnrecorded();
        REQUIRE(unrecorded);
        CHECK(setup.GetWorld().With<TerrainTexturePatch>(patch, change));
    }

    void Draw(uint8 value) noexcept {
        MemoryTarget& target = *store.Find(PatchTargetId);
        for (uint8& texel : target.bytes) {
            texel = value;
        }

        target.shape.isWritten = true;
        ++target.shape.contentRevision;
    }

    // 셸의 프레임과 편집 World의 Tick이다.
    void Frame() noexcept {
        if (targets.Update()) {
            setup.service.PatchImages().TargetsChanged();
        }

        setup.services.Tick();
    }

    void Frames(int32 count) noexcept {
        for (int32 index = 0; index < count; ++index) {
            Frame();
        }
    }

    ~PatchTargetLevel() {
        setup.service.PatchImages().SetTargets(nullptr);
    }

    MemoryTargetStore store;
    TerrainPatchTargets targets{store};
};

} // namespace

// 그린 것이 지형에 닿는다. 그리기 전에는 앞의 모양이 남고 한 번 알린다. 같은 그림이면 병합하지
// 않는다. 내부 데이터로 바꾸면 그 내용이 담기고 render target을 놓는다.
TEST(TerrainEditor_PatchFollowsRenderTarget) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PatchTargetLevel scene(env);
    REQUIRE(scene.StartTarget(env));
    const uint32 warnings = scene.setup.EditorWarnings();
    scene.Choose(PatchTargetId);
    scene.setup.services.Tick();
    // 읽는 중이라 알리지 않는다.
    CHECK(scene.HasHeight(204) && scene.setup.EditorWarnings() == warnings);
    scene.Frames(3);
    CHECK(scene.HasHeight(204) && scene.setup.EditorWarnings() == warnings + 1);
    CHECK(scene.store.Users() == 1);

    scene.Draw(51);
    scene.Frames(2);
    CHECK(!scene.setup.HasMerge() && scene.HasHeight(51));
    REQUIRE(scene.setup.level.SaveSettled());
    CHECK(!scene.setup.LevelDirty());
    scene.Draw(51);
    scene.Frames(3);
    CHECK(scene.HasHeight(51) && !scene.setup.LevelDirty());
    scene.Draw(153);
    scene.Frames(2);
    CHECK(scene.HasHeight(153) && scene.setup.LevelDirty());

    // 내용이 사라져도 땅은 그대로다.
    scene.store.Find(PatchTargetId)->shape.isWritten = false;
    ++scene.store.Find(PatchTargetId)->shape.version;
    scene.Frames(3);
    CHECK(scene.HasHeight(153));
    scene.Draw(102);
    scene.Frames(2);
    CHECK(scene.HasHeight(102));

    scene.Edit([](TerrainTexturePatch& value) noexcept {
        CHECK(value.SetHeightSource(TerrainPatchSourceKind::Internal));
        CHECK(value.HeightTexture().asset.IsNull());
    });
    scene.Frames(2);
    CHECK(scene.HasHeight(102));
    CHECK(scene.targets.Count() == 0 && scene.store.Users() == 0);
    CHECK(scene.setup.EditorErrors() == 0);
}

// 읽는 곳이 없으면(화면 없는 명령줄) 저장된 땅을 그대로 두고 알린다.
TEST(TerrainEditor_PatchKeepsUnreadableRenderTarget) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PatchTargetLevel scene(env);
    REQUIRE(scene.StartTarget(env));
    scene.setup.service.PatchImages().SetTargets(nullptr);
    CHECK(scene.setup.service.PatchImages().Describe(PatchTargetId).Error() ==
          ErrorCode::Unsupported);
    const uint32 warnings = scene.setup.EditorWarnings();
    scene.Choose(PatchTargetId);
    scene.setup.services.Tick();
    scene.setup.services.Tick();
    CHECK(scene.HasHeight(204) && scene.setup.EditorWarnings() == warnings + 1);
}

} // namespace rocks::test::terrain_editor::patch_target_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
