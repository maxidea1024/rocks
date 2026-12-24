#include <Core/Containers/Array.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <MaterialSchema/MaterialArtifact.h>
#include <MaterialSchema/MaterialParameterInfo.h>
#include <MaterialSchema/MaterialShaderTraits.h>
#include <TestSupport/Test.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiCore/Rendering/SurfaceRecorder.h>
#include <UiCore/Rendering/UiDrawBuffer.h>
#include <UiFramework/Effects/OffscreenLayer.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Materials/MaterialBrush.h>

// OffscreenLayer effect 머티리얼 시험이다(Docs/Design/UiToolkit 41.14절 b6): 보관 표면을 텍스처
// 파라미터 런타임 칸에 잇기, 이름 없는 연결, 실패·블렌드·죽은 렌더러 Warning 한 번, 칸 비우기 규칙,
// premultiplied 정점 색, MaterialBrush 블렌드.
using namespace rocks;
using namespace rocks::ui;

namespace offscreen_layer_effect_tests_file {

// 시험 표의 slot이다(parameterId 순).
enum Slot : uint32 {
    GlowSlot,
    SurfaceSlot,
    NoiseSlot
};

// 레이어 Warning을 센다(이 범위 동안 Log::*가 여기로 간다).
struct LayerWarnings {
    LayerWarnings() noexcept : logs(logAllocator, Config()), installed(logs) {
        started = logs.Start().IsOk() && logs.AddSink(sink).IsOk();
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Warning;
        return config;
    }

    uint32 Count() noexcept {
        (void)logs.Pump();
        return sink.layer;
    }

    class Sink final : public RuntimeLogSink {
    public:
        Result<void> Write(const LogEvent& event) noexcept override {
            if (event.level >= LogLevel::Warning &&
                event.category == "UiFramework.OffscreenLayer") {
                ++layer;
            }

            return Result<void>::Success();
        }

        uint32 layer = 0;
    };

    Sink sink;
    SystemAllocator logAllocator;
    LogSystem logs;
    LogInstallScope installed;
    bool started = false;
};

// 이름 pool·Null 렌더러와 파라미터 표(Glow Scalar, Surface Texture, Noise Texture)다.
struct Bench {
    Bench() noexcept : names(allocator), parameters(allocator), artifacts(allocator) {
    }

    bool Build() noexcept {
        auto renderer = UniquePtr<NullUiRenderer>::TryMake(allocator, allocator);
        if (!names.Initialize() || !renderer ||
            !AddParameter(material::MaterialParameterType::Scalar, "Glow") ||
            !AddParameter(material::MaterialParameterType::Texture, "Surface") ||
            !AddParameter(material::MaterialParameterType::Texture, "Noise")) {
            return false;
        }

        nullRenderer = Move(renderer.Value());
        return true;
    }

    bool AddParameter(material::MaterialParameterType type, StringView text) noexcept {
        if (!parameters.TryEmplaceBack(allocator)) {
            return false;
        }

        material::MaterialParameterInfo& parameter = parameters.Last();
        parameter.key.parameterId = Guid{0x20 + parameters.Size(), 1};
        parameter.type = type;
        parameter.texture =
            type == material::MaterialParameterType::Texture ? 0 : material::NoMaterialReference;
        auto interned = names.TryIntern(text);
        if (!interned) {
            return false;
        }

        parameter.name = interned.Value();
        return true;
    }

    // 블렌드 blend인 artifact를 하나 더한다.
    bool AddArtifact(BlendMode blend) noexcept {
        material::MaterialShaderTraits traits(allocator);
        traits.domain = MaterialDomain::UserInterface;
        traits.blendMode = blend;
        if (!artifacts.TryEmplaceBack(allocator)) {
            return false;
        }

        return static_cast<bool>(
            material::WriteMaterialShaderTraits(traits, artifacts.Last().traits));
    }

    // parameterCount개 앞 파라미터(1이면 Glow만, 2면 Surface까지, 3이면 Noise까지)와 지금
    // artifact로 brush를 만든다.
    Result<SharedPtr<MaterialBrush>> MakeBrush(usize parameterCount = 2) noexcept {
        UiMaterialDesc desc;
        desc.parameters = parameters.View().Slice(0, parameterCount);
        desc.artifacts = artifacts.View();
        desc.referencedTextureCount = 1;
        desc.textures = baseTextures;
        return MaterialBrush::TryCreate(*nullRenderer, desc, allocator);
    }

    Name Intern(StringView text) noexcept {
        auto interned = names.TryIntern(text);
        return interned ? interned.Value() : Name{};
    }

    SystemAllocator allocator;
    NamePool names;
    Array<material::MaterialParameterInfo> parameters;
    Array<material::MaterialArtifact> artifacts;
    UiTextureId baseTextures[1] = {UiTextureId{7, 1}};
    UniquePtr<NullUiRenderer> nullRenderer;
};

UiTextureId SlotTexture(const MaterialBrush& brush, uint32 slot) noexcept {
    auto texture = brush.GetTexture(slot);
    return texture ? texture.Value() : UiTextureId{0xFFFF, 0xFFFF};
}

const UiTextureId FirstSurface{9, 1};
const UiTextureId SecondSurface{10, 1};

// 레이어를 한 번 그린다(연결 실패 Warning은 그리기 때 난다).
bool PaintOnce(const OffscreenLayer& layer, Allocator& allocator) noexcept {
    PaintList painted(allocator);
    return static_cast<bool>(layer.Paint(painted, 0));
}

// 연결: 이름 없는 유일한 Texture 파라미터 칸에 표면 id가 들어가고 머티리얼 상자를 premultiplied
// 정점 색으로 그린다. 표면 교체는 칸을 바꾸고 해제는 비운다. 표면이 없으면 효과가 있어도 그리지
// 않는다.
TEST(UiFramework_OffscreenLayerEffectBindsSurface) {
    LayerWarnings warnings;
    REQUIRE(warnings.started);
    Bench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.AddArtifact(BlendMode::AlphaComposite));
    auto brush = bench.MakeBrush();
    REQUIRE(brush);
    MaterialBrush& effect = *brush.Value();

    OffscreenLayer layer(bench.allocator);
    REQUIRE(layer.Arrange(Geometry::Root({30, 10}, {})));
    layer.SetEffectMaterial(brush.Value());
    CHECK(layer.GetEffectMaterial().Get() == &effect);
    CHECK(layer.IsEffectBound());
    PaintList painted(bench.allocator);
    REQUIRE(layer.Paint(painted, 0));
    CHECK(painted.Boxes().IsEmpty());

    layer.SetRetainedTexture(FirstSurface);
    CHECK(SlotTexture(effect, SurfaceSlot) == FirstSurface);
    REQUIRE(layer.SetEffectTint(LinearColor(1, 0.5f, 0.25f, 1)));
    REQUIRE(layer.SetRenderOpacity(0.5f));
    REQUIRE(layer.Paint(painted, 0));
    REQUIRE(painted.Boxes().Size() == 1);
    const PaintBox& box = painted.Boxes()[0];
    CHECK(box.material == effect.Id());
    CHECK(box.resource.IsNull());
    CHECK(box.premultiplyVertexColor);
    // 상속 불투명도를 곱한 뒤 premultiply한다.
    DrawBatch batch(bench.allocator);
    REQUIRE(batch.Build(painted));
    REQUIRE(!batch.Vertices().IsEmpty());
    const LinearColor color = batch.Vertices()[0].color;
    CHECK(color.r == 0.5f && color.g == 0.25f && color.b == 0.125f && color.a == 0.5f);

    layer.SetRetainedTexture(SecondSurface);
    CHECK(SlotTexture(effect, SurfaceSlot) == SecondSurface);
    layer.SetRetainedTexture({});
    CHECK(SlotTexture(effect, SurfaceSlot).IsNull());
    painted.Clear();
    REQUIRE(layer.Paint(painted, 0));
    CHECK(painted.Boxes().IsEmpty());
    CHECK(warnings.Count() == 0);
}

// 보관을 끄면 자식을 바로 그리므로 effect 머티리얼도 쓰지 않는다. 다시 켜면 새 표면으로 이어
// 그린다(53.10.3절).
TEST(UiFramework_OffscreenLayerWithoutRetainingDropsEffect) {
    LayerWarnings warnings;
    REQUIRE(warnings.started);
    Bench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.AddArtifact(BlendMode::AlphaComposite));
    auto brush = bench.MakeBrush();
    REQUIRE(brush);
    OffscreenLayer layer(bench.allocator);
    REQUIRE(layer.Arrange(Geometry::Root({30, 10}, {})));
    layer.SetEffectMaterial(brush.Value());
    layer.SetRetainedTexture(FirstSurface);
    PaintList painted(bench.allocator);
    REQUIRE(layer.Paint(painted, 0));
    REQUIRE(painted.Boxes().Size() == 1);

    layer.SetRetainRendering(false);
    painted.Clear();
    REQUIRE(layer.Paint(painted, 0));
    CHECK(painted.Boxes().IsEmpty());

    layer.SetRetainRendering(true);
    layer.SetRetainedTexture(SecondSurface);
    painted.Clear();
    REQUIRE(layer.Paint(painted, 0));
    REQUIRE(painted.Boxes().Size() == 1);
    CHECK(painted.Boxes()[0].material == brush.Value()->Id());
    CHECK(SlotTexture(*brush.Value(), SurfaceSlot) == SecondSurface);
    CHECK(warnings.Count() == 0);
}

// 같은 brush·이름 다시 넣기와 tint 반복은 갱신도 Warning도 늘리지 않는다(41.14절 2항).
TEST(UiFramework_OffscreenLayerEffectRepeatIsQuiet) {
    LayerWarnings warnings;
    REQUIRE(warnings.started);
    Bench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.AddArtifact(BlendMode::Translucent));
    auto brush = bench.MakeBrush(3);
    REQUIRE(brush);
    OffscreenLayer layer(bench.allocator);
    REQUIRE(layer.Arrange(Geometry::Root({8, 8}, {})));
    layer.SetRetainedTexture(FirstSurface);
    // 텍스처 파라미터가 둘이라 이름 없이는 못 잇는다 — 블렌드 Warning은 붙일 때, 연결 Warning은
    // 그릴 때 하나씩이다.
    layer.SetEffectMaterial(brush.Value());
    CHECK(!layer.IsEffectBound());
    CHECK(warnings.Count() == 1);
    REQUIRE(PaintOnce(layer, bench.allocator));
    CHECK(warnings.Count() == 2);
    const uint64 updates = bench.nullRenderer->Statistics().materialUpdates;
    for (uint32 frame = 0; frame < 3; ++frame) {
        layer.SetEffectMaterial(brush.Value());
        layer.SetTextureParameter({});
        REQUIRE(layer.SetEffectTint(LinearColor(1, 1, 1, 0.5f + 0.1f * frame)));
        REQUIRE(PaintOnce(layer, bench.allocator));
    }

    CHECK(bench.nullRenderer->Statistics().materialUpdates == updates);
    CHECK(warnings.Count() == 2);
    // 표면이 바뀌어 다시 시도해도 같은 열쇠는 다시 찍지 않는다.
    layer.SetRetainedTexture(SecondSurface);
    REQUIRE(PaintOnce(layer, bench.allocator));
    CHECK(warnings.Count() == 2);

    layer.SetTextureParameter(bench.Intern("Noise"));
    CHECK(layer.IsEffectBound());
    CHECK(SlotTexture(*brush.Value(), NoiseSlot) == SecondSurface);
    const uint64 bound = bench.nullRenderer->Statistics().materialUpdates;
    layer.SetTextureParameter(bench.Intern("Noise"));
    REQUIRE(PaintOnce(layer, bench.allocator));
    CHECK(bench.nullRenderer->Statistics().materialUpdates == bound);
    CHECK(warnings.Count() == 2);
}

// UE 순서(효과 먼저, 이름 나중)는 중간 상태로 경고하지 않는다(구현 리뷰 5).
TEST(UiFramework_OffscreenLayerEffectThenNameIsQuiet) {
    LayerWarnings warnings;
    REQUIRE(warnings.started);
    Bench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.AddArtifact(BlendMode::AlphaComposite));
    auto brush = bench.MakeBrush(3);
    REQUIRE(brush);
    OffscreenLayer layer(bench.allocator);
    REQUIRE(layer.Arrange(Geometry::Root({8, 8}, {})));
    layer.SetRetainedTexture(FirstSurface);
    layer.SetEffectMaterial(brush.Value());
    layer.SetTextureParameter(bench.Intern("Surface"));
    CHECK(layer.IsEffectBound());
    CHECK(SlotTexture(*brush.Value(), SurfaceSlot) == FirstSurface);
    REQUIRE(PaintOnce(layer, bench.allocator));
    CHECK(warnings.Count() == 0);
}

// 효과 교체·이름 교체·요소 소멸은 옛 칸에 이 레이어가 넣은 표면 id만 비운다(사용자가 넣은 다른
// 텍스처는 그대로 — 41.14절 3항).
TEST(UiFramework_OffscreenLayerEffectReleasesOnlyItsSurface) {
    Bench bench;
    REQUIRE(bench.Build());
    auto first = bench.MakeBrush();
    auto second = bench.MakeBrush();
    REQUIRE(first && second);
    {
        OffscreenLayer layer(bench.allocator);
        layer.SetRetainedTexture(FirstSurface);
        layer.SetEffectMaterial(first.Value());
        CHECK(SlotTexture(*first.Value(), SurfaceSlot) == FirstSurface);
        layer.SetEffectMaterial(second.Value());
        CHECK(SlotTexture(*first.Value(), SurfaceSlot).IsNull());
        CHECK(SlotTexture(*second.Value(), SurfaceSlot) == FirstSurface);

        // 사용자가 칸을 덮어쓰면 교체가 지우지 않는다.
        const UiTextureId user{5, 1};
        REQUIRE(second.Value()->SetTexture(SurfaceSlot, user));
        layer.SetEffectMaterial({});
        CHECK(SlotTexture(*second.Value(), SurfaceSlot) == user);
        CHECK(!layer.IsEffectBound());
    }

    // 요소 소멸이 칸을 비운다(brush는 위젯처럼 밖에서 쥐고 있다).
    auto owned = SharedPtr<OffscreenLayer>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(owned);
    owned.Value()->SetRetainedTexture(SecondSurface);
    owned.Value()->SetEffectMaterial(first.Value());
    CHECK(SlotTexture(*first.Value(), SurfaceSlot) == SecondSurface);
    owned.Value().Reset();
    CHECK(SlotTexture(*first.Value(), SurfaceSlot).IsNull());

    // 두 레이어가 brush를 나누면 마지막 연결이 이긴다(적은 동작 — 한 brush는 레이어 하나).
    OffscreenLayer left(bench.allocator);
    OffscreenLayer right(bench.allocator);
    left.SetRetainedTexture(FirstSurface);
    right.SetRetainedTexture(SecondSurface);
    left.SetEffectMaterial(first.Value());
    right.SetEffectMaterial(first.Value());
    CHECK(SlotTexture(*first.Value(), SurfaceSlot) == SecondSurface);
}

// 연결 실패: 없는 이름(NotFound), Scalar 이름(TypeMismatch), 다른 pool 이름(WrongContext), 텍스처
// 파라미터 없음 — 열쇠마다 Warning 한 번, 상자는 효과 없이 resource로 그린다.
TEST(UiFramework_OffscreenLayerEffectBindFailures) {
    LayerWarnings warnings;
    REQUIRE(warnings.started);
    Bench bench;
    REQUIRE(bench.Build());
    auto brush = bench.MakeBrush();
    auto glowOnly = bench.MakeBrush(1);
    REQUIRE(brush && glowOnly);
    NamePool otherNames(bench.allocator);
    REQUIRE(otherNames.Initialize());
    auto foreign = otherNames.TryIntern("Surface");
    REQUIRE(foreign);

    OffscreenLayer layer(bench.allocator);
    REQUIRE(layer.Arrange(Geometry::Root({8, 8}, {})));
    layer.SetRetainedTexture(FirstSurface);
    layer.SetTextureParameter(bench.Intern("Missing"));
    layer.SetEffectMaterial(brush.Value());
    CHECK(!layer.IsEffectBound());
    CHECK(warnings.Count() == 0);
    PaintList painted(bench.allocator);
    REQUIRE(layer.Paint(painted, 0));
    REQUIRE(painted.Boxes().Size() == 1);
    CHECK(painted.Boxes()[0].resource == FirstSurface);
    CHECK(painted.Boxes()[0].material.IsNull());
    CHECK(!painted.Boxes()[0].premultiplyVertexColor);

    REQUIRE(PaintOnce(layer, bench.allocator));
    CHECK(warnings.Count() == 1);

    layer.SetTextureParameter(bench.Intern("Glow"));
    CHECK(!layer.IsEffectBound());
    REQUIRE(PaintOnce(layer, bench.allocator));
    CHECK(warnings.Count() == 2);
    layer.SetTextureParameter(foreign.Value());
    CHECK(!layer.IsEffectBound());
    REQUIRE(PaintOnce(layer, bench.allocator));
    CHECK(warnings.Count() == 3);
    layer.SetTextureParameter({});
    CHECK(layer.IsEffectBound());
    REQUIRE(PaintOnce(layer, bench.allocator));
    CHECK(warnings.Count() == 3);
    layer.SetEffectMaterial(glowOnly.Value());
    CHECK(!layer.IsEffectBound());
    REQUIRE(PaintOnce(layer, bench.allocator));
    CHECK(warnings.Count() == 4);
    CHECK(SlotTexture(*brush.Value(), SurfaceSlot).IsNull());
}

// 블렌드: AlphaComposite가 아니면 brush마다 Warning 한 번(떼었다 붙여도), 그래도 머티리얼로 그린다.
// MaterialBrush 블렌드는 artifact가 없으면 NotFound, artifact끼리 다르면 CorruptData다.
TEST(UiFramework_OffscreenLayerEffectBlendWarning) {
    LayerWarnings warnings;
    REQUIRE(warnings.started);
    Bench bench;
    REQUIRE(bench.Build());
    auto none = bench.MakeBrush();
    REQUIRE(none);
    auto unknown = none.Value()->GetBlendMode();
    REQUIRE(!unknown);
    CHECK(unknown.Error() == ErrorCode::NotFound);

    REQUIRE(bench.AddArtifact(BlendMode::Translucent));
    auto translucent = bench.MakeBrush();
    REQUIRE(translucent);
    auto blend = translucent.Value()->GetBlendMode();
    REQUIRE(blend);
    CHECK(blend.Value() == BlendMode::Translucent);

    OffscreenLayer layer(bench.allocator);
    REQUIRE(layer.Arrange(Geometry::Root({8, 8}, {})));
    layer.SetRetainedTexture(FirstSurface);
    layer.SetEffectMaterial(translucent.Value());
    CHECK(warnings.Count() == 1);
    CHECK(layer.IsEffectBound());
    PaintList painted(bench.allocator);
    REQUIRE(layer.Paint(painted, 0));
    REQUIRE(painted.Boxes().Size() == 1);
    CHECK(painted.Boxes()[0].material == translucent.Value()->Id());
    layer.SetEffectMaterial({});
    layer.SetEffectMaterial(translucent.Value());
    CHECK(warnings.Count() == 1);

    // 다른 블렌드 artifact가 섞이면 CorruptData(진단하지 않는다 — 렌더 표가 알린다).
    REQUIRE(bench.AddArtifact(BlendMode::AlphaComposite));
    auto mixed = bench.MakeBrush();
    REQUIRE(mixed);
    auto corrupt = mixed.Value()->GetBlendMode();
    REQUIRE(!corrupt);
    CHECK(corrupt.Error() == ErrorCode::CorruptData);
    layer.SetEffectMaterial(mixed.Value());
    CHECK(warnings.Count() == 1);

    bench.artifacts.Clear();
    REQUIRE(bench.AddArtifact(BlendMode::AlphaComposite));
    auto composite = bench.MakeBrush();
    REQUIRE(composite);
    layer.SetEffectMaterial(composite.Value());
    CHECK(warnings.Count() == 1);
}

// 렌더러가 죽은 brush는 효과 없이 합성하고 Warning을 한 번 남긴다. 레이어 소멸도 칸을 건드리지
// 않는다(죽은 렌더러에 보내지 않는다).
TEST(UiFramework_OffscreenLayerEffectDeadRenderer) {
    LayerWarnings warnings;
    REQUIRE(warnings.started);
    Bench bench;
    REQUIRE(bench.Build());
    auto brush = bench.MakeBrush();
    REQUIRE(brush);
    OffscreenLayer layer(bench.allocator);
    REQUIRE(layer.Arrange(Geometry::Root({8, 8}, {})));
    layer.SetRetainedTexture(FirstSurface);
    layer.SetEffectMaterial(brush.Value());
    REQUIRE(layer.IsEffectBound());
    bench.nullRenderer.Reset();
    PaintList painted(bench.allocator);
    REQUIRE(layer.Paint(painted, 0));
    REQUIRE(painted.Boxes().Size() == 1);
    CHECK(painted.Boxes()[0].resource == FirstSurface);
    CHECK(painted.Boxes()[0].material.IsNull());
    painted.Clear();
    REQUIRE(layer.Paint(painted, 0));
    CHECK(warnings.Count() == 1);
}

// SurfaceRecorder 경로: 기록이 만든 표면 id가 칸에 들어가고, 트리에서 떨어진 레이어는 표면을
// 빼면서(ReleaseTexture 전) 칸을 비운다.
TEST(UiFramework_OffscreenLayerEffectFollowsSurfaceRecorder) {
    Bench bench;
    REQUIRE(bench.Build());
    auto brush = bench.MakeBrush();
    REQUIRE(brush);
    auto root = SharedPtr<Overlay>::TryMake(bench.allocator, bench.allocator);
    auto layer = SharedPtr<OffscreenLayer>::TryMake(bench.allocator, bench.allocator);
    auto content = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(root && layer && content);
    REQUIRE(layer.Value()->TryAddChild(content.Value()));
    REQUIRE(root.Value()->TryAddChild(layer.Value()));
    layer.Value()->SetEffectMaterial(brush.Value());
    REQUIRE(root.Value()->Arrange(Geometry::Root({64, 32}, {})));
    const usize before = bench.nullRenderer->LiveTextures();
    SharedPtr<Element> tree = root.Value();
    SurfaceRecorder recorder(bench.allocator, *bench.nullRenderer);
    UiDrawBuffer buffer(bench.allocator);
    REQUIRE(recorder.Record(tree, 1, 64, 32, buffer));
    const UiTextureId surface = layer.Value()->ManagedSurface();
    REQUIRE(!surface.IsNull());
    CHECK(SlotTexture(*brush.Value(), SurfaceSlot) == surface);
    buffer.Clear();
    REQUIRE(root.Value()->RemoveChild(*layer.Value()));
    REQUIRE(recorder.Record(tree, 2, 64, 32, buffer));
    CHECK(layer.Value()->ManagedSurface().IsNull());
    CHECK(SlotTexture(*brush.Value(), SurfaceSlot).IsNull());
    CHECK(bench.nullRenderer->LiveTextures() == before);
}

// 바깥 보관 표면이 안쪽 effect 레이어를 기록하면 복사한 상자도 premultiplied 정점 색이다.
TEST(UiFramework_OffscreenLayerEffectNestedRecord) {
    Bench bench;
    REQUIRE(bench.Build());
    auto brush = bench.MakeBrush();
    REQUIRE(brush);
    OffscreenLayer outer(bench.allocator);
    auto inner = SharedPtr<OffscreenLayer>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(inner);
    REQUIRE(outer.TryAddChild(inner.Value()));
    inner.Value()->SetRetainedTexture(FirstSurface);
    inner.Value()->SetEffectMaterial(brush.Value());
    REQUIRE(outer.Arrange(Geometry::Root({20, 20}, {1, 0, 0, 1, 4, 4})));
    PaintList recorded(bench.allocator);
    REQUIRE(outer.RecordContent(recorded));
    REQUIRE(recorded.Boxes().Size() == 1);
    CHECK(recorded.Boxes()[0].material == brush.Value()->Id());
    CHECK(recorded.Boxes()[0].premultiplyVertexColor);
}

} // namespace offscreen_layer_effect_tests_file
