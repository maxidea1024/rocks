#pragma once

#include "MeshDetailsTestSupport.h"

#include <Mesh/MeshBuildSettings.generated.h>
#include <ToolElements/Dialogs/AppReturnType.h>

// 정적 메시의 모으는 설정(빌드·축소·LOD 수·Polyte) 시험이 함께 쓰는 자리다(Docs/Design/MeshEditor
// 9.11·18.9절).
namespace mesh_details_test {

inline constexpr StringView StaticLodFields[] = {"sourceLods"};

// 정적 메시의 LOD Settings 범주와 빌드 묶음까지 보는 Details다.
struct Builds : Sections {
    // reduction은 정적 메시 축소기가 있는 창처럼 짓는지다.
    explicit Builds(Scene& scene, bool allLods = true, bool reduction = false) noexcept
        : Sections(scene, MeshEditorKind::Static, allLods, reduction), scene(scene) {
    }

    uint64 SettingsKey(StringView tag) noexcept {
        StringBuilder<> persist(allocator);
        CHECK(persist.TryAppendFormat("StaticMesh/LOD Settings/{}", tag));
        return view->FindField(persist.View()).Key();
    }

    uint64 BuildKey(uint32 lod, StringView tag) noexcept {
        StringBuilder<> path(allocator);
        CHECK(path.TryAppendFormat("BuildSettings/{}", tag));
        return KeyOf(lod, path.View());
    }

    SharedPtr<ui::Element> Cell(uint64 key) noexcept {
        ui::PropertyGridItem item;
        if (!Source().Describe(key, item)) {
            return {};
        }

        auto made = Source().MakeValueElement(item, allocator);
        return made ? made.Value() : SharedPtr<ui::Element>{};
    }

    bool RowEnabled(uint64 key) noexcept {
        ui::PropertyGridItem item;
        CHECK(Source().Describe(key, item));
        return item.enabled;
    }

    MeshBuildSettings Stored(usize lod) noexcept {
        MeshBuildSettings build;
        CHECK(scene.ReadBox([&](const StaticMesh& mesh) noexcept {
            build = mesh.sourceLods[lod].build;
            return true;
        }));
        return build;
    }

    float ScreenSize(usize lod) noexcept {
        float size = -1;
        CHECK(scene.ReadBox([&](const StaticMesh& mesh) noexcept {
            size = mesh.sourceLods[lod].screenSize.defaultValue;
            return true;
        }));
        return size;
    }

    bool AutoScreenSize() noexcept {
        bool automatic = false;
        CHECK(scene.ReadBox([&](const StaticMesh& mesh) noexcept {
            automatic = mesh.autoComputeLodScreenSize;
            return true;
        }));
        return automatic;
    }

    // LOD lod의 법선 다시 계산을 끈 값을 모은다.
    bool StageNormals(uint32 lod) noexcept {
        const MeshBuildSettings* now = layout->FindBuild(lod);
        if (now == nullptr) {
            return false;
        }

        MeshBuildSettings next = *now;
        next.recomputeNormals = false;
        return layout->StageBuild(lod, next);
    }

    bool Undo() noexcept {
        const bool done = scene.commands.Undo(scene.Header(scene.boxDoc)).IsSuccess();
        view->FlushPending();
        return done;
    }

    bool Redo() noexcept {
        const bool done = scene.commands.Redo(scene.Header(scene.boxDoc)).IsSuccess();
        view->FlushPending();
        return done;
    }

    Scene& scene;
};

inline constexpr StringView PolyteFields[] = {"virtualGeometry"};

// 축소기가 있는 창의 Details다. 모든 LOD를 보인다.
struct Staged : Builds {
    explicit Staged(Scene& scene) noexcept : Builds(scene, true, true) {
    }

    uint64 ReductionKey(uint32 lod, StringView tag) noexcept {
        StringBuilder<> path(allocator);
        CHECK(path.TryAppendFormat("ReductionSettings/{}", tag));
        return KeyOf(lod, path.View());
    }

    uint64 PolyteKey(StringView tag) noexcept {
        StringBuilder<> persist(allocator);
        CHECK(persist.TryAppendFormat("StaticMesh/Polyte Settings/{}", tag));
        return view->FindField(persist.View()).Key();
    }

    MeshReductionSettings StoredReduction(usize lod) noexcept {
        MeshReductionSettings value;
        CHECK(scene.ReadBox([&](const StaticMesh& mesh) noexcept {
            value = mesh.sourceLods[lod].reduction;
            return true;
        }));
        return value;
    }

    VirtualGeometrySettings StoredPolyte() noexcept {
        VirtualGeometrySettings value;
        CHECK(scene.ReadBox([&](const StaticMesh& mesh) noexcept {
            value = mesh.virtualGeometry;
            return true;
        }));
        return value;
    }

    usize LodsInMesh() noexcept {
        usize count = 0;
        CHECK(scene.ReadBox([&](const StaticMesh& mesh) noexcept {
            count = mesh.sourceLods.Size();
            return true;
        }));
        return count;
    }

    bool StagePercent(uint32 lod, float percent) noexcept {
        const MeshReductionSettings* now = layout->FindReduction(lod);
        if (now == nullptr) {
            return false;
        }

        MeshReductionSettings next = *now;
        next.percentTriangles = percent;
        return layout->StageReduction(lod, next);
    }

    bool StagePolyteEnabled(bool enabled) noexcept {
        VirtualGeometrySettings next = *layout->FindPolyte();
        next.enabled = enabled;
        return layout->StagePolyte(next);
    }
};

// Box에 LOD를 count개 더한다. 빈 원본도 정상 원본이다.
inline bool AddLods(Scene& scene, uint32 count, bool hasSource = true) noexcept {
    bool added = true;
    return scene.EditBox(StaticLodFields, [&](StaticMesh& mesh) noexcept {
        for (uint32 index = 0; index < count; ++index) {
            StaticMeshSourceLod lod(scene.allocator);
            lod.hasSource = hasSource;
            added = mesh.sourceLods.TryPushBack(Move(lod)).IsOk() && added;
        }
    }) && added;
}

inline ui::CheckBox* AsCheck(const SharedPtr<ui::Element>& cell) noexcept {
    return ui::ElementCast<ui::CheckBox>(cell.Get());
}

inline ui::Button* ButtonIn(const SharedPtr<ui::Element>& cell) noexcept {
    return FindPart<ui::Button>(cell.Get(), [](const ui::Button&) noexcept { return true; });
}

// 스핀 칸을 글자 모드로 바꾸고 초점을 준다.
inline bool BeginTyping(ui::NumericEntryBox& box) noexcept {
    ui::SpinBox* spin = box.Spin();
    if (spin == nullptr || spin->Editor() == nullptr) {
        return false;
    }

    input::InputEvent enter;
    enter.type = input::InputEventType::KeyDown;
    enter.key = input::Key::Enter;
    (void)spin->OnKeyEvent({.user = SectionTestUser, .input = enter});
    spin->Editor()->OnFocusReceived(SectionTestUser);
    return spin->IsEditing();
}

// 닫기 물음 하나를 잡아 두고 시험이 답한다(9.7절).
struct CloseQuestion {
    explicit CloseQuestion(Details& details) noexcept : layout(*details.layout) {
        layout.SetCloseHook(MeshDetailsLayout::CloseHook::CreateRaw(this, &CloseQuestion::Ask));
    }

    ~CloseQuestion() noexcept {
        layout.SetCloseHook({});
    }

    void Ask(const Text& text, MeshDetailsLayout::CloseAnswer&& answer) noexcept {
        ++asked;
        named = ShowsAs(text, "Would you like to apply level of detail changes to Box?\n\n"
                              "(No will lose all changes!)");
        pending = Move(answer);
    }

    // 묻기를 부른다(from은 hook이 있으면 쓰지 않는다).
    ErrorCode Begin(const ui::Element& from) noexcept {
        auto begun = layout.AskBeforeClose(
            from, MeshDetailsLayout::CloseReply::CreateLambda([this](bool close) noexcept {
                ++replies;
                closed = close;
            }));
        return begun ? ErrorCode::None : begun.Error();
    }

    void Answer(ui::AppReturnType answer) noexcept {
        MeshDetailsLayout::CloseAnswer call = Move(pending);
        pending = {};
        call.ExecuteIfBound(answer);
    }

    MeshDetailsLayout& layout;
    MeshDetailsLayout::CloseAnswer pending{};
    // 글이 에셋 이름을 넣은 UE 글인지다.
    bool named = false;
    uint32 asked = 0;
    uint32 replies = 0;
    bool closed = false;
};

// LOD나 형상을 지우는 물음 하나를 잡아 두고 시험이 답한다(9.8·19.6절).
struct RemoveQuestion {
    explicit RemoveQuestion(Details& details) noexcept : layout(details.layout) {
        layout->SetRemoveLodHook(
            MeshDetailsLayout::RemoveLodHook::CreateRaw(this, &RemoveQuestion::Ask));
    }

    ~RemoveQuestion() noexcept {
        layout->SetRemoveLodHook({});
    }

    void Ask(const Text& text, MeshDetailsLayout::ConfirmReply&& reply) noexcept {
        ++asked;
        shown = text.Clone();
        pending = Move(reply);
    }

    void Answer(bool accepted) noexcept {
        MeshDetailsLayout::ConfirmReply call = Move(pending);
        pending = {};
        call.ExecuteIfBound(accepted);
    }

    SharedPtr<MeshDetailsLayout> layout;
    MeshDetailsLayout::ConfirmReply pending{};
    // 마지막으로 물은 글이다.
    Text shown;
    uint32 asked = 0;
};

} // namespace mesh_details_test
