#include "RenderSceneTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Core/FileRead.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Text/String.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <World/Editor/EditorSpriteIds.h>
#include <World/Lights/DirectionalLight.generated.h>
#include <World/Lights/DirectionalLight.h>
#include <World/Lights/LightComponent.generated.h>
#include <World/Lights/LightComponent.h>
#include <World/Lights/PointLight.generated.h>
#include <World/Lights/PointLight.h>
#include <World/Lights/PointLightComponent.generated.h>
#include <World/Lights/PointLightComponent.h>
#include <World/Primitives/ShapeLineList.h>
#include <World/SceneComponent.generated.h>
#include <WorldIntegration/Components/ArrowComponent.generated.h>
#include <WorldIntegration/Components/ArrowComponent.h>

// 뷰포트 액터 아이콘의 렌더 장면·에셋 시험이다(Docs/Design/RocksStrata 45.6절): Ready 전 없음,
// Ready 뒤 sprite 하나(자리·반 크기 16·기준 0.3·흰색), 부모 scale 무시, 화면 크기 배율, 숨김, 요소
// id → 라이트 컴포넌트, 늦은 연결, 저장소 에셋과 고정 id 대조. 고른 컴포넌트의 선도 본다
// (Docs/Design/AudioSystem 3.63.14절 5).
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::test::render_scene_editor_sprite_tests_file {

using namespace rocks::test::render_scene_test_support;

constexpr uint32 SpriteTexels = 128;
// 128텍셀 아이콘의 반 크기다(0.5 × 0.25 × 128 cm).
constexpr float SpriteHalfSize = 16.0f;
constexpr float SpriteTolerance = 1.0e-4f;
constexpr Vec3d LightLocation(300.0, -40.0, 120.0);
// 라이트에서 카메라까지의 거리다(90° 시야면 배율 = 거리 × 0.0025).
constexpr double NearDistance = 100.0;
constexpr float NearScale = 0.25f;

// 고르면 구 하나를 그리는 컴포넌트다.
class SelectionLineComponent final : public SceneComponent {
    ROCKS_NATIVE_TYPE(SelectionLineComponent, SceneComponent, 0x51c7e02a9d4b4f63ull,
                      0x8e2f6ab30c7d1594ull)

public:
    static constexpr double Radius = 64.0;
    static constexpr usize LineCount = 16 * 3;

    explicit SelectionLineComponent(Allocator& allocator) noexcept : SceneComponent(allocator) {
    }

    AssetId EditorSprite() const noexcept override {
        return editor_sprites::PointLight;
    }

    void AppendEditorSelectionLines(ShapeLineList& lines) const noexcept override {
        lines.AddSphere(WorldLocation(), ShapeAxes{}, Radius, Color::Yellow());
    }
};

// 아이콘 없이 선만 있는 컴포넌트다. 가리는 선 하나와 가리지 않는 선 둘을 그린다.
class IconlessLineComponent final : public SceneComponent {
    ROCKS_NATIVE_TYPE(IconlessLineComponent, SceneComponent, 0x7a41d3c86e5f4b09ull,
                      0x9c6e10f2b8d7453aull)

public:
    static constexpr usize LineCount = 3;
    static constexpr usize ForegroundCount = 2;

    explicit IconlessLineComponent(Allocator& allocator) noexcept : SceneComponent(allocator) {
    }

    bool HasEditorSelectionLines() const noexcept override {
        return true;
    }

    void AppendEditorSelectionLines(ShapeLineList& lines) const noexcept override {
        const Vec3d start = WorldLocation();
        lines.AddLine(start, start + Vec3d(1.0, 0.0, 0.0), Color::Red());
        for (usize index = 0; index < ForegroundCount; ++index) {
            lines.Add({.start = start,
                       .end = start + Vec3d(0.0, 1.0, static_cast<double>(index)),
                       .color = Color::Red(),
                       .thickness = 3.0f,
                       .isForeground = true});
        }
    }
};

// 자리가 없는(SceneComponent가 아닌) 컴포넌트다. 고르면 선 둘을 그린다.
class PlainLineComponent final : public Component {
    ROCKS_NATIVE_TYPE(PlainLineComponent, Component, 0x2d9b64e1f07a4c38ull, 0xb15f83d2467ce90aull)

public:
    static constexpr usize LineCount = 2;

    explicit PlainLineComponent(Allocator& allocator) noexcept : Component(allocator) {
    }

    bool HasEditorSelectionLines() const noexcept override {
        return true;
    }

    void AppendEditorSelectionLines(ShapeLineList& lines) const noexcept override {
        lines.AddLine(Vec3d(), Vec3d(10.0, 0.0, 0.0), Color::White());
        lines.AddLine(Vec3d(), Vec3d(0.0, 10.0, 0.0), Color::White());
    }
};

// 라이트 바로 앞 카메라다.
uint32 NearView(void*, World&, Span<render::ViewDesc> views) noexcept {
    views[0].cameraLocation = LightLocation - Vec3d(NearDistance, 0.0, 0.0);
    views[0].renderSize = IntVec2(256, 256);
    return 1;
}

// 에디터 World를 두 번째 World로 가진 장면이다.
struct EditorSpriteRig {
    bool Begin() noexcept {
        if (!rig.StartConnection()) {
            return false;
        }

        WorldDesc desc;
        desc.name = "RenderSceneEditorSprite";
        desc.context = {0x52534553ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = kind;
        desc.subsystems = Span<const WorldSubsystemType>(rig.subsystems, SceneRigSubsystemCount);
        auto created = UniquePtr<World>::TryMake(rig.allocator, rig.allocator, rig.types, desc);
        if (!created || !created.Value()->Initialize()) {
            return false;
        }

        rig.secondWorld = Move(created.Value());
        scene = rig.secondWorld->GetSubsystem<RenderSceneSubsystem>();
        icon = &rig.resources.Ensure(editor_sprites::PointLight);
        icon->textureState = TextureRenderState::Uploading;
        icon->dimension = graphics::TextureDimension::Texture2D;
        icon->textureWidth = SpriteTexels;
        icon->textureHeight = SpriteTexels;
        return scene != nullptr;
    }

    bool Attach() noexcept {
        return scene->AttachConnection(rig.connection.Get()).IsOk();
    }

    // 한 프레임을 만들어 에디터 World의 sprite를 out에 담고 받아들인다. 실패하면 거짓이다.
    bool Frame(uint32& count, render::RenderSimpleSprite& out, bool nearView = false) noexcept {
        (void)rig.arena.Reset();
        if (!rig.secondWorld->Tick(1.0 / 60.0)) {
            return false;
        }

        rig.connection->Update();
        RenderSceneFrame frame;
        if (!rig.connection->BuildFrame(rig.arena, nearView ? &NearView : nullptr, nullptr,
                                        frame)) {
            return false;
        }

        count = 0;
        lineCount = 0;
        pickableLines = 0;
        foregroundLines = 0;
        for (const render::RendererFramePacket& packet : frame.packets) {
            if (packet.scene != scene->SceneId()) {
                continue;
            }

            for (const render::RenderSimpleElementSet& set : packet.simpleElements) {
                CHECK(set.collection == render::RenderSimpleElementCollection::Editor);
                for (const render::RenderSimpleSprite& sprite : set.sprites) {
                    out = sprite;
                    ++count;
                }

                lineCount += set.lines.Size();
                foregroundLines +=
                    set.group == render::RenderDepthGroup::Foreground ? set.lines.Size() : 0;
                for (const render::RenderSimpleLine& line : set.lines) {
                    pickableLines += line.hitProxy != 0 ? 1 : 0;
                }
            }
        }

        rig.connection->Commit(true);
        return true;
    }

    SceneRig rig;
    // 두 번째 World의 종류다. Begin 전에 바꾼다.
    WorldKind kind = WorldKind::Editor;
    RenderSceneSubsystem* scene = nullptr;
    FakeResources::Entry* icon = nullptr;
    // 마지막 프레임의 에디터 World 선 수와, 그 가운데 고르기 id가 있는 선 수다.
    usize lineCount = 0;
    usize pickableLines = 0;
    usize foregroundLines = 0;
};

TEST(EditorSprite_RenderSceneDrawsLightIcon) {
    EditorSpriteRig sprites;
    REQUIRE(sprites.Begin() && sprites.Attach());
    World& world = *sprites.rig.secondWorld;
    Transform lightAt;
    lightAt.translation = LightLocation;
    auto light = world.SpawnActor<PointLight>(SpawnParams::At(lightAt));
    REQUIRE(light);
    auto root = world.With<Actor>(light.Value(),
                                  [](Actor& value) noexcept { return value.RootComponent(); });
    REQUIRE(root);

    // 텍스처가 올라가는 동안에는 그리지 않지만 사용자는 잡는다.
    uint32 count = 0;
    render::RenderSimpleSprite sprite;
    REQUIRE(sprites.Frame(count, sprite));
    CHECK(count == 0 && sprites.icon->users == 1);

    sprites.icon->textureState = TextureRenderState::Ready;
    REQUIRE(sprites.Frame(count, sprite));
    REQUIRE(count == 1);
    CHECK((sprite.position - LightLocation).Length() <= 1.0e-6);
    CHECK(sprite.texture.slot == sprites.rig.resources.TextureSlot(editor_sprites::PointLight));
    CHECK(math::Abs(sprite.sizeX - SpriteHalfSize) <= SpriteTolerance &&
          math::Abs(sprite.sizeY - SpriteHalfSize) <= SpriteTolerance);
    CHECK(sprite.u0 == 0.0f && sprite.u1 == 1.0f && sprite.v0 == 0.0f && sprite.v1 == 1.0f);
    CHECK(sprite.color == render::RenderSimpleColor(255, 255, 255) && sprite.maskReference == 0.3f);

    // 요소 id가 가리키는 것은 라이트 컴포넌트 자신이다.
    REQUIRE(sprites.scene->NoteEditorPickFrame(7));
    const Optional<ObjectHandle> picked =
        sprites.scene->FindVisualizerComponent(7, sprite.hitProxy);
    CHECK(picked.HasValue() && picked.Value() == root.Value());

    // 아이콘은 라이트 색을 띤다(8비트 값을 선형 값으로 읽은 색).
    constexpr Color Orange(255, 128, 0, 255);
    REQUIRE(world.With<PointLightComponent>(root.Value(), [&](PointLightComponent& value) noexcept {
        return value.SetLightColor(Orange);
    }));
    REQUIRE(sprites.Frame(count, sprite));
    const Color tint = Orange.ReinterpretAsLinear().ToSRGB();
    CHECK(count == 1 && sprite.color == render::RenderSimpleColor(tint.r, tint.g, tint.b));

    // 액터를 키워도 아이콘은 그대로다(UE 절대 scale).
    REQUIRE(world.With<SceneComponent>(root.Value(), [](SceneComponent& value) noexcept {
        Transform scaled = value.RelativeTransform();
        scaled.scale = Vec3d(4.0, 4.0, 4.0);
        return value.SetRelativeTransform(scaled);
    }));
    REQUIRE(sprites.Frame(count, sprite));
    REQUIRE(count == 1);
    CHECK(math::Abs(sprite.sizeX - SpriteHalfSize) <= SpriteTolerance);

    // 가까우면 화면 크기를 지키게 줄어든다.
    REQUIRE(sprites.Frame(count, sprite, true));
    REQUIRE(count == 1);
    CHECK(math::Abs(sprite.sizeX - SpriteHalfSize * NearScale) <= SpriteTolerance);

    // 숨기면 없다. 텍스처 사용자는 그대로다.
    REQUIRE(world.With<SceneComponent>(
        root.Value(), [](SceneComponent& value) noexcept { value.SetVisibility(false); }));
    REQUIRE(sprites.Frame(count, sprite));
    CHECK(count == 0 && sprites.icon->users == 1);
    REQUIRE(sprites.scene->AttachConnection(nullptr));
}

// 그림이 바뀌면 새 텍스처가 올라올 때까지 앞 그림을 그리고, 요소 id는 그대로다. 처음 읽는
// 텍스처와 바꾸는 텍스처 모두 다 올라온 뒤 한 번만 다시 그리게 한다.
TEST(EditorSprite_RenderSceneReplacesPicture) {
    EditorSpriteRig sprites;
    REQUIRE(sprites.Begin() && sprites.Attach());
    World& world = *sprites.rig.secondWorld;
    auto light = world.SpawnActor<PointLight>();
    REQUIRE(light);
    auto root = world.With<Actor>(light.Value(),
                                  [](Actor& value) noexcept { return value.RootComponent(); });
    REQUIRE(root);
    const auto mark = [&](bool missing) noexcept {
        return world.With<LightComponent>(root.Value(), [missing](LightComponent& value) noexcept {
            value.SetEditorShadowChannelMissing(missing);
        });
    };
    FakeResources::Entry& crossed =
        sprites.rig.resources.Ensure(editor_sprites::LightNoShadowChannel);
    crossed.textureState = TextureRenderState::Loading;
    crossed.dimension = graphics::TextureDimension::Texture2D;
    crossed.textureWidth = SpriteTexels;
    crossed.textureHeight = SpriteTexels;
    const SlotHandle iconSlot = sprites.rig.resources.TextureSlot(editor_sprites::PointLight);
    const SlotHandle crossedSlot =
        sprites.rig.resources.TextureSlot(editor_sprites::LightNoShadowChannel);

    // 처음 읽는 동안에는 그림이 없고, 화면은 쉬지 않는다.
    uint32 count = 0;
    render::RenderSimpleSprite sprite;
    REQUIRE(sprites.Frame(count, sprite));
    CHECK(count == 0 && sprites.scene->IsWaitingForVisualizerTextures());
    CHECK(sprites.scene->TakeVisualizersChanged());
    CHECK(!sprites.scene->TakeVisualizersChanged());
    sprites.icon->textureState = TextureRenderState::Ready;
    CHECK(sprites.scene->TakeVisualizersChanged());
    CHECK(!sprites.scene->TakeVisualizersChanged());
    CHECK(!sprites.scene->IsWaitingForVisualizerTextures());
    REQUIRE(sprites.Frame(count, sprite));
    CHECK(count == 1 && sprite.texture.slot == iconSlot);
    CHECK(!sprites.scene->TakeVisualizersChanged());
    const uint32 element = sprite.hitProxy;

    // 새 그림을 읽는 동안 앞 그림이다. 색은 바로 바뀐다.
    REQUIRE(mark(true));
    CHECK(sprites.scene->TakeVisualizersChanged());
    REQUIRE(sprites.Frame(count, sprite));
    CHECK(count == 1 && sprite.texture.slot == iconSlot && crossed.users == 1);
    CHECK(sprites.scene->IsWaitingForVisualizerTextures() &&
          !sprites.scene->TakeVisualizersChanged());

    // 기다리는 동안 되돌리면 새 텍스처를 놓는다.
    REQUIRE(mark(false));
    REQUIRE(sprites.Frame(count, sprite));
    CHECK(count == 1 && sprite.texture.slot == iconSlot);
    (void)sprites.scene->TakeVisualizersChanged();
    CHECK(!sprites.scene->IsWaitingForVisualizerTextures());
    REQUIRE(sprites.rig.Settle());
    REQUIRE(sprites.Frame(count, sprite));
    CHECK(crossed.users == 0 && sprites.icon->users == 1);

    // 다 올라오면 새 그림이고 앞 텍스처를 놓는다.
    REQUIRE(mark(true));
    REQUIRE(sprites.Frame(count, sprite));
    (void)sprites.scene->TakeVisualizersChanged();
    crossed.textureState = TextureRenderState::Ready;
    CHECK(sprites.scene->TakeVisualizersChanged());
    REQUIRE(sprites.Frame(count, sprite));
    CHECK(count == 1 && sprite.texture.slot == crossedSlot && sprite.hitProxy == element);
    CHECK(sprite.color == render::RenderSimpleColor(255, 255, 255));
    CHECK(!sprites.scene->TakeVisualizersChanged());
    REQUIRE(sprites.rig.Settle());
    REQUIRE(sprites.Frame(count, sprite));
    CHECK(crossed.users == 1 && sprites.icon->users == 0);

    // 바꿀 그림을 읽지 못하면 그리지 않는다. 끝난 것은 한 번 알린다.
    sprites.icon->textureState = TextureRenderState::Loading;
    REQUIRE(mark(false));
    REQUIRE(sprites.Frame(count, sprite));
    CHECK(count == 1 && sprite.texture.slot == crossedSlot);
    (void)sprites.scene->TakeVisualizersChanged();
    sprites.icon->textureState = TextureRenderState::Failed;
    // 이번에는 그리는 쪽이 먼저 본다. 그래도 같은 장면의 다른 화면에 알린다.
    REQUIRE(sprites.Frame(count, sprite));
    CHECK(count == 0 && sprites.scene->IsWaitingForVisualizerTextures());
    CHECK(sprites.scene->TakeVisualizersChanged());
    CHECK(!sprites.scene->TakeVisualizersChanged());
    CHECK(!sprites.scene->IsWaitingForVisualizerTextures());

    // 지우면 두 텍스처를 모두 놓는다.
    crossed.textureState = TextureRenderState::Ready;
    sprites.icon->textureState = TextureRenderState::Ready;
    REQUIRE(sprites.Frame(count, sprite));
    crossed.textureState = TextureRenderState::Loading;
    REQUIRE(mark(true));
    REQUIRE(sprites.Frame(count, sprite));
    CHECK(count == 1 && crossed.users == 1 && sprites.icon->users == 1);
    REQUIRE(world.DestroyActor(light.Value()));
    REQUIRE(sprites.Frame(count, sprite));
    CHECK(count == 0);
    (void)sprites.scene->TakeVisualizersChanged();
    CHECK(!sprites.scene->IsWaitingForVisualizerTextures());
    REQUIRE(sprites.rig.Settle());
    REQUIRE(sprites.Frame(count, sprite));
    CHECK(crossed.users == 0 && sprites.icon->users == 0);
    REQUIRE(sprites.scene->AttachConnection(nullptr));
}

// 처음 읽는 그림이 실패해도 기다림이 끝나고 한 번 알린다. 그릴 것은 없다.
TEST(EditorSprite_RenderSceneFirstPictureFails) {
    EditorSpriteRig sprites;
    REQUIRE(sprites.Begin() && sprites.Attach());
    REQUIRE(sprites.rig.secondWorld->SpawnActor<PointLight>());
    uint32 count = 0;
    render::RenderSimpleSprite sprite;
    REQUIRE(sprites.Frame(count, sprite));
    (void)sprites.scene->TakeVisualizersChanged();
    CHECK(count == 0 && sprites.scene->IsWaitingForVisualizerTextures());

    sprites.icon->textureState = TextureRenderState::Failed;
    CHECK(sprites.scene->TakeVisualizersChanged());
    CHECK(!sprites.scene->TakeVisualizersChanged());
    CHECK(!sprites.scene->IsWaitingForVisualizerTextures());
    REQUIRE(sprites.Frame(count, sprite));
    CHECK(count == 0 && !sprites.scene->TakeVisualizersChanged());
    REQUIRE(sprites.scene->AttachConnection(nullptr));
}

// 연결보다 먼저 놓인 라이트도 연결한 뒤 첫 Tick에 아이콘이 생긴다.
TEST(EditorSprite_RenderSceneLateConnection) {
    EditorSpriteRig sprites;
    REQUIRE(sprites.Begin());
    sprites.icon->textureState = TextureRenderState::Ready;
    REQUIRE(sprites.rig.secondWorld->SpawnActor<PointLight>());
    CHECK(sprites.scene->LiveVisualizers() == 0);
    REQUIRE(sprites.Attach());
    uint32 count = 0;
    render::RenderSimpleSprite sprite;
    REQUIRE(sprites.Frame(count, sprite));
    CHECK(count == 1);
    REQUIRE(sprites.scene->AttachConnection(nullptr));
}

// 고른 컴포넌트의 선은 표시가 있는 동안만 있고, 숨기면 없으며, 눌러서 고를 수 없다. 아이콘 텍스처를
// 기다리지 않는다.
TEST(EditorSprite_RenderSceneDrawsSelectionLines) {
    EditorSpriteRig sprites;
    auto token = RegisterNativeClass<SelectionLineComponent>(sprites.rig.types);
    REQUIRE(token);
    REQUIRE(sprites.Begin() && sprites.Attach());
    World& world = *sprites.rig.secondWorld;
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    auto component = world.AddComponent<SelectionLineComponent>(actor.Value());
    REQUIRE(component);
    uint32 count = 0;
    render::RenderSimpleSprite sprite;
    REQUIRE(sprites.Frame(count, sprite));
    CHECK(sprites.lineCount == 0);

    sprites.scene->SetEditorSelection(component.Value(), EditorSelectionMark::Selected);
    REQUIRE(sprites.Frame(count, sprite));
    CHECK(count == 0 && sprites.lineCount == SelectionLineComponent::LineCount);
    sprites.icon->textureState = TextureRenderState::Ready;
    REQUIRE(sprites.Frame(count, sprite));
    CHECK(count == 1 && sprite.hitProxy != 0);
    CHECK(sprites.lineCount == SelectionLineComponent::LineCount && sprites.pickableLines == 0);

    // 같은 Actor의 다른 컴포넌트를 골라 약하게 표시됐을 때도 그린다.
    sprites.scene->SetEditorSelection(component.Value(), EditorSelectionMark::Subdued);
    REQUIRE(sprites.Frame(count, sprite));
    CHECK(sprites.lineCount == SelectionLineComponent::LineCount);

    REQUIRE(world.With<SceneComponent>(
        component.Value(), [](SceneComponent& value) noexcept { value.SetVisibility(false); }));
    REQUIRE(sprites.Frame(count, sprite));
    CHECK(sprites.lineCount == 0);
    REQUIRE(world.With<SceneComponent>(
        component.Value(), [](SceneComponent& value) noexcept { value.SetVisibility(true); }));
    sprites.scene->SetEditorSelection(component.Value(), EditorSelectionMark::None);
    REQUIRE(sprites.Frame(count, sprite));
    CHECK(count == 1 && sprites.lineCount == 0);

    REQUIRE(sprites.scene->AttachConnection(nullptr));
    sprites.rig.secondWorld.Reset();
    CHECK(sprites.rig.types.Unregister(token.Value()).IsOk());
}

// 아이콘이 없어도 HasEditorSelectionLines가 참이면 고른 동안 선을 그린다. 가리지 않는 선은 앞
// 그룹에 간다. 아이콘은 생기지 않는다.
TEST(EditorSprite_RenderSceneDrawsIconlessLines) {
    EditorSpriteRig sprites;
    auto token = RegisterNativeClass<IconlessLineComponent>(sprites.rig.types);
    REQUIRE(token);
    REQUIRE(sprites.Begin() && sprites.Attach());
    World& world = *sprites.rig.secondWorld;
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    auto component = world.AddComponent<IconlessLineComponent>(actor.Value());
    REQUIRE(component);
    uint32 count = 0;
    render::RenderSimpleSprite sprite;
    REQUIRE(sprites.Frame(count, sprite));
    CHECK(count == 0 && sprites.lineCount == 0);

    sprites.scene->SetEditorSelection(component.Value(), EditorSelectionMark::Selected);
    REQUIRE(sprites.Frame(count, sprite));
    CHECK(count == 0 && sprites.lineCount == IconlessLineComponent::LineCount);
    CHECK(sprites.foregroundLines == IconlessLineComponent::ForegroundCount);
    CHECK(sprites.pickableLines == 0);

    sprites.scene->SetEditorSelection(component.Value(), EditorSelectionMark::None);
    REQUIRE(sprites.Frame(count, sprite));
    CHECK(sprites.lineCount == 0);

    REQUIRE(sprites.scene->AttachConnection(nullptr));
    sprites.rig.secondWorld.Reset();
    CHECK(sprites.rig.types.Unregister(token.Value()).IsOk());
}

// 자리가 없는 컴포넌트도 고른 동안 선을 그린다. 시각화 칸이 없으므로 눌러서 고를 수 없다.
TEST(EditorSprite_RenderSceneDrawsPlainComponentLines) {
    EditorSpriteRig sprites;
    auto token = RegisterNativeClass<PlainLineComponent>(sprites.rig.types);
    REQUIRE(token);
    REQUIRE(sprites.Begin() && sprites.Attach());
    World& world = *sprites.rig.secondWorld;
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    auto component = world.AddComponent<PlainLineComponent>(actor.Value());
    REQUIRE(component);
    uint32 count = 0;
    render::RenderSimpleSprite sprite;
    REQUIRE(sprites.Frame(count, sprite));
    CHECK(count == 0 && sprites.lineCount == 0);

    // 표시가 바뀌어도 한 번만 그린다.
    for (const EditorSelectionMark mark :
         {EditorSelectionMark::Selected, EditorSelectionMark::Subdued,
          EditorSelectionMark::SelectedComponent}) {
        sprites.scene->SetEditorSelection(component.Value(), mark);
        REQUIRE(sprites.Frame(count, sprite));
        CHECK(count == 0 && sprites.lineCount == PlainLineComponent::LineCount);
        CHECK(sprites.pickableLines == 0 && sprites.foregroundLines == 0);
    }

    // Actor를 편집기에서 숨기면 사라진다.
    const auto setHidden = [&](bool hidden) noexcept {
        return world
            .With<Actor>(
                actor.Value(),
                [hidden](Actor& value) noexcept { value.SetTemporarilyHiddenInEditor(hidden); })
            .IsOk();
    };
    REQUIRE(setHidden(true) && sprites.Frame(count, sprite));
    CHECK(sprites.lineCount == 0);
    REQUIRE(setHidden(false) && sprites.Frame(count, sprite));
    CHECK(sprites.lineCount == PlainLineComponent::LineCount);

    sprites.scene->SetEditorSelection(component.Value(), EditorSelectionMark::None);
    REQUIRE(sprites.Frame(count, sprite));
    CHECK(sprites.lineCount == 0);

    // 고른 채 없애도 사라진다.
    sprites.scene->SetEditorSelection(component.Value(), EditorSelectionMark::Selected);
    REQUIRE(sprites.Frame(count, sprite));
    CHECK(sprites.lineCount == PlainLineComponent::LineCount);
    REQUIRE(world.DestroyComponent(component.Value()));
    REQUIRE(sprites.Frame(count, sprite));
    CHECK(sprites.lineCount == 0);

    REQUIRE(sprites.scene->AttachConnection(nullptr));
    sprites.rig.secondWorld.Reset();
    CHECK(sprites.rig.types.Unregister(token.Value()).IsOk());
}

// 편집 World가 아니면 표시가 있어도 그리지 않는다.
TEST(EditorSprite_PlainComponentLinesNeedEditorWorld) {
    EditorSpriteRig sprites;
    sprites.kind = WorldKind::Tryout;
    auto token = RegisterNativeClass<PlainLineComponent>(sprites.rig.types);
    REQUIRE(token);
    REQUIRE(sprites.Begin() && sprites.Attach());
    World& world = *sprites.rig.secondWorld;
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    auto component = world.AddComponent<PlainLineComponent>(actor.Value());
    REQUIRE(component);
    sprites.scene->SetEditorSelection(component.Value(), EditorSelectionMark::Selected);
    uint32 count = 0;
    render::RenderSimpleSprite sprite;
    REQUIRE(sprites.Frame(count, sprite));
    CHECK(sprites.lineCount == 0);

    REQUIRE(sprites.scene->AttachConnection(nullptr));
    sprites.rig.secondWorld.Reset();
    CHECK(sprites.rig.types.Unregister(token.Value()).IsOk());
}

// 편집기가 잠시 보이는 Actor(SpawnParams::editorPreview)는 그리되 고르지 않는다: 아이콘은 요소 id가
// 없고 메시는 고를 수 없는 플래그를 갖는다. 연결이 늦어도 그린다(다시 훑기가 넘긴다).
TEST(EditorSprite_RenderSceneDrawsPreviewUnpickable) {
    EditorSpriteRig sprites;
    REQUIRE(sprites.Begin());
    World& world = *sprites.rig.secondWorld;
    SpawnParams params;
    params.editorPreview = true;
    REQUIRE(world.SpawnActor<PointLight>(params));
    sprites.rig.resources.meshReady = true;
    sprites.rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    ObjectHandle previewActor;
    ObjectHandle placedActor;
    const ObjectHandle previewMesh =
        sprites.rig.AddMeshTo(world, previewActor, MaterialAsset, params);
    const ObjectHandle placedMesh = sprites.rig.AddMeshTo(world, placedActor, MaterialAsset);
    REQUIRE(!previewMesh.IsNull() && !placedMesh.IsNull());
    REQUIRE(sprites.Attach());
    sprites.icon->textureState = TextureRenderState::Ready;

    uint32 icons = 0;
    uint32 pickable = 0;
    uint32 unpickable = 0;
    for (uint32 frameIndex = 0; frameIndex < 3 && unpickable == 0; ++frameIndex) {
        (void)sprites.rig.arena.Reset();
        REQUIRE(world.Tick(1.0 / 60.0));
        sprites.rig.connection->Update();
        RenderSceneFrame frame;
        REQUIRE(sprites.rig.connection->BuildFrame(sprites.rig.arena, nullptr, nullptr, frame));
        for (const render::RendererFramePacket& packet : frame.packets) {
            if (packet.scene != sprites.scene->SceneId()) {
                continue;
            }

            for (const render::RenderInstanceAdd& add : packet.changes.adds) {
                const bool excluded =
                    (add.desc.flags & render::RenderInstanceEditorUnpickable) != 0;
                CHECK((add.desc.flags & render::RenderInstanceVisible) != 0);
                ++(excluded ? unpickable : pickable);
            }

            for (const render::RenderSimpleElementSet& set : packet.simpleElements) {
                for (const render::RenderSimpleSprite& sprite : set.sprites) {
                    CHECK(sprite.hitProxy == 0);
                    ++icons;
                }
            }
        }

        sprites.rig.connection->Commit(true);
    }

    CHECK(icons != 0);
    CHECK(unpickable == 1 && pickable == 1);
    REQUIRE(sprites.scene->AttachConnection(nullptr));
}

// Directional Light의 화살표: 텍스처가 없어도 그리고, 라이트가 보는 쪽으로 80 cm이며, 라이트
// 색이고, 액터 scale을 따르지 않는다. 요소 id는 아이콘과 같다(라이트 컴포넌트).
TEST(EditorSprite_RenderSceneDrawsDirectionArrow) {
    EditorSpriteRig sprites;
    REQUIRE(sprites.Begin() && sprites.Attach());
    World& world = *sprites.rig.secondWorld;
    Transform lightAt;
    lightAt.translation = LightLocation;
    lightAt.rotation = Rotator(0.0, 90.0, 0.0).ToQuaternion();
    lightAt.scale = Vec3d(3.0, 3.0, 3.0);
    auto light = world.SpawnActor<DirectionalLight>(SpawnParams::At(lightAt));
    REQUIRE(light);
    (void)sprites.rig.arena.Reset();
    REQUIRE(world.Tick(1.0 / 60.0));
    sprites.rig.connection->Update();
    RenderSceneFrame frame;
    REQUIRE(sprites.rig.connection->BuildFrame(sprites.rig.arena, nullptr, nullptr, frame));
    const render::RenderSimpleElementSet* set = nullptr;
    for (const render::RendererFramePacket& packet : frame.packets) {
        if (packet.scene == sprites.scene->SceneId() && packet.simpleElements.Size() == 1) {
            set = &packet.simpleElements[0];
        }
    }

    REQUIRE(set != nullptr && !set->triangles.IsEmpty() && set->sprites.IsEmpty());
    // 루트의 기본 기울기(DirectionalLight::DefaultPitchDegrees)에 스폰 yaw 90°가 곱해진 방향이다.
    const Vec3d forward =
        (lightAt.rotation *
         Rotator<double>(DirectionalLight::DefaultPitchDegrees, 0.0, 0.0).ToQuaternion())
            .GetAxisX();
    double farthest = 0.0;
    for (const render::RenderSimpleTriangle& triangle : set->triangles) {
        for (const uint32 color : triangle.colors) {
            CHECK(color == render::RenderSimpleColor(255, 255, 255, 255));
        }
        CHECK(triangle.hitProxy == set->triangles[0].hitProxy && triangle.hitProxy != 0);
        farthest = math::Max(farthest, Dot(triangle.a - LightLocation, forward));
    }

    CHECK(math::Abs(farthest - ArrowComponent::DefaultArrowLength) <= 1.0e-3);
    sprites.rig.connection->Commit(true);
    REQUIRE(sprites.scene->AttachConnection(nullptr));
}

// 저장소의 Engine/ 아래 파일 relative를 읽는다.
bool ReadEngineFile(StringView relative, Allocator& allocator, Array<uint8>& out) noexcept {
    // 파일 이름과 디렉터리 넷(Tests·WorldIntegration·Runtime·Source)을 걷어 낸다. __FILE__가 뿌리
    // 기준 상대 경로면(-fmacro-prefix-map) 앞부분이 "Engine/"이 된다(작업 디렉터리 = 저장소 뿌리).
    constexpr uint32 LevelsBelowEngine = 5;
    constexpr uint64 MaxEngineFileBytes = 1024u * 1024u;
    const StringView source(__FILE__);
    usize cut = source.ByteCount();
    for (uint32 level = 0; level < LevelsBelowEngine && cut > 0; ++level) {
        --cut;
        while (cut > 0 && source.Data()[cut - 1] != '/' && source.Data()[cut - 1] != '\\') {
            --cut;
        }
    }

    String path(allocator);
    bool existed = false;
    return path.TryAssign(StringView(source.Data(), cut)).IsOk() &&
           path.TryAppend(relative).IsOk() &&
           ReadWholeFile(platform::PhysicalFileSystem(), path.View(), MaxEngineFileBytes, out,
                         existed)
               .IsOk() &&
           existed;
}

// 고정 id 테이블의 모든 그림이 저장소에 있고 128×128 원본이다. 게임 쿠킹의 필수 항목이 아니다.
TEST(EditorSprites_EngineAssets) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready() && RegisterTextureTypes(env.modules));
    Array<uint8> content(env.allocator);
    REQUIRE(ReadEngineFile("Config/EngineContent.json5", env.allocator, content));
    CHECK(!StringView(reinterpret_cast<const char*>(content.Data()), content.Size())
               .Contains("/Engine/Editor/Sprites"));
    for (const editor_sprites::NamedSprite& sprite : editor_sprites::All) {
        String path(env.allocator);
        REQUIRE(path.TryAssign("Content/Editor/Sprites/") && path.TryAppend(sprite.name) &&
                path.TryAppend(".rasset"));
        Array<uint8> bytes(env.allocator);
        REQUIRE(ReadEngineFile(path.View(), env.allocator, bytes));
        Array<uint8> files[1] = {Move(bytes)};
        RootRef<Object> roots[1];
        ObjectHandle handles[1];
        REQUIRE(asset_test::LoadAll(env, *env.target, files, PackageKind::Editor, nullptr, roots,
                                    handles));
        ObjectRegistry& target = *env.target;
        auto found = target.FindObject(target.OwnerAccess(), handles[0], StringView());
        REQUIRE(found);
        const Texture* texture = asset_test::Pointer<Texture>(target, found.Value());
        REQUIRE(texture != nullptr);
        CHECK(texture->Id() == sprite.id);
        CHECK(texture->source.sizeX == SpriteTexels && texture->source.sizeY == SpriteTexels);
        CHECK(texture->srgb == 1 && texture->lodGroup == TextureGroup::UI);
    }
}

} // namespace rocks::test::render_scene_editor_sprite_tests_file

#endif
