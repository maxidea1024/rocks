#include "../../RenderBase/Tests/LogErrorCapture.h"
#include "RuntimeMaterialTestSupport.h"
#include "TextureRenderCacheRig.h"

#include <Base/InitializerList.h>
#include <RenderData/RenderTargetDraw.h>
#include <TestSupport/Test.h>
#include <Texture/RenderTargetTexture.h>
#include <World/Materials/RenderMaterialScene.h>
#include <WorldIntegration/Rendering/RenderTargetDrawing.h>
#include <WorldIntegration/Rendering/RenderTargetScene.h>
#include <WorldIntegration/Textures/TextureRenderCache.h>

// World의 창구로 머티리얼을 render target에 그리는 시험이다(Docs/Design/RenderTargetTexture 7.1절과
// 7.4절): packet에 싣기, 결과, 취소, 부른 때의 값, 자기를 읽는 머티리얼, 실패.
using namespace rocks;
using namespace rocks::asset_test;
using namespace rocks::texture_cache_test;
using namespace rocks::test::runtime_material_test_support;
using rocks::test::render_scene_test_support::FakeResources;
using rocks::test::render_scene_test_support::FlatAsset;
using rocks::test::render_scene_test_support::MaterialAsset;
using rocks::test::render_scene_test_support::SceneRig;

namespace render_target_drawing_tests_file {

constexpr uint64 TargetA = 41;
constexpr uint32 TargetWidth = 8;
constexpr uint32 TargetHeight = 4;
// 보내지 못했다는 답이다.
constexpr usize NotSent = 1000;

// 부른 done의 수와 마지막 결과다.
struct DoneLog {
    RenderTargetDrawDone Watch(Allocator& allocator) noexcept {
        auto made =
            RenderTargetDrawDone::TryCreate(allocator, [this](Result<void> result) noexcept {
                ++calls;
                error = result ? ErrorCode::None : result.Error();
            });
        CHECK(made);
        return made ? Move(made.Value()) : RenderTargetDrawDone{};
    }

    uint32 calls = 0;
    ErrorCode error = ErrorCode::None;
};

// 텍스처 캐시 하나와 장면 하나다. 장면이 먼저 닫힌다.
struct DrawRig {
    bool Begin(const RenderTargetTextureDesc& desc) noexcept {
        if (!parent.ready || !textures.ready || !textures.AddRenderTarget({TargetA}) ||
            !textures.Start()) {
            return false;
        }

        parent.Install(rig.resources);
        rig.resources.Ensure(ParentAsset).state = MaterialRenderState::Ready;
        rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
        rig.resources.targetCache = textures.cache.Get();
        if (!rig.Begin()) {
            return false;
        }

        auto made = Targets().Create(desc);
        target = made ? made.Value() : RuntimeRenderTargetId{};
        return made.IsOk() && Send() == 0;
    }

    bool Begin() noexcept {
        return Begin(Desc());
    }

    static RenderTargetTextureDesc Desc() noexcept {
        RenderTargetTextureDesc desc;
        desc.sizeX = TargetWidth;
        desc.sizeY = TargetHeight;
        desc.format = RenderTargetTextureFormat::RGBA16Float;
        return desc;
    }

    RenderTargetScene& Targets() noexcept {
        return rig.scene->RenderTargets();
    }

    // 한 프레임을 보내고 실린 요청 수를 돌려준다. 요청은 sent에 남는다.
    usize Send(bool accepted = true) noexcept {
        RenderSceneFrame frame;
        sent.Clear();
        if (!rig.Frame(frame) || frame.packets.Size() != 1 ||
            !sent.TryAppend(frame.packets[0].targetDraws.requests)) {
            return NotSent;
        }

        oldestLive = frame.packets[0].targetDraws.oldestLive;
        materialAdds += frame.packets[0].changes.materialAdds.Size();
        materialRemoves += frame.packets[0].changes.materialRemoves.Size();
        rig.connection->Commit(accepted);
        return sent.Size();
    }

    // 렌더 lane처럼 결과를 게시하고 호스트처럼 통지를 넘긴다.
    bool Answer(uint64 number, ErrorCode error = ErrorCode::None, bool isWritten = false) noexcept {
        return rig.lane
                   .PostReadbackResult(render::RenderBlob{}, render::EncodeRenderTargetDrawTag(
                                                                 {number, error, isWritten}))
                   .IsOk() &&
               PassNotices();
    }

    bool PassNotices() noexcept {
        Array<render::RenderNotice> notices(rig.allocator);
        if (!rig.lane.Notices().TakeAll(notices)) {
            return false;
        }

        rig.connection->DeliverResults(notices.View());
        return true;
    }

    // 요청 하나를 그리고 번호를 돌려준다(실패면 0).
    uint64 Draw(const SceneMaterialRef& material, DoneLog* done = nullptr) noexcept {
        auto drawn = Targets().DrawMaterial(target, material,
                                            done != nullptr ? done->Watch(rig.allocator)
                                                            : RenderTargetDrawDone{});
        return drawn ? drawn.Value() : 0;
    }

    uint64 ContentRevision() noexcept {
        TextureRenderInfo info;
        return textures.cache->Find(target, info) ? info.contentRevision : 0;
    }

    uint32 Users() noexcept {
        const RuntimeRenderTargetStore::Record* record = Targets().Store().Find(target);
        return record != nullptr ? record->users : 0;
    }

    TextureRenderCacheRig textures;
    SceneRig rig;
    ParentMaterial parent{rig.allocator};
    RuntimeRenderTargetId target;
    Array<render::RenderTargetDrawRequest> sent{rig.allocator};
    uint64 oldestLive = 0;
    usize materialAdds = 0;
    usize materialRemoves = 0;
};

// 머티리얼의 추가와 같은 packet에 부른 순서로 실리고, 결과가 오면 내용 번호가 오르고 done을 한 번
// 부른다. view가 없는 packet도 부른 때의 시간을 싣는다.
TEST(WorldIntegration_RenderTargetDrawGoesWithItsMaterial) {
    DrawRig rig;
    REQUIRE(rig.Begin());
    DoneLog done;
    const uint64 first = rig.Draw(MaterialAsset, &done);
    const uint64 second = rig.Draw(MaterialAsset, &done);
    REQUIRE((first != 0 && second > first));
    CHECK(rig.Users() == 3 && rig.Targets().Drawing().IsBusy());
    // 거부된 packet의 요청은 다시 간다.
    REQUIRE(rig.Send(false) == 2);
    REQUIRE(rig.Send() == 2);
    const render::RenderTargetDrawRequest request = rig.sent[0];
    CHECK(request.number == first && rig.sent[1].number == second && rig.oldestLive == first);
    CHECK(request.kind == render::RenderTargetDrawKind::Material && !request.generatesMips);
    CHECK(request.target.width == TargetWidth && request.target.height == TargetHeight);
    CHECK(request.target.format == graphics::PixelFormat::RGBA16Float);
    CHECK(request.target.mips == 1 && !request.target.texture.IsNull());
    CHECK(!request.material.IsNull() && request.material == rig.sent[1].material);
    CHECK(request.time > 0.0f && request.deltaTime > 0.0f);
    CHECK(rig.Send() == 0);

    const uint64 before = rig.ContentRevision();
    REQUIRE(rig.Answer(first));
    CHECK(done.calls == 1 && done.error == ErrorCode::None);
    CHECK(rig.ContentRevision() > before && rig.Users() == 2);
    // 같은 결과를 두 번 받아도 한 번이다.
    REQUIRE(rig.Answer(first));
    CHECK(done.calls == 1);
    REQUIRE(rig.Answer(second));
    CHECK(done.calls == 2 && rig.Users() == 1 && !rig.Targets().Drawing().IsBusy());

    const uint64 later = rig.Draw(MaterialAsset);
    REQUIRE((later != 0 && rig.Send() == 1));
    CHECK(rig.sent[0].time > request.time && rig.sent[0].material == request.material);
}

// 돌아온 요청은 뒤에 부른 것보다 먼저 다시 간다. 떠 있는 요청의 결과를 모두 기다린다.
TEST(WorldIntegration_RenderTargetDrawResendsInOrder) {
    DrawRig rig;
    REQUIRE(rig.Begin());
    const uint64 first = rig.Draw(MaterialAsset);
    REQUIRE(rig.Send() == 1);
    const uint64 second = rig.Draw(MaterialAsset);
    REQUIRE(rig.Send() == 1);
    CHECK(rig.oldestLive == first);
    REQUIRE(rig.Answer(first, ErrorCode::NotReady));
    const uint64 third = rig.Draw(MaterialAsset);
    CHECK(rig.Send() == 0);
    REQUIRE(rig.Answer(second, ErrorCode::NotReady));
    REQUIRE(rig.Send() == 3);
    CHECK(rig.sent[0].number == first && rig.sent[1].number == second);
    CHECK(rig.sent[2].number == third && rig.oldestLive == first);
}

// 끝나지 않은 그리기가 있으면 올리기는 Busy이고 지우기는 줄에 선다. 없으면 둘 다 바로 한다.
TEST(WorldIntegration_RenderTargetDrawKeepsWriteOrder) {
    DrawRig rig;
    REQUIRE(rig.Begin());
    const LinearColor red(1.0f, 0.0f, 0.0f, 1.0f);
    const uint8 pixel[8] = {};
    REQUIRE(rig.Targets().Clear(rig.target, red));
    REQUIRE(rig.Targets().Upload(rig.target, 0, {0, 0, 1, 1}, sizeof(pixel), pixel));
    CHECK(!rig.Targets().Drawing().IsBusy());

    const uint64 drawn = rig.Draw(MaterialAsset);
    CHECK(rig.Targets().Upload(rig.target, 0, {0, 0, 1, 1}, sizeof(pixel), pixel).Error() ==
          ErrorCode::Busy);
    REQUIRE(rig.Targets().Clear(rig.target, red));
    REQUIRE(rig.Send() == 2);
    const render::RenderTargetDrawRequest clear = rig.sent[1];
    CHECK(clear.kind == render::RenderTargetDrawKind::Clear && clear.number > drawn);
    CHECK(clear.color == red && clear.target.texture == rig.sent[0].target.texture);
    const uint64 before = rig.ContentRevision();
    REQUIRE((rig.Answer(drawn) && rig.Answer(clear.number)));
    // 줄에 선 지우기는 자기 쓰기를 스스로 마친다.
    CHECK(rig.ContentRevision() == before + 2 && rig.Users() == 1);
    CHECK(rig.Targets().Upload(rig.target, 0, {0, 0, 1, 1}, sizeof(pixel), pixel));
}

// 취소하면 done을 부르지 않는다. 이미 그렸으면 내용 번호는 오른다.
TEST(WorldIntegration_RenderTargetDrawCancel) {
    DrawRig rig;
    REQUIRE(rig.Begin());
    DoneLog done;
    const uint64 unsent = rig.Draw(MaterialAsset, &done);
    rig.Targets().CancelDraw(unsent);
    CHECK(rig.Send() == 0);
    REQUIRE(rig.PassNotices());
    CHECK(rig.Users() == 1);

    const uint64 drawn = rig.Draw(MaterialAsset, &done);
    const uint64 returned = rig.Draw(MaterialAsset, &done);
    REQUIRE(rig.Send() == 2);
    rig.Targets().CancelDraw(drawn);
    rig.Targets().CancelDraw(returned);
    const uint64 before = rig.ContentRevision();
    REQUIRE(rig.Answer(drawn));
    CHECK(rig.ContentRevision() == before + 1);
    REQUIRE(rig.Answer(returned, ErrorCode::NotReady));
    CHECK(rig.ContentRevision() == before + 1 && rig.Send() == 0);
    CHECK(done.calls == 0 && rig.Users() == 1);
}

// 통지를 잃은 그리기는 다시 보내지 않고 Destroyed로 끝낸다. 그렸을 수 있어 내용 번호가 오른다.
TEST(WorldIntegration_RenderTargetDrawLosesItsNotice) {
    LogErrorCapture logs("WorldIntegration.RenderTargets");
    REQUIRE(logs.started);
    DrawRig rig;
    REQUIRE(rig.Begin());
    DoneLog done;
    REQUIRE((rig.Draw(MaterialAsset, &done) != 0 && rig.Send() == 1));
    const uint64 before = rig.ContentRevision();
    rig.Targets().Drawing().LoseSent();
    REQUIRE(rig.PassNotices());
    CHECK(done.calls == 1 && done.error == ErrorCode::Destroyed);
    CHECK(rig.ContentRevision() == before + 1 && rig.Send() == 0 && logs.Errors() == 1);
}

// 그린 뒤에 실패하면(mip) 오류를 알리되 내용 번호는 오른다. 그리지 못했으면 그대로다.
TEST(WorldIntegration_RenderTargetDrawFailsAfterWriting) {
    DrawRig rig;
    REQUIRE(rig.Begin());
    DoneLog done;
    const uint64 written = rig.Draw(MaterialAsset, &done);
    const uint64 refused = rig.Draw(MaterialAsset, &done);
    REQUIRE(rig.Send() == 2);
    const uint64 before = rig.ContentRevision();
    REQUIRE(rig.Answer(written, ErrorCode::OutOfMemory, true));
    CHECK(done.calls == 1 && done.error == ErrorCode::OutOfMemory);
    CHECK(rig.ContentRevision() == before + 1);
    REQUIRE(rig.Answer(refused, ErrorCode::UnsupportedCapability));
    CHECK(done.calls == 2 && done.error == ErrorCode::UnsupportedCapability);
    CHECK(rig.ContentRevision() == before + 1 && rig.Users() == 1);
}

// 장치를 잃으면 결과가 오지 않는다. 보낸 요청과 기다리던 요청이 모두 Destroyed로 끝난다.
TEST(WorldIntegration_RenderTargetDrawLosesTheDevice) {
    DrawRig rig;
    REQUIRE(rig.Begin());
    DoneLog done;
    REQUIRE((rig.Draw(MaterialAsset, &done) != 0 && rig.Send() == 1));
    REQUIRE(rig.Draw(MaterialAsset, &done) != 0);
    CHECK(rig.rig.connection->HasRenderTargetDraws());
    rig.rig.device.InjectLost();
    REQUIRE(rig.PassNotices());
    CHECK(done.calls == 2 && done.error == ErrorCode::Destroyed);
    CHECK(rig.Users() == 1 && !rig.rig.connection->HasRenderTargetDraws());
    // 그 뒤에 부른 것도 끝난다.
    REQUIRE((rig.Draw(MaterialAsset, &done) != 0 && rig.PassNotices()));
    CHECK(done.calls == 3 && done.error == ErrorCode::Destroyed);
}

// 끝없이 기다리는 요청은 Warning을 한 번 남긴다. 준비되면 그린다.
TEST(WorldIntegration_RenderTargetDrawWarnsAboutLongWaits) {
    LogErrorCapture logs("WorldIntegration.RenderTargets");
    REQUIRE(logs.started);
    DrawRig rig;
    REQUIRE(rig.Begin());
    FakeResources::Entry& material = rig.rig.resources.Ensure(MaterialAsset);
    material.state = MaterialRenderState::Loading;
    REQUIRE(rig.Draw(MaterialAsset) != 0);
    for (uint32 frame = 0; frame < RenderTargetDrawing::WaitWarningFrames; ++frame) {
        REQUIRE(rig.PassNotices());
    }

    CHECK(logs.Warnings() == 0);
    for (uint32 frame = 0; frame < RenderTargetDrawing::WaitWarningFrames; ++frame) {
        REQUIRE(rig.PassNotices());
    }

    CHECK(logs.Warnings() == 1 && logs.Errors() == 0);
    material.state = MaterialRenderState::Ready;
    REQUIRE((rig.Send() == 1 && rig.Answer(rig.sent[0].number)));
    CHECK(!rig.Targets().Drawing().IsBusy() && logs.Warnings() == 1);
}

// 블렌드하며 그리지 못하는 형식은 부른 자리에서 안다. 지우기는 된다.
TEST(WorldIntegration_RenderTargetDrawNeedsBlending) {
    DrawRig rig;
    rig.textures.device.SetPixelFormatCaps(
        graphics::PixelFormatCaps::Sampled | graphics::PixelFormatCaps::Filterable |
        graphics::PixelFormatCaps::Mipmaps | graphics::PixelFormatCaps::RenderTarget);
    REQUIRE(rig.Begin());
    CHECK(rig.Targets().DrawMaterial(rig.target, MaterialAsset).Error() ==
          ErrorCode::UnsupportedCapability);
    CHECK(rig.Users() == 1 && !rig.Targets().Drawing().IsBusy());
    CHECK(rig.Targets().Clear(rig.target, LinearColor()));
}

// 보낸 뒤 모양을 바꾸면 그린 텍스처가 없어진다. 보내기 전이어도 같다.
TEST(WorldIntegration_RenderTargetDrawReshaped) {
    LogErrorCapture logs("WorldIntegration.RenderTargets");
    REQUIRE(logs.started);
    DrawRig rig;
    REQUIRE(rig.Begin());
    DoneLog done;
    const uint64 sent = rig.Draw(MaterialAsset, &done);
    REQUIRE(rig.Send() == 1);
    REQUIRE((rig.Draw(MaterialAsset, &done) != 0));
    RenderTargetShape shape = RenderTargetShapeOf(DrawRig::Desc());
    shape.sizeX = TargetWidth * 2;
    REQUIRE(rig.Targets().Reshape(rig.target, shape));
    CHECK(rig.Send() == 0);
    const uint64 before = rig.ContentRevision();
    REQUIRE(rig.Answer(sent));
    CHECK(done.calls == 2 && done.error == ErrorCode::StaleHandle);
    CHECK(rig.ContentRevision() == before);
    // 같은 실패는 한 번만 알린다.
    CHECK(logs.Errors() == 1);
    REQUIRE((rig.Draw(MaterialAsset, &done) != 0 && rig.Send() == 1));
    CHECK(rig.sent[0].target.width == TargetWidth * 2);
}

// 그린 직후 만든 쪽이 놓아도 끝날 때까지 대상이 산다. 연결을 떼면 남은 것을 Cancelled로 끝낸다.
TEST(WorldIntegration_RenderTargetDrawOwnsItsTarget) {
    DrawRig rig;
    REQUIRE(rig.Begin());
    DoneLog done;
    const uint64 drawn = rig.Draw(MaterialAsset, &done);
    REQUIRE((rig.Targets().Release(rig.target) && rig.Send() == 1));
    CHECK(rig.Targets().FindShape(rig.target));
    REQUIRE(rig.Answer(drawn));
    CHECK(done.calls == 1 && done.error == ErrorCode::None);
    CHECK(rig.Targets().FindShape(rig.target).Error() == ErrorCode::NotFound);

    auto made = rig.Targets().Create(DrawRig::Desc());
    REQUIRE(made);
    rig.target = made.Value();
    REQUIRE((rig.Draw(MaterialAsset, &done) != 0 && rig.Send() == 1));
    REQUIRE((rig.Draw(MaterialAsset, &done) != 0));
    REQUIRE(rig.rig.scene->AttachConnection(nullptr));
    CHECK(done.calls == 3 && done.error == ErrorCode::Cancelled && rig.Users() == 1);
    CHECK(rig.Draw(MaterialAsset, &done) == 0 && done.calls == 3);
}

// 부를 수 없는 인자는 부른 자리에서 안다. 요청은 남지 않는다.
TEST(WorldIntegration_RenderTargetDrawRejectsBadArguments) {
    DrawRig rig;
    REQUIRE(rig.Begin());
    RenderTargetScene& targets = rig.Targets();
    CHECK(targets.DrawMaterial(RenderTargetRef(), MaterialAsset).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(targets.DrawMaterial(rig.target, SceneMaterialRef()).Error() ==
          ErrorCode::InvalidArgument);
    const RuntimeRenderTargetId unknown{{5, 9}, targets.Store().StoreId()};
    CHECK(targets.DrawMaterial(unknown, MaterialAsset).Error() == ErrorCode::NotFound);

    RenderTargetTextureDesc cube = DrawRig::Desc();
    cube.sizeY = cube.sizeX;
    cube.dimension = TextureDimension::TextureCube;
    RenderTargetTextureDesc integer = DrawRig::Desc();
    integer.format = RenderTargetTextureFormat::R32Uint;
    auto cubeTarget = targets.Create(cube);
    auto integerTarget = targets.Create(integer);
    REQUIRE((cubeTarget && integerTarget));
    CHECK(targets.DrawMaterial(cubeTarget.Value(), MaterialAsset).Error() ==
          ErrorCode::TypeMismatch);
    CHECK(targets.DrawMaterial(integerTarget.Value(), MaterialAsset).Error() ==
          ErrorCode::Unsupported);
    CHECK(!targets.Drawing().IsBusy() && rig.Users() == 1 && rig.Send() == 0);

    RenderTargetScene detached(rig.rig.allocator);
    auto made = detached.Create(DrawRig::Desc());
    REQUIRE(made);
    CHECK(detached.DrawMaterial(made.Value(), MaterialAsset).Error() == ErrorCode::Unsupported);
}

// 아무도 쓰지 않던 에셋은 그리기가 읽기 시작하고, 읽는 동안 기다린다. 뒤에 부른 다른 대상의
// 그리기도 순서를 지켜 기다린다.
TEST(WorldIntegration_RenderTargetDrawWaitsForItsAsset) {
    DrawRig rig;
    REQUIRE(rig.Begin());
    DoneLog done;
    const AssetId asset = FixedId(TargetA);
    CHECK(rig.textures.cache->UsersOf(asset) == 0);
    auto waiting = rig.Targets().DrawMaterial(asset, MaterialAsset, done.Watch(rig.rig.allocator));
    REQUIRE(waiting);
    const uint64 next = rig.Draw(MaterialAsset, &done);
    CHECK((next != 0 && rig.Send() == 0));
    REQUIRE(rig.textures.RunFrame());
    REQUIRE(rig.Send() == 2);
    CHECK(rig.sent[0].number == waiting.Value() && rig.sent[1].number == next);
    CHECK(!(rig.sent[0].target.texture == rig.sent[1].target.texture));
    // 끝난 뒤에도 내용을 보려면 사용자가 있어야 한다.
    REQUIRE(rig.Targets().AddUser(asset));
    const uint64 before = rig.textures.InfoOf(TargetA).contentRevision;
    REQUIRE((rig.Answer(waiting.Value()) && rig.Answer(next)));
    CHECK(done.calls == 2 && done.error == ErrorCode::None);
    CHECK(rig.textures.InfoOf(TargetA).contentRevision == before + 1);
    CHECK(rig.textures.cache->UsersOf(asset) == 1);
    CHECK(rig.Targets().Release(asset));
    CHECK(rig.textures.cache->UsersOf(asset) == 0);
}

// 읽는 중인 에셋을 지우고 그리면 지우기도 버리지 않고 기다려 먼저 나간다.
TEST(WorldIntegration_RenderTargetClearWaitsForItsAsset) {
    DrawRig rig;
    REQUIRE(rig.Begin());
    const AssetId asset = FixedId(TargetA);
    const LinearColor blue(0.0f, 0.0f, 1.0f, 1.0f);
    REQUIRE(rig.Targets().AddUser(asset));
    REQUIRE(rig.Targets().Clear(asset, blue));
    CHECK(rig.Targets().FinishWrite(asset).Error() == ErrorCode::NotReady);
    // 캐시에는 장면이 한 사용자다.
    CHECK((rig.Targets().Drawing().IsBusy() && rig.textures.cache->UsersOf(asset) == 1));
    auto drawn = rig.Targets().DrawMaterial(asset, MaterialAsset);
    REQUIRE(drawn);
    CHECK(rig.Send() == 0);
    REQUIRE(rig.textures.RunFrame());
    REQUIRE(rig.Send() == 2);
    const render::RenderTargetDrawRequest clear = rig.sent[0];
    CHECK((clear.kind == render::RenderTargetDrawKind::Clear && clear.color == blue));
    CHECK((rig.sent[1].kind == render::RenderTargetDrawKind::Material &&
           rig.sent[1].number == drawn.Value()));
    CHECK(clear.target.texture == rig.sent[1].target.texture);
    const uint64 before = rig.textures.InfoOf(TargetA).contentRevision;
    REQUIRE((rig.Answer(clear.number) && rig.Answer(drawn.Value())));
    CHECK(rig.textures.InfoOf(TargetA).contentRevision == before + 2);
    CHECK(rig.textures.cache->UsersOf(asset) == 1);
    // 읽은 뒤에는 바로 지운다.
    REQUIRE(rig.Targets().Clear(asset, blue));
    CHECK(!rig.Targets().Drawing().IsBusy());
    CHECK(rig.Targets().Release(asset));
}

// 준비되지 않은 머티리얼은 기다리고, 실패한 머티리얼은 DependencyFailed로 끝난다.
TEST(WorldIntegration_RenderTargetDrawWaitsForItsMaterial) {
    DrawRig rig;
    REQUIRE(rig.Begin());
    DoneLog done;
    FakeResources::Entry& material = rig.rig.resources.Ensure(MaterialAsset);
    material.state = MaterialRenderState::Loading;
    REQUIRE((rig.Draw(MaterialAsset, &done) != 0));
    CHECK(rig.Send() == 0 && rig.Targets().Drawing().IsBusy());
    material.state = MaterialRenderState::Ready;
    REQUIRE(rig.Send() == 1);
    REQUIRE((rig.Answer(rig.sent[0].number) && done.error == ErrorCode::None));

    material.state = MaterialRenderState::Failed;
    REQUIRE((rig.Draw(MaterialAsset, &done) != 0));
    CHECK(rig.Send() == 0);
    REQUIRE(rig.PassNotices());
    CHECK(done.calls == 2 && done.error == ErrorCode::DependencyFailed);
}

// 한 틱에 값을 바꿔 가며 부르면 요청마다 부른 때의 값으로 그린다. 끝난 사본은 다시 쓴다.
TEST(WorldIntegration_RenderTargetDrawCapturesValues) {
    DrawRig rig;
    REQUIRE(rig.Begin());
    RenderMaterialScene* materials = rig.rig.world->GetRenderMaterialScene();
    auto made = materials->CreateRuntimeMaterial(ParentAsset);
    REQUIRE(made);
    const RuntimeMaterialId id = made.Value();
    const Name wetness = rig.parent.Named("Wetness").name;
    constexpr float Values[] = {0.125f, 0.75f};
    for (const float value : Values) {
        REQUIRE(materials->SetScalar(id, wetness, value));
        REQUIRE(rig.Draw(id) != 0);
    }

    REQUIRE(materials->SetScalar(id, wetness, 0.0f));
    RenderSceneFrame frame;
    REQUIRE((rig.rig.Frame(frame) && frame.packets.Size() == 1));
    const Span<const render::RenderTargetDrawRequest> requests =
        frame.packets[0].targetDraws.requests;
    REQUIRE(requests.Size() == 2);
    CHECK(!(requests[0].material == requests[1].material));
    for (usize index = 0; index < 2; ++index) {
        const render::RenderMaterialAdd* add = FindAdd(frame, requests[index].material);
        REQUIRE(add != nullptr);
        CHECK(add->desc.parameters[WetnessParameter].defaults[0] ==
              static_cast<double>(Values[index]));
    }

    const uint64 numbers[] = {requests[0].number, requests[1].number};
    const render::RenderMaterialId copies[] = {requests[0].material, requests[1].material};
    rig.rig.connection->Commit(true);
    REQUIRE((rig.Answer(numbers[0]) && rig.Answer(numbers[1])));

    // 원본을 놓아도 부른 요청은 그린다. 새 머티리얼을 더하지 않는다.
    const usize adds = rig.materialAdds;
    REQUIRE(materials->SetScalar(id, wetness, 0.5f));
    REQUIRE(rig.Draw(id) != 0);
    materials->ReleaseRuntimeMaterial(id);
    REQUIRE(rig.Send() == 1);
    CHECK((rig.sent[0].material == copies[0] || rig.sent[0].material == copies[1]));
    CHECK(rig.materialAdds == adds);
}

// 한 틱에 텍스처를 바꿔 가며 그리면 요청마다 부른 때의 텍스처로 그린다. 다시 쓰는 사본은 새
// 텍스처를 읽는 동안 앞 요청의 텍스처를 갖고 있으므로 기다린다. 읽지 못하면 옛 텍스처로 그리지 않고
// 끝낸다.
TEST(WorldIntegration_RenderTargetDrawCapturesTextures) {
    DrawRig rig;
    REQUIRE(rig.Begin());
    RenderMaterialScene* materials = rig.rig.world->GetRenderMaterialScene();
    auto made = materials->CreateRuntimeMaterial(ParentAsset);
    REQUIRE(made);
    const RuntimeMaterialId id = made.Value();
    const Name weights = rig.parent.Named("Weights").name;
    const AssetId textures[] = {FirstTexture, SecondTexture};
    for (const AssetId texture : textures) {
        FakeResources::Entry& entry = rig.rig.resources.Ensure(texture);
        entry.textureState = TextureRenderState::Ready;
        entry.dimension = graphics::TextureDimension::Texture2D;
        REQUIRE(materials->SetTexture(id, weights, texture));
        REQUIRE(rig.Draw(id) != 0);
    }

    RenderSceneFrame frame;
    REQUIRE((rig.rig.Frame(frame) && frame.packets.Size() == 1));
    const Span<const render::RenderTargetDrawRequest> requests =
        frame.packets[0].targetDraws.requests;
    REQUIRE(requests.Size() == 2);
    for (usize index = 0; index < 2; ++index) {
        const render::RenderMaterialAdd* add = FindAdd(frame, requests[index].material);
        REQUIRE(add != nullptr);
        const uint32 slot = add->desc.parameters[WeightsParameter].texture;
        REQUIRE(slot < add->desc.textures.Size());
        CHECK(add->desc.textures[slot].slot == rig.rig.resources.TextureSlot(textures[index]));
    }

    const uint64 numbers[] = {requests[0].number, requests[1].number};
    rig.rig.connection->Commit(true);
    REQUIRE((rig.Answer(numbers[0]) && rig.Answer(numbers[1])));

    DoneLog done;
    FakeResources::Entry& reloaded = rig.rig.resources.Ensure(SecondTexture);
    reloaded.textureState = TextureRenderState::Loading;
    REQUIRE(rig.Draw(id, &done) != 0);
    CHECK(rig.Send() == 0 && rig.Targets().Drawing().IsBusy());
    reloaded.textureState = TextureRenderState::Ready;
    REQUIRE((rig.Send() == 1 && rig.Answer(rig.sent[0].number)));
    CHECK(done.calls == 1 && done.error == ErrorCode::None);

    reloaded.textureState = TextureRenderState::Failed;
    REQUIRE(rig.Draw(id, &done) != 0);
    CHECK(rig.Send() == 0);
    REQUIRE(rig.PassNotices());
    CHECK(done.calls == 2 && done.error == ErrorCode::DependencyFailed);
}

// 그림이 남으므로 텍스처의 모든 mip을 요구하고 기다린다. 요구하지 않으면 끝없이 기다린다. 차례를
// 기다리는 요청의 텍스처도 함께 올린다. 큰 mip을 읽지 못하면 있는 mip으로 그린다.
TEST(WorldIntegration_RenderTargetDrawNeedsAllMips) {
    DrawRig rig;
    REQUIRE(rig.Begin());
    FakeResources& resources = rig.rig.resources;
    const AssetId assets[] = {FlatAsset, FirstTexture};
    const AssetId materials[] = {MaterialAsset, ParentAsset};
    render::RenderTextureRef slots[2];
    render::RenderMaterialDesc descs[2] = {resources.materialDesc, resources.materialDesc};
    for (usize index = 0; index < 2; ++index) {
        // 화면에 작게 보이는 물체처럼 꼬리만 올라와 있다.
        REQUIRE(resources.AcquireTexture(assets[index], TextureUserKind::Streamed));
        FakeResources::Entry& texture = resources.Ensure(assets[index]);
        texture.textureState = TextureRenderState::Ready;
        texture.dimension = graphics::TextureDimension::Texture2D;
        texture.textureTailOnly = true;
        slots[index] = {resources.TextureSlot(assets[index])};
        descs[index].textures = Span<const render::RenderTextureRef>(&slots[index], 1);
        FakeResources::Entry& material = resources.Ensure(materials[index]);
        material.desc = &descs[index];
        material.textures = Span<const AssetId>(&assets[index], 1);
    }

    const auto fullUsers = [&](usize index) noexcept {
        const FakeResources::Entry& texture = resources.Ensure(assets[index]);
        return texture.users - texture.streamedUsers;
    };
    REQUIRE(rig.Send() == 0);
    CHECK(fullUsers(0) == 0 && fullUsers(1) == 0);
    DoneLog done;
    const uint64 first = rig.Draw(MaterialAsset, &done);
    const uint64 second = rig.Draw(ParentAsset, &done);
    REQUIRE((first != 0 && second != 0));
    REQUIRE(rig.Targets().Clear(rig.target, LinearColor()));
    for (uint32 frame = 0; frame < 3; ++frame) {
        CHECK(rig.Send() == 0);
        CHECK(fullUsers(0) == 1 && fullUsers(1) == 1);
    }

    // 뒤의 것이 먼저 올라와도 차례를 지킨다.
    resources.Ensure(FirstTexture).textureTailOnly = false;
    CHECK(rig.Send() == 0);
    resources.Ensure(FirstTexture).textureTailOnly = true;
    resources.Ensure(FlatAsset).textureTailOnly = false;
    REQUIRE(rig.Send() == 1);
    CHECK(rig.sent[0].number == first);
    REQUIRE(rig.Answer(first));

    resources.Ensure(FirstTexture).textureTailFailed = true;
    REQUIRE(rig.Send() == 2);
    CHECK(rig.sent[0].number == second);
    CHECK(rig.sent[1].kind == render::RenderTargetDrawKind::Clear);
    REQUIRE((rig.Answer(second) && rig.Answer(rig.sent[1].number)));
    CHECK(done.calls == 2 && done.error == ErrorCode::None);
    CHECK(!rig.Targets().Drawing().IsBusy());
}

// 머티리얼에 없는 값의 Warning은 그릴 때마다 되풀이하지 않는다.
TEST(WorldIntegration_RenderTargetDrawReportsMissingValuesOnce) {
    LogErrorCapture logs("WorldIntegration.Materials");
    REQUIRE(logs.started);
    DrawRig rig;
    REQUIRE(rig.Begin());
    RenderMaterialScene* materials = rig.rig.world->GetRenderMaterialScene();
    // 부모를 읽는 동안에는 없는 이름도 받는다. 부모가 온 뒤에는 넣을 때 거절한다.
    rig.rig.resources.Ensure(ParentAsset).state = MaterialRenderState::Loading;
    auto made = materials->CreateRuntimeMaterial(ParentAsset);
    REQUIRE(made);
    REQUIRE(materials->SetScalar(made.Value(), rig.parent.Named("Missing").name, 1.0f));
    rig.rig.resources.Ensure(ParentAsset).state = MaterialRenderState::Ready;
    for (uint32 draw = 0; draw < 3; ++draw) {
        REQUIRE((rig.Draw(made.Value()) != 0 && rig.Send() == 1));
        REQUIRE(rig.Answer(rig.sent[0].number));
    }

    CHECK(logs.Warnings() == 1);
}

// 매 프레임 그리는 머티리얼은 렌더러에 남고, 오래 쓰지 않으면 내린다.
TEST(WorldIntegration_RenderTargetDrawReleasesIdleMaterials) {
    DrawRig rig;
    REQUIRE(rig.Begin());
    const usize start = rig.materialAdds;
    for (uint32 frame = 0; frame < 4; ++frame) {
        const uint64 drawn = rig.Draw(MaterialAsset);
        REQUIRE((drawn != 0 && rig.Send() == 1 && rig.Answer(drawn)));
    }

    CHECK(rig.materialAdds == start + 1 && rig.materialRemoves == 0);
    for (uint32 frame = 0; frame <= RenderTargetDrawing::MaterialIdleFrames; ++frame) {
        REQUIRE(rig.PassNotices());
    }

    CHECK(rig.Send() == 0 && rig.materialRemoves == 1);
}

// 그 render target을 읽는 머티리얼로 그리면 InvalidArgument다. 다른 render target을 읽는 것은 된다.
TEST(WorldIntegration_RenderTargetDrawRefusesToReadItself) {
    LogErrorCapture logs("WorldIntegration.RenderTargets");
    REQUIRE(logs.started);
    DrawRig rig;
    REQUIRE(rig.Begin());
    RenderMaterialScene* materials = rig.rig.world->GetRenderMaterialScene();
    auto made = materials->CreateRuntimeMaterial(ParentAsset);
    auto other = rig.Targets().Create(DrawRig::Desc());
    REQUIRE((made && other));
    const Name weights = rig.parent.Named("Weights").name;
    for (const RuntimeRenderTargetId id : {rig.target, other.Value()}) {
        FakeResources::Entry& entry = rig.rig.resources.Ensure(id);
        entry.textureState = TextureRenderState::Ready;
        entry.dimension = graphics::TextureDimension::Texture2D;
        entry.isRenderTarget = true;
    }

    DoneLog done;
    for (uint32 attempt = 1; attempt <= 2; ++attempt) {
        REQUIRE(materials->SetRenderTarget(made.Value(), weights, rig.target));
        REQUIRE(rig.Draw(made.Value(), &done) != 0);
        CHECK(rig.Send() == 0);
        REQUIRE(rig.PassNotices());
        CHECK(done.calls == attempt && done.error == ErrorCode::InvalidArgument);
    }

    CHECK(logs.Errors() == 1);
    REQUIRE(materials->SetRenderTarget(made.Value(), weights, other.Value()));
    // 끝난 요청의 사본은 값이 가리키던 대상을 잡지 않는다.
    CHECK(rig.Users() == 1);
    REQUIRE(rig.Draw(made.Value(), &done) != 0);
    CHECK(rig.Send() == 1);
}

// 런타임 가상 텍스처와 sparse volume texture slot의 번호는 다른 표의 것이라, 같은 번호의 칸에
// 대상이 있어도 대상을 읽는 것이 아니다.
TEST(WorldIntegration_RenderTargetDrawIgnoresOtherTables) {
    using material::MaterialTextureKind;
    for (const MaterialTextureKind kind :
         {MaterialTextureKind::Texture2D, MaterialTextureKind::SparseVolumeTexture,
          MaterialTextureKind::RuntimeVirtualTexture}) {
        DrawRig rig;
        // Weights를 읽는 slot은 없애고, 대상이 들어갈 칸의 번호를 바로 적은 slot을 둔다.
        REQUIRE(rig.parent.ready);
        rig.parent.artifacts[0].textures[0].source = material::MaterialTextureSource::Asset;
        rig.parent.artifacts[0].textures[0].kind = kind;
        rig.parent.artifacts[0].textures[0].parameter = material::NoMaterialReference;
        rig.parent.artifacts[0].textures[0].texture = ParentTextureCount;
        REQUIRE(rig.Begin());
        RenderMaterialScene* materials = rig.rig.world->GetRenderMaterialScene();
        auto made = materials->CreateRuntimeMaterial(ParentAsset);
        REQUIRE(made);
        FakeResources::Entry& entry = rig.rig.resources.Ensure(rig.target);
        entry.textureState = TextureRenderState::Ready;
        entry.dimension = graphics::TextureDimension::Texture2D;
        entry.isRenderTarget = true;
        REQUIRE(
            materials->SetRenderTarget(made.Value(), rig.parent.Named("Weights").name, rig.target));
        REQUIRE(rig.Draw(made.Value()) != 0);
        CHECK(rig.Send() == (kind == MaterialTextureKind::Texture2D ? 0u : 1u));
    }
}

// 에셋 대상도, 모양을 막 바꿔 handle이 달라진 대상도 자기를 읽는 것으로 본다.
TEST(WorldIntegration_RenderTargetDrawRefusesToReadItselfByIdentity) {
    DrawRig rig;
    REQUIRE(rig.Begin());
    RenderMaterialScene* materials = rig.rig.world->GetRenderMaterialScene();
    auto made = materials->CreateRuntimeMaterial(ParentAsset);
    REQUIRE(made);
    const Name weights = rig.parent.Named("Weights").name;
    const AssetId asset = FixedId(TargetA);
    for (const RenderTargetRef read : {RenderTargetRef(rig.target), RenderTargetRef(asset)}) {
        FakeResources::Entry& entry = rig.rig.resources.Ensure(read);
        entry.textureState = TextureRenderState::Ready;
        entry.dimension = graphics::TextureDimension::Texture2D;
        entry.isRenderTarget = true;
    }

    DoneLog done;
    REQUIRE(materials->SetTexture(made.Value(), weights, asset));
    REQUIRE(rig.Targets().DrawMaterial(asset, made.Value(), done.Watch(rig.rig.allocator)));
    REQUIRE((rig.Send() == 0 && rig.textures.RunFrame() && rig.Send() == 0));
    REQUIRE(rig.PassNotices());
    CHECK(done.calls == 1 && done.error == ErrorCode::InvalidArgument);

    REQUIRE(materials->SetRenderTarget(made.Value(), weights, rig.target));
    RenderTargetShape shape = RenderTargetShapeOf(DrawRig::Desc());
    shape.sizeX = TargetWidth * 2;
    REQUIRE(rig.Targets().Reshape(rig.target, shape));
    REQUIRE(rig.Draw(made.Value(), &done) != 0);
    CHECK(rig.Send() == 0);
    REQUIRE(rig.PassNotices());
    CHECK(done.calls == 2 && done.error == ErrorCode::InvalidArgument);
}

// done 안에서 다음 그림을 부를 수 있다.
TEST(WorldIntegration_RenderTargetDrawFromDone) {
    DrawRig rig;
    REQUIRE(rig.Begin());
    uint64 next = 0;
    auto done = RenderTargetDrawDone::TryCreate(rig.rig.allocator,
                                                [&rig, &next](Result<void> result) noexcept {
                                                    next = result ? rig.Draw(MaterialAsset) : 0;
                                                });
    REQUIRE(done);
    auto drawn = rig.Targets().DrawMaterial(rig.target, MaterialAsset, Move(done.Value()));
    REQUIRE((drawn && rig.Send() == 1 && rig.Answer(drawn.Value())));
    CHECK(next > drawn.Value());
    REQUIRE(rig.Send() == 1);
    CHECK(rig.sent[0].number == next);
}

// 자동 mip과 필터를 요청에 싣는다. 지우기는 모든 mip을 지우므로 만들지 않는다.
TEST(WorldIntegration_RenderTargetDrawAsksForMips) {
    RenderTargetTextureDesc desc = DrawRig::Desc();
    desc.autoGenerateMips = true;
    desc.mipsFilter = TextureFilter::Nearest;
    DrawRig rig;
    REQUIRE(rig.Begin(desc));
    REQUIRE((rig.Draw(MaterialAsset) != 0));
    REQUIRE(rig.Targets().Clear(rig.target, LinearColor()));
    REQUIRE(rig.Send() == 2);
    CHECK(rig.sent[0].generatesMips && rig.sent[0].nearestMips);
    CHECK(rig.sent[0].target.mips == 4 && !rig.sent[1].generatesMips);
}

// 연결 하나를 나누어 쓰는 두 World가 에셋 하나에 그린다. 결과는 부른 World로 간다.
TEST(WorldIntegration_RenderTargetDrawTwoWorlds) {
    DrawRig rig;
    REQUIRE((rig.Begin() && rig.rig.AttachSecondWorld()));
    const AssetId asset = FixedId(TargetA);
    DoneLog done[2];
    RenderTargetScene* scenes[] = {&rig.Targets(), &rig.rig.secondScene->RenderTargets()};
    uint64 numbers[2] = {};
    for (usize index = 0; index < 2; ++index) {
        auto drawn =
            scenes[index]->DrawMaterial(asset, MaterialAsset, done[index].Watch(rig.rig.allocator));
        REQUIRE(drawn);
        numbers[index] = drawn.Value();
    }

    CHECK(numbers[0] != numbers[1] && rig.textures.cache->UsersOf(asset) == 2);
    REQUIRE(rig.textures.RunFrame());
    RenderSceneFrame frame;
    REQUIRE((rig.rig.Frame(frame) && frame.packets.Size() == 2));
    for (const render::RendererFramePacket& packet : frame.packets) {
        CHECK(packet.targetDraws.requests.Size() == 1);
    }

    rig.rig.connection->Commit(true);
    REQUIRE(rig.Answer(numbers[1]));
    CHECK(done[0].calls == 0 && done[1].calls == 1);
    CHECK(rig.textures.cache->UsersOf(asset) == 1);
    REQUIRE(rig.Answer(numbers[0]));
    CHECK(done[0].calls == 1 && rig.textures.cache->UsersOf(asset) == 0);
}

} // namespace render_target_drawing_tests_file
