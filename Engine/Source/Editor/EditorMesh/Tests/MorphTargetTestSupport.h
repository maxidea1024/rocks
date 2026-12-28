#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Morphs/MeshMorphTools.h"
#include "../Private/Morphs/MorphTargetList.h"
#include "../Private/Morphs/MorphTargetPanel.h"
#include "../Private/Morphs/MorphTargetRow.h"
#include "../Private/Morphs/MorphTargetState.h"
#include "GenericCommandsTestSupport.h"
#include "MeshPreviewTestSupport.h"
#include "MeshSkeletonTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Text/NamePool.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSourceLod.h>
#include <MeshSource/MeshSourceData.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Lists/ListView.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

// Morph Target Previewer의 시험이 함께 쓰는 재료다(Docs/Design/MeshEditor 17.10절).
namespace morph_target_test {

using namespace mesh_skeleton_test;
using editor::MeshMorphTools;
using editor::MorphTargetInfo;
using editor::MorphTargetList;
using editor::MorphTargetRow;
using editor::MorphTargetState;

inline constexpr Vec2 MorphWindow{600, 400};

// 화면의 메시에 넣을 morph 하나다.
struct DrawnMorph {
    StringView name;
    uint32 vertices = 0;
};

// Body 메시의 원본에 morph "Blink"(LOD 0·1), "Smile"(LOD 0), "Frown"(LOD 1)을 넣은 장면이다. 줄인
// LOD에는 morph가 없으므로 LOD 1은 줄이지 않는다.
struct MorphScene {
    MorphScene() noexcept : pool(assets.scene.allocator) {
        ready = assets.ready && pool.Initialize() &&
                assets.Change<SkeletalMesh>(assets.scene.body, [this](SkeletalMesh& mesh) noexcept {
                    mesh.sourceLods[1].reduction.percentTriangles = 1.0f;
                    return Add(mesh, 0, "Morph-Blink") && Add(mesh, 0, "Morph-Smile") &&
                           Add(mesh, 1, "Morph-Blink") && Add(mesh, 1, "Morph-Frown");
                });
    }

    // 원본의 저장 차례(요소, 이름의 byte)에 맞는 자리에 넣는다.
    bool Add(SkeletalMesh& mesh, uint32 lod, StringView attribute) noexcept {
        NamePool* const names = assets.scene.Registry().Names();
        Array<MeshAttributeRecord>& records = mesh.sourceLods[lod].source.attributes;
        usize index = 0;
        while (index < records.Size() && records[index].element == MeshElement::Vertex) {
            const auto name = names->Acquire(records[index].name);
            if (!name || StringView::CompareBytes(name.Value().View(), attribute) > 0) {
                break;
            }

            ++index;
        }

        MeshAttributeRecord record;
        record.name = assets.scene.Intern(attribute);
        record.element = MeshElement::Vertex;
        return records.TryInsert(Move(record), index).IsOk();
    }

    // LOD 0의 morph attribute를 실행 취소 기록 하나로 지운다.
    bool Delete(StringView attribute) noexcept {
        return assets.Edit<SkeletalMesh>(
            assets.scene.body, [this, attribute](SkeletalMesh& mesh) noexcept {
                Array<MeshAttributeRecord>& records = mesh.sourceLods[0].source.attributes;
                for (usize index = 0; index < records.Size(); ++index) {
                    if (records[index].name == assets.scene.Intern(attribute)) {
                        return records.TryRemoveAt(index).IsOk();
                    }
                }

                return false;
            });
    }

    // LOD 0과 LOD 1에 morph가 있는 로드한 메시다. 이름은 편집기와 다른 pool의 것이다.
    SharedPtr<SkinnedMeshShared> Load(Span<const DrawnMorph> first, Span<const DrawnMorph> second,
                                      uint64 generation) noexcept {
        Allocator& allocator = assets.scene.allocator;
        auto made = SharedPtr<SkinnedMeshShared>::TryMake(allocator, allocator);
        if (!made || !AddLod(*made.Value(), first) || !AddLod(*made.Value(), second)) {
            return {};
        }

        made.Value()->names = &pool;
        made.Value()->generation = generation;
        return Move(made.Value());
    }

    bool AddLod(SkinnedMeshShared& mesh, Span<const DrawnMorph> morphs) noexcept {
        SkinnedMeshLodInfo info(assets.scene.allocator);
        info.hasData = true;
        for (const DrawnMorph& morph : morphs) {
            const auto name = pool.TryIntern(morph.name);
            SkinnedMorphTarget target;
            target.deltaCount = morph.vertices;
            if (name) {
                target.name = name.Value();
            }

            if (!name || !info.morphTargets.TryPushBack(target) ||
                !info.morphDriven.TryPushBack(false)) {
                return false;
            }
        }

        return mesh.lods.TryPushBack(Move(info)).IsOk();
    }

    Name Of(StringView name) noexcept {
        return assets.scene.Intern(name);
    }

    SkeletonScene assets;
    NamePool pool;
    bool ready = false;
};

// 가중치의 상한(CVar)을 읽을 설정 문맥이다. 이 스레드에 하나만 둔다.
struct MorphSettings {
    MorphSettings() noexcept : config(worlds), ready(worlds.registered && config.ready) {
    }

    mesh_preview_test::PreviewWorlds worlds;
    mesh_preview_test::PreviewConfig config;
    bool ready = false;
};

// 탭의 내용을 창에 붙인 자리다. 화면의 메시에는 Blink(정점 120)와 Smile(정점 7)이 있다.
struct MorphBench {
    MorphBench() noexcept
        : generic(morphs.assets.scene.allocator), app(morphs.assets.scene.allocator),
          tools(morphs.assets.scene.allocator) {
        Scene& scene = morphs.assets.scene;
        app.SetClock(clock.Function());
        auto root = SharedPtr<ui::Overlay>::TryMake(scene.allocator, scene.allocator);
        if (!settings.ready || !morphs.ready || !generic.ready || !root ||
            !TestClipboard().TryAssign("") ||
            !tools.Start(
                {.document = scene.bodyDoc,
                 .mesh = scene.body,
                 .assets = &scene.assets.session,
                 .commands = &generic.commands,
                 .shaper = scene.shaper,
                 .requestRedraw = Delegate<void()>::CreateLambda([this]() noexcept { ++redraws; }),
                 .platform = {.readClipboardText = &ReadTestClipboard,
                              .writeClipboardText = &WriteTestClipboard}})) {
            return;
        }

        constexpr DrawnMorph drawn[] = {{"Blink", 120}, {"Smile", 7}};
        mesh = morphs.Load(drawn, {}, 1);
        auto content = tools.Tab()->Content();
        ready = mesh && content && root.Value()->TryAddChild(content.Value()).IsOk();
        if (ready) {
            tools.ShowMesh(*mesh);
            app.SetRoot(root.Value());
            Frames();
        }
    }

    ~MorphBench() noexcept {
        app.SetRoot({});
        tools.Release();
        app.Shutdown();
    }

    void Frames() noexcept {
        for (uint32 frame = 0; frame < 4; ++frame) {
            clock.Advance(0.016);
            app.BeginFrame();
            CHECK(app.PrepareLayout(ui::Geometry::Root(MorphWindow, {}), SectionTestDpi));
        }
    }

    MorphTargetState& State() noexcept {
        return *tools.State();
    }

    MorphTargetList& List() noexcept {
        return *tools.Tab()->Panel()->List();
    }

    MorphTargetRow* Row(StringView name) noexcept {
        return List().FindRow(morphs.Of(name));
    }

    Optional<float> Weight(StringView name) noexcept {
        return State().Weight(morphs.Of(name));
    }

    // 화면에서 element의 가운데에서 가로로 offset만큼 옮긴 자리다.
    static Vec2 PointOf(const ui::Element& element, float offset = 0.0f) noexcept {
        const ui::Geometry& geometry = element.GetGeometry();
        return geometry.render.Apply(geometry.size * 0.5f + Vec2{offset, 0.0f});
    }

    void Send(ui::PointerEventType type, Vec2 at,
              input::MouseButton button = input::MouseButton::Left) noexcept {
        CHECK(app.RoutePointer({.type = type, .position = at, .button = button}));
    }

    void Click(const ui::Element& element,
               input::MouseButton button = input::MouseButton::Left) noexcept {
        Send(ui::PointerEventType::Down, PointOf(element), button);
        Send(ui::PointerEventType::Up, PointOf(element), button);
        Frames();
    }

    void Key(input::Key key) noexcept {
        CHECK(app.RouteKey(SectionTestUser, input::InputEvent::KeyDown(key)));
        CHECK(app.RouteKey(SectionTestUser, input::InputEvent::KeyUp(key)));
        Frames();
    }

    // 이름들을 고른다. 앞에 고른 것은 뺀다.
    bool Pick(Span<const StringView> names) noexcept {
        List().List()->ClearSelection();
        bool picked = true;
        for (const StringView name : names) {
            const MorphTargetRow* const row = Row(name);
            picked = picked && row != nullptr &&
                     List().List()->SetItemSelection(row->Item().key, true).IsOk();
        }

        Frames();
        return picked;
    }

    // 고른 이름을 목록 차례로 공백으로 이은 글이다.
    bool Picked(StringView expected) noexcept {
        Array<Name> selected(morphs.assets.scene.allocator);
        String text(morphs.assets.scene.allocator);
        CHECK(List().CollectSelected(selected));
        for (const Name name : selected) {
            if (!text.IsEmpty()) {
                CHECK(text.TryAppend(" "));
            }

            CHECK(State().AppendName(name, text));
        }

        return text.View() == expected;
    }

    MorphSettings settings;
    MorphScene morphs;
    mesh_editor_window_test::GenericCommands generic;
    ui::ManualClock clock;
    ui::Application app;
    MeshMorphTools tools;
    SharedPtr<SkinnedMeshShared> mesh;
    uint32 redraws = 0;
    bool ready = false;
};

} // namespace morph_target_test

#endif
