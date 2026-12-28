#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Error.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Object/ClassRef.h>
#include <Object/NativeClass.h>
#include <Object/TypeRegistry.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Brushes/TerrainBrush.generated.h>
#include <Terrain/EditLayers/TerrainStandardLayer.generated.h>
#include <TerrainEditor/TerrainEditorBrushes.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

#include "../../../Runtime/Terrain/Tests/TerrainBrushTestSupport.h"
#include "../Private/ScriptBrush/TerrainScriptBrushEditing.h"
#include "../Private/ScriptBrush/TerrainScriptBrushEntry.h"
#include "../Private/ScriptBrush/TerrainScriptBrushList.h"
#include "TerrainLayerRowsTestSupport.h"

// 스크립트 brush의 도구와 화면을 시험하는 장면이다(Docs/Design/Terrain 18.10절).
namespace rocks::test::terrain_editor::script_brush_support {

using namespace layer_rows_support;

// 놓아도 아무것도 바꾸지 않는 brush다.
class TestIdleTerrainBrush final : public TerrainBrush {
    ROCKS_NATIVE_TYPE(TestIdleTerrainBrush, TerrainBrush, 0x7465727261627273ull,
                      0x9d41c7f05e2ab838ull)

public:
    explicit TestIdleTerrainBrush(Allocator& allocator) noexcept : TerrainBrush(allocator) {
    }

protected:
    Result<void> OnPlaced() noexcept override {
        return SetAffectsHeight(false);
    }
};

// 시험 brush의 형이다. 장면이 지형의 형을 등록한 뒤 Register하고, 장면보다 먼저 만들어 나중에 푼다.
class ScriptBrushTypes final {
public:
    explicit ScriptBrushTypes(AssetEnv& env) noexcept : env_(env) {
    }

    ~ScriptBrushTypes() {
        if (isIdleReady_) {
            CHECK(env_.types.Unregister(idle_));
        }
    }

    ScriptBrushTypes(const ScriptBrushTypes&) = delete;
    ScriptBrushTypes& operator=(const ScriptBrushTypes&) = delete;

    bool Register() noexcept {
        auto made = UniquePtr<TerrainBrushTypes>::TryMake(env_.allocator, env_.types, none_);
        auto idle = RegisterNativeClass<TestIdleTerrainBrush>(env_.types);
        if (!made || !idle) {
            return false;
        }

        shared_ = Move(made.Value());
        idle_ = idle.Value();
        isIdleReady_ = true;
        return true;
    }

private:
    AssetEnv& env_;
    // 장면이 World를 갖는다.
    UniquePtr<World> none_;
    UniquePtr<TerrainBrushTypes> shared_;
    TypeRegistrationToken idle_{};
    bool isIdleReady_ = false;
};

// Script Brush 도구를 켜고 패널을 만든 장면이다. Base는 칠 layer 목록이 있는 패널의 장면이다.
template <typename Base>
struct ScriptBrushSceneOf : Base {
    using Base::Level;
    using Base::Mode;
    using Base::Settle;
    using Base::Show;
    using Base::tools;

    using Base::Base;

    bool StartBrushes(AssetEnv& env, ScriptBrushTypes& types) noexcept {
        return this->StartLayers(env) && types.Register() &&
               Mode()->SetTool(TerrainToolKind::ScriptBrush) && this->MakePanel() && this->Update();
    }

    World& GetWorld() noexcept {
        return tools.setup.GetWorld();
    }

    ObjectHandle Owner() noexcept {
        return this->Info().Owner();
    }

    TerrainScriptBrushEditing& Brushes() noexcept {
        return Mode()->ScriptBrushes();
    }

    TerrainEditorMerge& Merge() noexcept {
        return *tools.setup.service.Find(GetWorld());
    }

    // 도구의 클래스 칸을 채운다.
    bool PickClass(TypeId type) noexcept {
        return Mode()->Settings().PlaceScriptBrush(ClassRef<TerrainBrush>(type)).IsOk() && Settle();
    }

    TypeId PickedClass() noexcept {
        TypeId type{};
        this->WithSettings([&](const TerrainToolSettings& settings) noexcept {
            type = settings.scriptBrush.Id();
        });
        return type;
    }

    // key 칸 가운데를 누르고 뗀다. 도구가 누름을 가졌는지다.
    bool ClickCell(IntVec2 key) noexcept {
        const auto pointer = this->At(key);
        const bool isTaken = this->Press(pointer);
        this->Release(pointer);
        return isTaken && Settle();
    }

    // 명령으로 brush를 고른 edit layer에 놓는다.
    ObjectHandle Place(IntVec2 key = IntVec2(1, 1)) noexcept {
        const ObjectHandle made =
            Brushes().Place(ObjectTypeIdOf<TestTerrainBrush>(), ToolScene::CellPoint(key));
        CHECK(!made.IsNull());
        CHECK(Settle());
        return made;
    }

    // 지형에 붙지 않은 brush를 기록 없이 만든다.
    ObjectHandle AddLoose(StringView label) noexcept {
        auto scope = Level().BeginUnrecorded();
        SpawnParams params;
        params.level = tools.setup.level.levels->Level();
        auto made = GetWorld().template SpawnActor<TestTerrainBrush>(params);
        CHECK(scope && made);
        if (!made) {
            return {};
        }

        Read(made.Value(), [&](TestTerrainBrush& brush) noexcept {
            CHECK(brush.SetLabel(label));
            CHECK(brush.MarkPlaced());
        });
        return made.Value();
    }

    template <class Call>
    void Read(ObjectHandle brush, Call&& call) noexcept {
        CHECK(GetWorld().template With<TestTerrainBrush>(brush, call));
    }

    bool IsAlive(ObjectHandle brush) noexcept {
        return GetWorld().template With<TerrainBrush>(brush, [](TerrainBrush&) noexcept {}).IsOk();
    }

    Guid LayerOf(ObjectHandle brush) noexcept {
        Guid layer{};
        Read(brush, [&](TestTerrainBrush& value) noexcept { layer = value.EditLayer(); });
        return layer;
    }

    // 고른 edit layer의 brush들이 brushes와 같은 차례인지다.
    bool Lists(Span<const ObjectHandle> brushes) noexcept {
        if (!Mode()->ScriptBrushList().Refresh()) {
            return false;
        }

        const Span<const TerrainScriptBrushEntry> entries = Mode()->ScriptBrushList().Entries();
        bool isSame = entries.Size() == brushes.Size();
        for (usize index = 0; isSame && index < brushes.Size(); ++index) {
            isSame = entries[index].brush == brushes[index];
        }

        return isSame;
    }

    const TerrainScriptBrushEntry& Entry(ObjectHandle brush) noexcept {
        static const TerrainScriptBrushEntry none;
        CHECK(Mode()->ScriptBrushList().Refresh());
        const TerrainScriptBrushEntry* const entry = Mode()->ScriptBrushList().Find(brush);
        CHECK(entry != nullptr);
        return entry != nullptr ? *entry : none;
    }

    Span<const ObjectHandle> Selected() noexcept {
        return tools.setup.level.levels->Document()->Selection().Elements();
    }

    bool SelectsOnly(ObjectHandle actor) noexcept {
        return Selected().Size() == 1 && Selected()[0] == actor;
    }

    // 표준 layer 하나를 맨 위에 만들고 고른다.
    Guid AddLayer() noexcept {
        const Guid layer = Mode()->EditLayers().Create(ObjectTypeIdOf<TerrainStandardLayer>());
        CHECK((layer != Guid{}));
        CHECK(Settle());
        return layer;
    }

    // 마지막 명령이 text라는 까닭으로 하지 못했는지다.
    bool Refuses(StringView text) noexcept {
        const Optional<TerrainEditNotice>& notice = Brushes().Notice();
        return notice && PanelShowsAs(notice->message, text);
    }

    usize Undos() noexcept {
        return Level().UndoCount();
    }
};

using ScriptBrushScene = ScriptBrushSceneOf<LayerRowsScene>;

} // namespace rocks::test::terrain_editor::script_brush_support

#endif // ROCKS_WITH_EDITOR_DATA
