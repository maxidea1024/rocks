#include "SceneMeshTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <GraphicsTypes/VertexFormat.h>
#include <Platform/Memory.h>
#include <RenderData/RenderMeshDesc.h>

// 만든 뒤에 정점과 보이는 section을 바꾸는 시험이다(Docs/Design/DynamicMesh 4.4절): UV 채널 넷의
// 배치, 바뀐 범위, 올리는 버퍼 구간, packet에 싣는 bounds와 section, 거절과 실패 뒤 다시 보내기.
using namespace rocks;

namespace scene_mesh_update_tests_file {

using namespace rocks::test::scene_mesh_test_support;
using Op = render::testing::RecordingDevice::Op;

// UV 채널이 넷인 평면이다. 채널 c의 정점 v는 (c, v)다.
struct FourUvQuad {
    FourUvQuad() noexcept : quad(10.0f, 10.0f) {
        for (uint32 channel = 0; channel < SceneMeshDesc::MaxExtraUvs; ++channel) {
            for (uint32 vertex = 0; vertex < 4; ++vertex) {
                extra[channel][vertex] =
                    Vec2(static_cast<float>(channel + 1), static_cast<float>(vertex));
            }

            quad.desc.extraUvs[channel] = Span<const Vec2>(extra[channel]);
        }
    }

    Quad quad;
    Vec2 extra[SceneMeshDesc::MaxExtraUvs][4];
};

ErrorCode CreateError(const SceneMeshDesc& desc) noexcept {
    auto made = SceneMesh::TryCreate(desc);
    return made ? ErrorCode::None : made.Error();
}

// 채널 channel의 정점 vertex를 렌더 기술의 stream에서 읽는다.
Vec2 ReadUv(const SceneMesh& mesh, uint32 channel, uint32 vertex) noexcept {
    render::RenderVertexStreamDesc streams[SceneMesh::MaxStreams];
    const render::RenderMeshDesc desc =
        mesh.MakeRenderDesc(render::RenderBufferRef{SlotHandle{1, 1}}, streams);
    for (const render::RenderVertexStreamDesc& stream : desc.streams) {
        if (stream.location == render::RenderMeshFirstTexCoordLocation + channel / 2) {
            Vec2 uv;
            platform::MemoryCopy(&uv,
                                 mesh.BufferBytes().Data() + stream.offset +
                                     usize{stream.stride} * vertex + (channel % 2) * sizeof(Vec2),
                                 sizeof(uv));
            return uv;
        }
    }

    CHECK(false);
    return {};
}

Vec3 ReadPosition(const SceneMesh& mesh, uint32 vertex) noexcept {
    Vec3 position;
    platform::MemoryCopy(&position, mesh.BufferBytes().Data() + sizeof(Vec3) * vertex,
                         sizeof(position));
    return position;
}

TEST(WorldIntegration_SceneMeshLaysOutUpToFourUvs) {
    for (uint32 channels = 1; channels <= 4; ++channels) {
        FourUvQuad source;
        for (uint32 unused = channels - 1; unused < SceneMeshDesc::MaxExtraUvs; ++unused) {
            source.quad.desc.extraUvs[unused] = {};
        }

        auto made = SceneMesh::TryCreate(source.quad.desc);
        REQUIRE(made);
        const SceneMesh& mesh = *made.Value();
        render::RenderVertexStreamDesc streams[SceneMesh::MaxStreams];
        const render::RenderMeshDesc desc =
            mesh.MakeRenderDesc(render::RenderBufferRef{SlotHandle{1, 1}}, streams);
        CHECK(mesh.UvCount() == channels && desc.texCoordCount == channels);
        CHECK(desc.streams.Size() == (channels > 2 ? 6u : 5u));
        CHECK(desc.streams[3].format ==
              (channels == 1 ? graphics::VertexFormat::Float2 : graphics::VertexFormat::Float4));
        for (uint32 vertex = 0; vertex < 4; ++vertex) {
            CHECK(ReadUv(mesh, 0, vertex) == source.quad.vertices[vertex].uv);
            for (uint32 channel = 1; channel < channels; ++channel) {
                CHECK(ReadUv(mesh, channel, vertex) == source.extra[channel - 1][vertex]);
            }
        }

        // 구간은 겹치지 않고 index가 끝에 온다.
        CHECK(desc.indices.offset + 6 * sizeof(uint32) == mesh.BufferBytes().Size());
        CHECK(mesh.BufferBytes().Size() == 4 * (12 + 16 + 8 * channels + 4) + 6 * sizeof(uint32));
    }

    // 앞 채널을 비우거나 수가 다르거나 유한하지 않으면 만들지 않는다.
    FourUvQuad source;
    source.quad.desc.extraUvs[1] = {};
    CHECK(CreateError(source.quad.desc) == ErrorCode::InvalidArgument);
    source.quad.desc.extraUvs[1] = Span<const Vec2>(source.extra[1], 3);
    CHECK(CreateError(source.quad.desc) == ErrorCode::InvalidArgument);
    source.quad.desc.extraUvs[1] = Span<const Vec2>(source.extra[1]);
    source.extra[1][3].x = platform::BitCast<float>(0x7FC00000u);
    CHECK(CreateError(source.quad.desc) == ErrorCode::InvalidArgument);
    source.extra[1][3].x = 0.0f;
    CHECK(CreateError(source.quad.desc) == ErrorCode::None);
}

TEST(WorldIntegration_SceneMeshUpdatesVerticesInPlace) {
    FourUvQuad source;
    auto made = SceneMesh::TryCreate(source.quad.desc);
    REQUIRE(made);
    SceneMesh& mesh = *made.Value();
    const auto update = [&](uint32 first, uint32 count) noexcept {
        const Span<const Vec2> extra[] = {Span<const Vec2>(source.extra[0]).Slice(first, count),
                                          Span<const Vec2>(source.extra[1]).Slice(first, count),
                                          Span<const Vec2>(source.extra[2]).Slice(first, count)};
        const Span<const SceneMeshVertex> vertices(source.quad.vertices);
        return mesh.UpdateVertices(first, vertices.Slice(first, count), extra);
    };
    source.quad.vertices[2].position = Vec3(0.0f, 40.0f, 10.0f);
    source.extra[2][2] = Vec2(7.0f, 8.0f);
    REQUIRE(update(2, 1));
    CHECK(mesh.VertexRevision() == 1);
    CHECK(ReadPosition(mesh, 2) == source.quad.vertices[2].position);
    CHECK(ReadPosition(mesh, 1) == source.quad.vertices[1].position);
    CHECK(ReadUv(mesh, 3, 2) == Vec2(7.0f, 8.0f) && ReadUv(mesh, 3, 1) == Vec2(3.0f, 1.0f));
    CHECK(mesh.Bounds().box.max.y == 40.0);
    CHECK(mesh.RenderBounds().center == Vec3d(0.0, 20.0, 5.0));

    // 줄어들면 bounds도 줄어든다.
    source.quad.vertices[2].position = Vec3(0.0f, 10.0f, 10.0f);
    REQUIRE(update(1, 3));
    CHECK(mesh.Bounds().box.max.y == 10.0 && mesh.VertexRevision() == 2);

    // 거절하면 아무것도 바뀌지 않는다.
    const Span<const SceneMeshVertex> vertices(source.quad.vertices);
    CHECK(mesh.UpdateVertices(0, vertices).Error() == ErrorCode::InvalidArgument);
    source.quad.vertices[0].position.x = 5.0f;
    source.quad.vertices[3].normal = Vec3();
    CHECK(update(0, 4).Error() == ErrorCode::InvalidArgument);
    source.quad.vertices[3].normal = Vec3(1.0f, 0.0f, 0.0f);
    const Span<const Vec2> shorter[] = {Span<const Vec2>(source.extra[0]),
                                        Span<const Vec2>(source.extra[1]),
                                        Span<const Vec2>(source.extra[2], 3)};
    CHECK(mesh.UpdateVertices(0, vertices, shorter).Error() == ErrorCode::InvalidArgument);
    const Span<const Vec2> whole[] = {Span<const Vec2>(source.extra[0]),
                                      Span<const Vec2>(source.extra[1]),
                                      Span<const Vec2>(source.extra[2])};
    CHECK(mesh.UpdateVertices(1, vertices, whole).Error() == ErrorCode::InvalidArgument);
    CHECK(mesh.UpdateVertices(0xFFFFFFFFu, vertices, whole).Error() == ErrorCode::InvalidArgument);
    CHECK(mesh.UpdateVertices(4, {}));
    CHECK(mesh.VertexRevision() == 2 && ReadPosition(mesh, 0) == Vec3());
}

// 읽은 쪽이 알리기 전까지는 바뀐 범위를 모두 담고, 더 오래된 판이면 전체를 준다.
TEST(WorldIntegration_SceneMeshRemembersChangedVertices) {
    const Quad quad(10.0f, 10.0f);
    auto made = SceneMesh::TryCreate(quad.desc);
    REQUIRE(made);
    SceneMesh& mesh = *made.Value();
    const auto changed = [&](uint64 since, uint32 first, uint32 count) noexcept {
        const SceneMeshVertexRange range = mesh.VerticesChangedSince(since);
        return range.first == first && range.count == count;
    };
    const Span<const SceneMeshVertex> vertices(quad.vertices);
    CHECK(changed(0, 0, 0));
    REQUIRE(mesh.UpdateVertices(2, vertices.Slice(2, 1)));
    REQUIRE(mesh.UpdateVertices(1, vertices.Slice(1, 1)));
    CHECK(changed(0, 1, 2) && changed(1, 1, 2) && changed(2, 0, 0));
    mesh.AcknowledgeVertexChanges();
    CHECK(changed(2, 0, 0));
    REQUIRE(mesh.UpdateVertices(3, vertices.Slice(3, 1)));
    CHECK(changed(2, 3, 1));
    // 앞의 변경을 읽지 못한 쪽은 전체를 다시 읽는다.
    CHECK(changed(1, 0, 4) && changed(0, 0, 4));

    // 일부면 종류마다 한 구간이고, 전체면 정점 구간을 통째로 올린다.
    SceneMesh::ByteRange ranges[SceneMesh::MaxUpdateRanges];
    CHECK(mesh.UpdateByteRanges({}, ranges) == 0);
    REQUIRE(mesh.UpdateByteRanges({3, 1}, ranges) == 4);
    CHECK(ranges[0].offset == 36 && ranges[0].size == 12);
    CHECK(ranges[1].offset == 48 + 48 && ranges[1].size == 16);
    CHECK(ranges[2].offset == 48 + 64 + 24 && ranges[2].size == 8);
    CHECK(ranges[3].offset == 48 + 64 + 32 + 12 && ranges[3].size == 4);
    REQUIRE(mesh.UpdateByteRanges({0, 4}, ranges) == 1);
    CHECK(ranges[0].offset == 0 && ranges[0].size == 4 * 40);
}

TEST(WorldIntegration_SceneMeshHidesSections) {
    Quad quad(10.0f, 10.0f);
    const SceneMeshSection sections[] = {{0, 1}, {3, 0}, {3, 1}};
    quad.desc.sections = Span<const SceneMeshSection>(sections, 3);
    auto made = SceneMesh::TryCreate(quad.desc);
    REQUIRE(made);
    SceneMesh& mesh = *made.Value();
    // 삼각형이 없는 section은 늘 꺼져 있다. 그래서 처음부터 0이 아니다.
    const uint64 first = mesh.VisibilityRevision();
    CHECK(first != 0);
    CHECK(mesh.IsSectionVisible(0) && !mesh.IsSectionVisible(1) && mesh.IsSectionVisible(2));
    CHECK(!mesh.IsSectionVisible(3));
    CHECK(mesh.SetSectionVisible(3, false).Error() == ErrorCode::InvalidArgument);
    CHECK(mesh.SetSectionVisible(1, true) && mesh.SetSectionVisible(0, true));
    CHECK(mesh.VisibilityRevision() == first && !mesh.IsSectionVisible(1));
    CHECK(mesh.SetSectionVisible(0, false) && mesh.SetSectionVisible(0, false));
    CHECK(mesh.VisibilityRevision() == first + 1 && !mesh.IsSectionVisible(0));

    const Quad plain(10.0f, 10.0f);
    auto whole = SceneMesh::TryCreate(plain.desc);
    REQUIRE(whole);
    CHECK(whole.Value()->VisibilityRevision() == 0 && whole.Value()->IsSectionVisible(0));

    // 모두 비었으면 그릴 것이 없다.
    const SceneMeshSection empty[] = {{0, 0}, {6, 0}};
    quad.desc.sections = Span<const SceneMeshSection>(empty, 2);
    CHECK(CreateError(quad.desc) == ErrorCode::InvalidArgument);
}

// 정점을 바꾸면 인스턴스를 다시 만들지 않고, 바뀐 버퍼 구간을 올리고 bounds를 싣는다. 거절된
// packet의 bounds는 다시 실리고, 정점은 이미 올렸으므로 다시 올리지 않는다.
TEST(WorldIntegration_RenderSceneSendsChangedVertices) {
    RuntimeMeshScene scene;
    REQUIRE(scene.Begin());
    Quad quad(10.0f, 10.0f);
    auto made = SceneMesh::TryCreate(quad.desc);
    REQUIRE(made);
    const SharedPtr<SceneMesh> mesh = made.Value();
    REQUIRE(scene.SetMesh(mesh));
    const render::SceneChangeList* changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->adds.Size() == 1 && changes->boundsUpdates.IsEmpty());
    const render::RenderInstanceId instance = changes->adds[0].id;
    REQUIRE(Accept(scene.rig));
    CHECK(scene.rig.device.BufferUpdates().IsEmpty());

    // 바뀐 것이 없으면 아무것도 싣지 않는다.
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    CHECK(changes->boundsUpdates.IsEmpty() && changes->sectionStateUpdates.IsEmpty());
    REQUIRE(Accept(scene.rig));

    quad.vertices[2].position = Vec3(0.0f, 50.0f, 10.0f);
    const Span<const SceneMeshVertex> vertices(quad.vertices);
    REQUIRE(mesh->UpdateVertices(2, vertices.Slice(2, 1)));
    for (const bool accepted : {false, true}) {
        changes = scene.Build();
        REQUIRE(changes != nullptr);
        CHECK(changes->adds.IsEmpty() && changes->removes.IsEmpty() &&
              changes->meshAdds.IsEmpty() && changes->transforms.IsEmpty());
        REQUIRE(changes->boundsUpdates.Size() == 1);
        CHECK(changes->boundsUpdates[0].id == instance);
        CHECK(changes->boundsUpdates[0].localBounds.center == Vec3d(0.0, 25.0, 5.0));
        scene.rig.connection->Commit(accepted);
        REQUIRE(scene.rig.Settle());
        CHECK(scene.rig.device.BufferUpdates().Size() == 4);
    }

    changes = scene.Build();
    REQUIRE(changes != nullptr);
    CHECK(changes->boundsUpdates.IsEmpty());
    REQUIRE(Accept(scene.rig));

    SceneMesh::ByteRange ranges[SceneMesh::MaxUpdateRanges];
    REQUIRE(mesh->UpdateByteRanges({2, 1}, ranges) == 4);
    for (uint32 index = 0; index < 4; ++index) {
        const auto& sent = scene.rig.device.BufferUpdates()[index];
        CHECK(sent.offset == ranges[index].offset && sent.bytes == ranges[index].size);
    }
}

// 더하기 전에 바꾼 정점은 처음 올리는 버퍼에 들어 있다. 그린 뒤 나중에 다시 만든 인스턴스에는 지금
// bounds가 함께 실린다(렌더 메시의 bounds는 처음 것이다).
TEST(WorldIntegration_RenderSceneNewInstancesGetCurrentBounds) {
    RuntimeMeshScene scene;
    REQUIRE(scene.Begin());
    Quad quad(10.0f, 10.0f);
    auto made = SceneMesh::TryCreate(quad.desc);
    REQUIRE(made);
    const SharedPtr<SceneMesh> mesh = made.Value();
    REQUIRE(scene.SetMesh(mesh));
    REQUIRE(scene.Build() != nullptr);
    REQUIRE(Accept(scene.rig));
    quad.vertices[2].position.y = 90.0f;
    REQUIRE(mesh->UpdateVertices(0, Span<const SceneMeshVertex>(quad.vertices)));
    REQUIRE(scene.Build() != nullptr);
    REQUIRE(Accept(scene.rig));

    const ObjectHandle other = RuntimeMeshScene::Spawn(*scene.rig.world);
    REQUIRE(RuntimeMeshScene::SetMesh(*scene.rig.world, other, mesh));
    const render::SceneChangeList* changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->adds.Size() == 1 && changes->meshAdds.IsEmpty());
    REQUIRE(changes->boundsUpdates.Size() == 1);
    CHECK(changes->boundsUpdates[0].id == changes->adds[0].id);
    CHECK(changes->boundsUpdates[0].localBounds.extent.y == 45.0);
    REQUIRE(Accept(scene.rig));
}

// states에서 숨긴 섹션이 hidden의 bit와 같은가다.
bool HasHiddenSections(Span<const uint8> states, uint32 hidden) noexcept {
    uint32 found = 0;
    for (usize section = 0; section < states.Size(); ++section) {
        found |= (states[section] & render::RenderSectionHidden) != 0 ? 1u << section : 0u;
    }

    return found == hidden;
}

// 새 인스턴스는 꺼진 section을 추가에 싣고, 그 뒤에 바뀐 것은 섹션 상태 갱신으로 싣는다. 거절된
// 갱신은 다시 실린다. 에디터의 섹션 값과 겹쳐도 서로 지우지 않는다.
TEST(WorldIntegration_RenderSceneSendsSectionVisibility) {
    RuntimeMeshScene scene;
    REQUIRE(scene.Begin());
    Quad quad(10.0f, 10.0f);
    const SceneMeshSection sections[] = {{0, 1}, {3, 0}, {3, 1}};
    quad.desc.sections = Span<const SceneMeshSection>(sections, 3);
    auto made = SceneMesh::TryCreate(quad.desc);
    REQUIRE(made);
    const SharedPtr<SceneMesh> mesh = made.Value();
    REQUIRE(mesh->SetSectionVisible(0, false) && scene.SetMesh(mesh));
    const render::SceneChangeList* changes = nullptr;
    for (const bool accepted : {false, true}) {
        changes = scene.Build();
        REQUIRE(changes != nullptr);
        REQUIRE(changes->adds.Size() == 1);
        CHECK(HasHiddenSections(changes->adds[0].desc.sectionStates, 0b011));
        CHECK(changes->sectionStateUpdates.IsEmpty());
        scene.rig.connection->Commit(accepted);
    }

    REQUIRE(mesh->SetSectionVisible(0, true) && mesh->SetSectionVisible(2, false));
    for (const bool accepted : {false, true}) {
        changes = scene.Build();
        REQUIRE(changes != nullptr);
        CHECK(changes->adds.IsEmpty() && changes->boundsUpdates.IsEmpty());
        REQUIRE(changes->sectionStateUpdates.Size() == 1);
        CHECK(HasHiddenSections(changes->sectionStateUpdates[0].states, 0b110));
        scene.rig.connection->Commit(accepted);
    }

    changes = scene.Build();
    REQUIRE(changes != nullptr);
    CHECK(changes->sectionStateUpdates.IsEmpty());
    REQUIRE(Accept(scene.rig));

    auto* subsystem = scene.rig.world->GetSubsystem<RenderSceneSubsystem>();
    REQUIRE(subsystem != nullptr);
    EditorSectionView view;
    view.isolatedSection = 2;
    subsystem->SetEditorSections(scene.component, view);
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->sectionStateUpdates.Size() == 1);
    CHECK(HasHiddenSections(changes->sectionStateUpdates[0].states, 0b111));
    REQUIRE(Accept(scene.rig));
    // 메시만 바꿔도 에디터의 값이 남는다.
    REQUIRE(mesh->SetSectionVisible(2, true));
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->sectionStateUpdates.Size() == 1);
    CHECK(HasHiddenSections(changes->sectionStateUpdates[0].states, 0b011));
    REQUIRE(Accept(scene.rig));
    subsystem->SetEditorSections(scene.component, {});
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->sectionStateUpdates.Size() == 1);
    CHECK(HasHiddenSections(changes->sectionStateUpdates[0].states, 0b010));
    REQUIRE(Accept(scene.rig));
}

// 두 월드가 한 메시를 나누면 저마다 bounds와 section을 싣고, 정점은 한 번만 올린다.
TEST(WorldIntegration_RenderSceneSharedMeshChangesReachEveryWorld) {
    RuntimeMeshScene scene;
    REQUIRE(scene.Begin() && scene.rig.AttachSecondWorld());
    Quad quad(10.0f, 10.0f);
    auto made = SceneMesh::TryCreate(quad.desc);
    REQUIRE(made);
    const SharedPtr<SceneMesh> mesh = made.Value();
    const ObjectHandle second = RuntimeMeshScene::Spawn(*scene.rig.secondWorld);
    REQUIRE(scene.SetMesh(mesh) && RuntimeMeshScene::SetMesh(*scene.rig.secondWorld, second, mesh));
    REQUIRE(scene.rig.Frame(scene.frame));
    REQUIRE(Accept(scene.rig));

    REQUIRE(mesh->UpdateVertices(0, Span<const SceneMeshVertex>(quad.vertices)));
    REQUIRE(mesh->SetSectionVisible(0, false));
    REQUIRE(scene.rig.Frame(scene.frame));
    REQUIRE(scene.frame.packets.Size() == 2);
    for (const render::RendererFramePacket& packet : scene.frame.packets) {
        CHECK(packet.changes.boundsUpdates.Size() == 1);
        CHECK(packet.changes.sectionStateUpdates.Size() == 1);
    }

    REQUIRE(Accept(scene.rig));
    REQUIRE(scene.rig.device.BufferUpdates().Size() == 1);
    CHECK(scene.rig.device.BufferUpdates()[0].bytes == 4 * 40);
}

// 사본을 만들지 못하면 하나도 보내지 않고, 다음 프레임에 다시 보낸다.
TEST(WorldIntegration_RenderSceneRetriesFailedVertexUploads) {
    // 연결이 이 allocator를 쓰므로 장면보다 먼저 만든다.
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    RuntimeMeshScene scene;
    scene.rig.connectionAllocator = &failing;
    REQUIRE(scene.Begin());
    Quad quad(10.0f, 10.0f);
    auto made = SceneMesh::TryCreate(quad.desc);
    REQUIRE(made);
    const SharedPtr<SceneMesh> mesh = made.Value();
    REQUIRE(scene.SetMesh(mesh) && scene.Build() != nullptr);
    REQUIRE(Accept(scene.rig));
    // 다음 프레임이 쓸 저장소를 미리 잡게 한다.
    REQUIRE(scene.Build() != nullptr);
    REQUIRE(Accept(scene.rig));

    quad.vertices[2].position.y = 30.0f;
    REQUIRE(mesh->UpdateVertices(2, Span<const SceneMeshVertex>(quad.vertices).Slice(2, 1)));
    // 네 구간의 사본이 차례로 하나씩 실패한다. 옛 정점을 그리는 동안은 bounds도 싣지 않는다.
    for (uint32 attempt = 1; attempt <= 4; ++attempt) {
        failing.FailOnAttempt(attempt);
        const render::SceneChangeList* const changes = scene.Build();
        REQUIRE(changes != nullptr);
        failing.DisableFailure();
        CHECK(changes->boundsUpdates.IsEmpty());
        REQUIRE(Accept(scene.rig));
        CHECK(scene.rig.device.BufferUpdates().IsEmpty());
    }

    // 정점이 올라간 프레임에 bounds도 가야 그림자 캐시와 멈춘 뷰포트가 다시 그린다.
    const render::SceneChangeList* const sent = scene.Build();
    REQUIRE(sent != nullptr);
    REQUIRE(sent->boundsUpdates.Size() == 1);
    CHECK(sent->boundsUpdates[0].localBounds.center.y == 15.0);
    REQUIRE(Accept(scene.rig));
    CHECK(scene.rig.device.BufferUpdates().Size() == 4);
    CHECK(CountCalls(scene.rig.device, Op::UpdateBuffer) == 4);
    const render::SceneChangeList* const after = scene.Build();
    REQUIRE(after != nullptr);
    CHECK(after->boundsUpdates.IsEmpty());
    REQUIRE(Accept(scene.rig));
}

} // namespace scene_mesh_update_tests_file
