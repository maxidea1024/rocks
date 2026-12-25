#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/MeshEditTarget.h"
#include "../Private/Viewport/StaticMeshUvRemoval.h"
#include "../Private/Viewport/StaticMeshViewCommands.h"
#include "MeshImportFlowTestSupport.h"
#include "StaticMeshViewCommandTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <MeshSource/MeshSource.h>
#include <MeshTools/Import/MeshLodImport.h>
#include <MeshTools/MeshUvEditing.h>
#include <TestSupport/NFailAllocator.h>
#include <ToolElements/ToolBars/ToolBar.h>
#include <ToolElements/ToolBars/ToolBarBlock.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>

// 정적 메시 viewport의 UV 채널 지우기 시험이다(Docs/Design/MeshEditor 16.8절).
namespace static_mesh_uv_removal_tests_file {

using namespace static_mesh_view_test;
using editor::AssetShownState;
using editor::MeshDialogReply;
using editor::StaticMeshUvRemoval;
using editor::UvRemovalState;
using mesh_import_flow_test::RecordingWindow;

namespace {

constexpr uint32 Channels = 3;

float MarkOf(uint32 channel) noexcept {
    return 10.0f * static_cast<float>(channel) + 0.25f;
}

// 물음 하나를 받아 둔다.
struct Asked {
    explicit Asked(Allocator& allocator) noexcept : text(allocator) {
    }

    void Take(ui::AppMessageType kind, const Text& message, MeshDialogReply&& answer) noexcept {
        ++count;
        type = kind;
        RecordingWindow::Keep(message, text);
        reply = Move(answer);
    }

    // 받은 물음에 한 번 답한다.
    void Answer(bool accepted) noexcept {
        MeshDialogReply call = Move(reply);
        reply = {};
        REQUIRE(call.IsBound());
        call.Execute(accepted);
    }

    uint32 count = 0;
    ui::AppMessageType type = ui::AppMessageType::YesNo;
    String text;
    MeshDialogReply reply;
};

// 원본에 UV 채널 셋이 있고 저장된 Box 메시와, 그것을 보는 창이다. 채널마다 값이 다르다.
struct RemovalBench : CommandBench {
    explicit RemovalBench(Allocator* sessionAllocator = nullptr) noexcept
        : CommandBench(sessionAllocator), host(scene.allocator, ""), asked(scene.allocator),
          removal(SharedPtr<StaticMeshUvRemoval>()) {
        if (!ready) {
            return;
        }

        ready = false;
        mesh.info.Value().uvChannels = Channels;
        auto made = SharedPtr<StaticMeshUvRemoval>::TryMake(scene.allocator, scene.allocator);
        if (!made || !PutChannels() || !Save()) {
            return;
        }

        removal = Move(made.Value());
        removal->SetDialogHook(StaticMeshUvRemoval::DialogHook::CreateRaw(&asked, &Asked::Take));
        ready = removal->Start(RemovalArgs()).IsOk();
        records = scene.boxDoc->History().UndoCount();
    }

    ~RemovalBench() noexcept {
        if (removal) {
            removal->Release();
        }
    }

    StaticMeshUvRemoval::StartArgs RemovalArgs() noexcept {
        return {.document = scene.boxDoc,
                .commands = &scene.commands,
                .mesh = scene.box,
                .assets = &scene.assets.session,
                .window = &host,
                .view = &Own(),
                .shaper = scene.shaper,
                .docks = WeakPtr<ui::DockManager>(Window()->Docks())};
    }

    bool PutChannels() noexcept {
        MeshSource source(scene.allocator);
        const Vec3 points[] = {Vec3(0, 0, 0), Vec3(100, 0, 0), Vec3(0, 100, 0)};
        const uint32 triangle[] = {0, 1, 2};
        const PolygonSpec polygons[] = {{Span<const uint32>(triangle, 3), 0},
                                        {Span<const uint32>(triangle, 3), 1}};
        const StringView groups[] = {"Red", "Green"};
        if (!BuildPolygonMesh(source, points, polygons, 2, false) || !SlotNames(source, groups)) {
            return false;
        }

        const auto uv = source.AddAttribute(MeshElement::Corner, MeshAttributeName::TexCoord,
                                            MeshValueType::Vec2, static_cast<uint8>(Channels));
        if (!uv) {
            return false;
        }

        for (uint32 channel = 0; channel < Channels; ++channel) {
            for (uint32 corner = 0; corner < source.Count(MeshElement::Corner); ++corner) {
                source.SetVec2(uv.Value(), channel, corner, Vec2(MarkOf(channel), 0.0f));
            }
        }

        MeshSourceData data(scene.allocator);
        if (!StageMeshSource(scene.assets.session.Packages(), FixedId(BoxId), source,
                             scene.env.names, data)) {
            return false;
        }

        const StringView fields[] = {"sourceLods", "lightMapCoordinateIndex"};
        return scene.EditBox(fields, [&](StaticMesh& value) noexcept {
            value.sourceLods[0].source = Move(data);
            value.sourceLods[0].build.generateLightmapUVs = false;
            value.lightMapCoordinateIndex = 1;
        });
    }

    bool Save() noexcept {
        auto scope = scene.assets.session.BeginWrite();
        return scope && scene.editing->Save(FixedId(BoxId), scope.Value().Lock()).IsOk();
    }

    bool SetLightmaps(int32 source, int32 destination) noexcept {
        const StringView fields[] = {"sourceLods"};
        return scene.EditBox(fields, [&](StaticMesh& value) noexcept {
            value.sourceLods[0].build.generateLightmapUVs = true;
            value.sourceLods[0].build.srcLightmapIndex = source;
            value.sourceLods[0].build.dstLightmapIndex = destination;
        });
    }

    void Show(uint32 channel) noexcept {
        Own().Views().SetUvChannel(channel);
    }

    // 문서의 원본에 남은 채널이 차례로 marks와 같은지다.
    bool Has(Span<const float> marks) noexcept {
        editor::MeshEditTarget target;
        target.Set(MeshEditorKind::Static, *scene.boxDoc, scene.commands, scene.box);
        MeshSource source(scene.allocator);
        const bool loaded = scene.ReadBox([&](const StaticMesh& value) noexcept {
            return target.LoadSource(value.sourceLods[0].source, source).IsOk();
        });
        if (!loaded) {
            return false;
        }

        const uint32 uv = source.FindAttribute(MeshElement::Corner, MeshAttributeName::TexCoord);
        if (uv == MeshNoAttribute || source.AttributeInfo(uv).channels != marks.Size()) {
            return false;
        }

        for (uint32 channel = 0; channel < marks.Size(); ++channel) {
            for (uint32 corner = 0; corner < source.Count(MeshElement::Corner); ++corner) {
                if (source.GetVec2(uv, channel, corner).x != marks[channel]) {
                    return false;
                }
            }
        }

        return true;
    }

    bool HasAll() noexcept {
        const float marks[] = {MarkOf(0), MarkOf(1), MarkOf(2)};
        return Has(marks) && Unchanged();
    }

    // 메시 패키지가 쥔 bulk 수다.
    usize Bulks() noexcept {
        return scene.assets.session.Packages().Find(FixedId(BoxId))->store->Count();
    }

    bool Unchanged() noexcept {
        return scene.boxDoc->History().UndoCount() == records;
    }

    RecordingWindow host;
    Asked asked;
    SharedPtr<StaticMeshUvRemoval> removal;
    usize records = 0;
};

} // namespace

// 보고 있는 채널을 묻고 지운다. 기록 하나이고, 되돌리면 값과 번호가 처음과 같다.
TEST(StaticMeshUvRemoval_RemovesShownChannel) {
    RemovalBench bench;
    REQUIRE(bench.ready);
    CHECK(bench.removal->State() == UvRemovalState::Unavailable);
    bench.removal->Ask();
    CHECK(bench.asked.count == 0u);

    bench.Show(0);
    CHECK(bench.removal->State() == UvRemovalState::Ready);
    bench.removal->Ask();
    REQUIRE(bench.asked.count == 1u);
    CHECK(bench.asked.type == ui::AppMessageType::YesNo &&
          bench.asked.text.View() ==
              StringView("Please confirm removal of UV Channel 0 from LOD 0 of Box?"));
    bench.asked.Answer(false);
    CHECK(bench.HasAll() && bench.Own().Views().UvChannel() == Optional<uint32>(0));

    bench.removal->Ask();
    REQUIRE(bench.asked.count == 2u);
    bench.asked.Answer(true);
    const float rest[] = {MarkOf(1), MarkOf(2)};
    CHECK(bench.Has(rest) && !bench.Own().Views().UvChannel().HasValue());
    CHECK(bench.scene.boxDoc->History().UndoCount() == bench.records + 1 &&
          bench.scene.boxDoc->History().NextUndoTitle() == "Remove UV Channel");
    const auto lightmap = [&bench](int32 index) noexcept {
        return bench.scene.ReadBox([index](const StaticMesh& mesh) noexcept {
            return mesh.lightMapCoordinateIndex == index;
        });
    };
    CHECK(lightmap(0) && bench.host.notices == 0u);

    REQUIRE(bench.scene.commands.Undo(bench.scene.Header(bench.scene.boxDoc)).IsSuccess());
    CHECK(bench.HasAll() && lightmap(1));
}

// 화면은 저장된 메시를 보이므로, 원본이 저장된 것과 다르면 지울 수 없다. 되돌리거나, 저장한 뒤
// 화면이 새 메시로 바뀌면 풀린다.
TEST(StaticMeshUvRemoval_NeedsSavedSource) {
    RemovalBench bench;
    REQUIRE(bench.ready);
    bench.Show(1);
    bench.removal->Ask();
    bench.asked.Answer(true);
    bench.Show(1);
    CHECK(bench.removal->State() == UvRemovalState::Unsaved);
    bench.removal->Ask();
    CHECK(bench.asked.count == 1u);

    // 되돌리면 다시 저장된 원본이다.
    REQUIRE(bench.scene.commands.Undo(bench.scene.Header(bench.scene.boxDoc)).IsSuccess());
    CHECK(bench.removal->State() == UvRemovalState::Ready);
    REQUIRE(bench.scene.commands.Redo(bench.scene.Header(bench.scene.boxDoc)).IsSuccess());
    CHECK(bench.removal->State() == UvRemovalState::Unsaved);

    // 저장했어도 화면이 옛 메시를 보이는 동안은 보이는 채널 1이 원본의 1이 아니다.
    REQUIRE(bench.Save());
    CHECK(bench.removal->State() == UvRemovalState::Outdated);
    bench.removal->Ask();
    CHECK(bench.asked.count == 1u);
    bench.mesh.info.Value().uvChannels = Channels - 1;
    CHECK(bench.removal->State() == UvRemovalState::Ready);
    const float rest[] = {MarkOf(0), MarkOf(2)};
    CHECK(bench.Has(rest));

    // 저장한 뒤 되돌린 원본은 다시 저장되지 않은 것이다.
    REQUIRE(bench.scene.commands.Undo(bench.scene.Header(bench.scene.boxDoc)).IsSuccess());
    CHECK(bench.removal->State() == UvRemovalState::Unsaved);
    REQUIRE(bench.scene.commands.Redo(bench.scene.Header(bench.scene.boxDoc)).IsSuccess());

    // 그리는 메시의 LOD 수가 다르면 번호를 믿을 수 없다. 원본이 아닌 편집은 막지 않는다.
    bench.mesh.info.Value().lodCount = 2;
    CHECK(bench.removal->State() == UvRemovalState::Outdated);
    bench.mesh.info.Value().lodCount = 1;
    const StringView fields[] = {"lightMapCoordinateIndex"};
    REQUIRE(bench.scene.EditBox(
        fields, [](StaticMesh& mesh) noexcept { mesh.lightMapCoordinateIndex = 0; }));
    CHECK(bench.removal->State() == UvRemovalState::Ready);
}

// 저장하지 않은 변경이 화면에 보이면 저장하지 않아도 이어서 지운다. 새 모습이 나오기 전에는 지우지
// 않고, 보일 수 없으면 저장된 원본이어야 한다.
TEST(StaticMeshUvRemoval_FollowsShownEdits) {
    RemovalBench bench;
    REQUIRE(bench.ready);
    bench.removal->Release();
    auto shown = AssetShownState::Current;
    StaticMeshUvRemoval::StartArgs args = bench.RemovalArgs();
    args.shownState =
        StaticMeshUvRemoval::ShownStateHook::CreateLambda([&shown]() noexcept { return shown; });
    REQUIRE(bench.removal->Start(Move(args)).IsOk());

    bench.Show(1);
    REQUIRE(bench.removal->State() == UvRemovalState::Ready);
    bench.removal->Ask();
    bench.asked.Answer(true);
    bench.Show(1);

    shown = AssetShownState::Outdated;
    CHECK(bench.removal->State() == UvRemovalState::Outdated);
    shown = AssetShownState::SavedOnly;
    CHECK(bench.removal->State() == UvRemovalState::Unsaved);

    // 쿠킹하지 못해 옛 메시가 남았으면 채널 수가 다르다.
    shown = AssetShownState::Current;
    CHECK(bench.removal->State() == UvRemovalState::Outdated);
    bench.mesh.info.Value().uvChannels = Channels - 1;
    REQUIRE(bench.removal->State() == UvRemovalState::Ready);
    bench.removal->Ask();
    bench.asked.Answer(true);
    const float rest[] = {MarkOf(0)};
    CHECK(bench.asked.count == 2u && bench.Has(rest));
}

// 지울 수 없는 것들이다: 그리는 메시가 없음, 원본에 없는 채널, 채널 하나, 읽기 전용, 놓은 뒤.
TEST(StaticMeshUvRemoval_Unavailable) {
    RemovalBench bench;
    REQUIRE(bench.ready);
    bench.Show(Channels);
    CHECK(bench.removal->State() == UvRemovalState::Unavailable);
    bench.Show(1);
    const Optional<MeshDrawInfo> info = bench.mesh.info;
    bench.mesh.info = {};
    CHECK(bench.removal->State() == UvRemovalState::Unavailable);
    bench.mesh.info = info;
    bench.scene.boxDoc->SetReadOnly(true);
    CHECK(bench.removal->State() == UvRemovalState::Unavailable);
    bench.removal->Ask();
    CHECK(bench.asked.count == 0u);
    bench.scene.boxDoc->SetReadOnly(false);
    CHECK(bench.removal->State() == UvRemovalState::Ready);

    for (uint32 left = Channels - 1; left > 0; --left) {
        bench.Show(0);
        bench.removal->Ask();
        bench.asked.Answer(true);
        REQUIRE(bench.Save());
        bench.mesh.info.Value().uvChannels = left;
    }

    bench.Show(0);
    const float last[] = {MarkOf(2)};
    CHECK(bench.Has(last) && bench.removal->State() == UvRemovalState::Unavailable);

    CHECK(bench.removal->Start(bench.RemovalArgs()).Error() == ErrorCode::AlreadyExists);
    bench.removal->Release();
    CHECK(bench.removal->State() == UvRemovalState::Unavailable);
    auto missing = bench.RemovalArgs();
    missing.view = nullptr;
    CHECK(bench.removal->Start(Move(missing)).Error() == ErrorCode::InvalidArgument);
}

// 라이트맵 UV 만들기가 쓰는 채널은 까닭만 알리고 묻지 않는다. 쓰지 않는 채널은 지운다.
TEST(StaticMeshUvRemoval_LightmapChannelsStay) {
    RemovalBench bench;
    REQUIRE(bench.ready && bench.SetLightmaps(0, 1));
    bench.records = bench.scene.boxDoc->History().UndoCount();
    const StringView starts[] = {
        "UV Channel 0 is currently used as source for lightmap UVs. Please change the \"Source "
        "Lightmap Index\" value",
        "UV Channel 1 is currently used as destination for lightmap UVs. Please change the "
        "\"Destination Lightmap Index\" value"};
    for (uint32 channel = 0; channel < 2; ++channel) {
        bench.Show(channel);
        CHECK(bench.removal->State() == UvRemovalState::Ready);
        bench.removal->Ask();
        REQUIRE(bench.asked.count == channel + 1);
        CHECK(bench.asked.type == ui::AppMessageType::Ok && !bench.asked.reply.IsBound());
        CHECK(bench.asked.text.View().StartsWith(starts[channel]));
    }

    CHECK(bench.HasAll());
    bench.Show(2);
    bench.removal->Ask();
    REQUIRE(bench.asked.type == ui::AppMessageType::YesNo);
    bench.asked.Answer(true);
    const float rest[] = {MarkOf(0), MarkOf(1)};
    CHECK(bench.Has(rest));
}

// 묻는 동안 메시가 바뀌었으면 지우지 않고 알린다. 놓은 뒤의 답은 아무 일도 하지 않는다.
TEST(StaticMeshUvRemoval_StaleAnswer) {
    RemovalBench bench;
    REQUIRE(bench.ready);
    WarningCapture warnings;
    bench.Show(1);
    bench.removal->Ask();
    REQUIRE(bench.SetLightmaps(0, 2));
    bench.records = bench.scene.boxDoc->History().UndoCount();
    bench.asked.Answer(true);
    CHECK(bench.HasAll() && bench.host.notices == 1u && warnings.Take() == 1u);
    CHECK(bench.host.notice.View() ==
          StringView("The mesh changed while the question was open, so the UV channel was not "
                     "removed."));

    bench.removal->Ask();
    bench.removal->Release();
    bench.asked.Answer(true);
    CHECK(bench.HasAll() && bench.host.notices == 1u && warnings.Take() == 0u);
}

// 쓰지 못하면 메시와 패키지의 bulk가 처음과 같고 한 번 알린다.
TEST(StaticMeshUvRemoval_WriteFailure) {
    RemovalBench bench;
    REQUIRE(bench.ready);
    bench.Show(1);
    bench.removal->Ask();
    // 답하기 전에 문서가 읽기 전용이 된다(번호는 그대로다).
    bench.scene.boxDoc->SetReadOnly(true);
    WarningCapture warnings;
    const usize bulks = bench.Bulks();
    bench.asked.Answer(true);
    CHECK(bench.HasAll() && bench.host.notices == 1u && warnings.Take() != 0u);
    CHECK(bench.Bulks() == bulks && bench.Own().Views().UvChannel() == Optional<uint32>(1));
}

// 다른 편집이 열려 있으면 그 기록에 섞지 않고 알린다.
TEST(StaticMeshUvRemoval_OpenEdit) {
    RemovalBench bench;
    REQUIRE(bench.ready);
    bench.Show(1);
    const usize bulks = bench.Bulks();
    auto open = bench.scene.boxDoc->History().Begin("Outside");
    REQUIRE(open);
    WarningCapture warnings;
    bench.removal->Ask();
    bench.asked.Answer(true);
    CHECK(bench.host.notices == 1u && warnings.Take() == 1u);
    CHECK(bench.host.notice.View() == StringView("The UV channel could not be removed."));
    CHECK(bench.scene.boxDoc->History().IsOpen());
    REQUIRE(bench.scene.boxDoc->History().End(open.Value()));
    CHECK(bench.HasAll() && bench.Bulks() == bulks);

    bench.removal->Ask();
    bench.asked.Answer(true);
    const float rest[] = {MarkOf(0), MarkOf(2)};
    CHECK(bench.Has(rest) && bench.host.notices == 1u);
}

// 에셋 세션의 할당이 몇 번째에서 실패해도 메시·실행 취소 기록·bulk가 처음과 같거나 끝까지 지운다.
// 기록을 시작한 뒤의 실패도 지난다.
TEST(StaticMeshUvRemoval_AllocationFailures) {
    SystemAllocator system;
    test::NFailAllocator failing(system);
    RemovalBench bench(&failing);
    REQUIRE(bench.ready);
    bench.Show(1);
    const usize bulks = bench.Bulks();
    WarningCapture warnings;
    uint32 failures = 0;
    bool done = false;
    for (uint64 attempt = 1; !done && attempt < 400; ++attempt) {
        const uint32 notices = bench.host.notices;
        bench.removal->Ask();
        failing.FailOnAttempt(attempt);
        bench.asked.Answer(true);
        failing.DisableFailure();
        done = bench.host.notices == notices;
        if (!done) {
            ++failures;
            REQUIRE(bench.HasAll() && bench.Bulks() == bulks);
            CHECK(bench.Own().Views().UvChannel() == Optional<uint32>(1));
        }
    }

    const float rest[] = {MarkOf(0), MarkOf(2)};
    CHECK(done && failures > 0u && bench.Has(rest));
    CHECK(bench.scene.boxDoc->History().UndoCount() == bench.records + 1);
    CHECK(warnings.Take() >= failures);
}

// 원본 없는 LOD는 쿠킹에서 빠지므로, 보이는 LOD 0의 채널은 원본 LOD 1에서 지운다. baked를 읽는
// LOD의 채널은 지울 수 없다.
TEST(StaticMeshUvRemoval_CookedLodNumber) {
    RemovalBench bench;
    REQUIRE(bench.ready);
    const StringView fields[] = {"sourceLods"};
    bool made = false;
    REQUIRE(bench.scene.EditBox(fields, [&](StaticMesh& mesh) noexcept {
        StaticMeshSourceLod baked(bench.scene.allocator);
        const MeshSourceData& from = mesh.sourceLods[0].source;
        baked.hasBakedSource = true;
        baked.bakedSource.topology = from.topology;
        made = baked.bakedSource.attributes.TryAppend(from.attributes.View()).IsOk() &&
               mesh.sourceLods.TryInsert(StaticMeshSourceLod(bench.scene.allocator), 0).IsOk() &&
               mesh.sourceLods.TryPushBack(Move(baked)).IsOk();
        mesh.sourceLods[0].hasSource = false;
    }));
    REQUIRE(made);
    bench.mesh.info.Value().lodCount = 2;
    bench.mesh.info.Value().key.lod = 1;
    bench.Show(2);
    CHECK(bench.removal->State() == UvRemovalState::Unavailable);

    bench.mesh.info.Value().key.lod = 0;
    CHECK(bench.removal->State() == UvRemovalState::Ready);
    bench.removal->Ask();
    REQUIRE(bench.asked.count == 1u);
    CHECK(bench.asked.text.View() ==
          StringView("Please confirm removal of UV Channel 2 from LOD 1 of Box?"));
    bench.asked.Answer(true);
    CHECK(bench.scene.ReadBox([&bench](const StaticMesh& mesh) noexcept {
        const NamePool& names = bench.scene.env.names;
        return MeshSourceUvChannels(mesh.sourceLods[1].source, names) == Channels - 1 &&
               MeshSourceUvChannels(mesh.sourceLods[2].bakedSource, names) == Channels;
    }));
}

// 창의 UV 콤보에서 지운다. 진짜 대화상자가 열리고, 창을 놓으면 닫힌다.
TEST(StaticMeshUvRemoval_MenuOpensDialog) {
    RemovalBench bench;
    REQUIRE(bench.ready);
    ui::Application dialogApp(bench.scene.allocator);
    auto modals = SharedPtr<CountingModals>::TryMake(bench.scene.allocator, dialogApp);
    REQUIRE(modals && bench.screen->app.SetModalWindowService(modals.Value()) &&
            dialogApp.SetModalWindowService(modals.Value()));
    ui::ToolBarBuilder builder(bench.scene.allocator, bench.scene.shaper, {},
                               ui::ToolBarKind::Slim);
    editor::AddStaticMeshUvCombo(builder, bench.Window());
    auto bar = builder.MakeToolBar();
    REQUIRE(bar && bar.Value()->BlockAt(0) != nullptr);
    const ui::ToolBarBlock* combo = bar.Value()->BlockAt(0);
    REQUIRE(combo->fill && combo->fill->IsBound());
    bench.Show(2);
    FilledMenu menu(bench, *combo->fill);
    ui::MenuRow* const remove = menu.Row(Channels + 1);
    REQUIRE(remove != nullptr && menu.Row(Channels + 2) == nullptr);
    CHECK(remove->LabelText() == "Remove Selected");

    const SharedPtr<StaticMeshUvRemoval> own = bench.Window()->UvRemoval();
    REQUIRE(own && own->State() == UvRemovalState::Ready);
    // 창 X는 아니요와 같다.
    remove->Invoke();
    CHECK(modals.Value()->opens == 1u);
    own->Ask();
    CHECK(modals.Value()->opens == 1u);
    modals.Value()->PressClose();
    CHECK(modals.Value()->closes == 1u && bench.HasAll());

    own->Ask();
    CHECK(modals.Value()->opens == 2u && modals.Value()->open != 0u);
    bench.Window()->Release();
    CHECK(modals.Value()->closes == 2u && !bench.Window()->UvRemoval());
    CHECK(bench.HasAll());
    dialogApp.SetRoot({});
}

} // namespace static_mesh_uv_removal_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
