#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <MaterialSchema/MaterialParameterInfo.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/Test.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiFramework/Controls/Image.h>
#include <UiWidget/Animation/WidgetAnimation.generated.h>
#include <UiWidget/Controls/ImageWidget.generated.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/WidgetAsset.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Effects/OffscreenLayerWidget.generated.h>

// 위젯 머티리얼 파라미터 애니메이션 시험이다(Docs/Design/UiToolkit 41.13절 b5): 트랙 검사, 재생이
// 동적 머티리얼 값을 바꾸고 되돌림, Bind 오류, 재생 중 brush 교체, 렌더러 소멸 뒤 되돌리기,
// ImageWidget MaterialBrush.
using namespace rocks;
using namespace rocks::ui;

namespace widget_material_animation_tests_file {

enum Slot : uint32 {
    GlowSlot,
    TintSlot
};

// 이름 pool을 나눠 쓰는 Registry·렌더러·머티리얼 brush와 ImageWidget 하나를 담은 화면이다.
struct Bench {
    Bench() noexcept
        : names(allocator), types(allocator), registration(types, allocator), parameters(allocator),
          app(allocator) {
    }

    bool Build() noexcept {
        if (!names.Initialize() || !RegisterWidgetTypes(registration)) {
            return false;
        }

        RegistryOptions options;
        options.names = &names;
        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                       ContextId{0x554957, 4113}, options);
        auto renderer = UniquePtr<NullUiRenderer>::TryMake(allocator, allocator);
        if (!made || !renderer || !AddParameter(material::MaterialParameterType::Scalar, "Glow") ||
            !AddParameter(material::MaterialParameterType::Vector, "Tint")) {
            return false;
        }

        objects = Move(made.Value());
        nullRenderer = Move(renderer.Value());
        auto brush = MakeBrush();
        if (!brush) {
            return false;
        }

        first = Move(brush.Value());
        const auto access = objects->OwnerAccess();
        ObjectAccessScope scope(access);
        auto root = objects->NewObject<UserWidget>(access, GeneratedType<UserWidget>::Id());
        if (!root) {
            return false;
        }

        auto owner = objects->ResolveForWrite<UserWidget>(access, root.Value().Handle());
        if (!owner) {
            return false;
        }

        screen = owner.Value().Get().Value();
        if (!screen->Initialize(*objects)) {
            return false;
        }

        auto tree = objects->ResolveForWrite<WidgetTree>(access, screen->Tree());
        if (!tree) {
            return false;
        }

        auto id = tree.Value().Get().Value()->ConstructWidget(
            *objects, GeneratedType<ImageWidget>::Id(), "Picture");
        if (!id || !tree.Value().Get().Value()->SetRoot(*objects, id.Value().Handle())) {
            return false;
        }

        auto image = objects->ResolveForWrite<ImageWidget>(access, id.Value().Handle());
        if (!image) {
            return false;
        }

        picture = image.Value().Get().Value();
        Brush drawn;
        drawn.imageSize = {16, 16};
        if (!picture->SetBrush(drawn)) {
            return false;
        }

        picture->SetMaterialBrush(first);
        auto native = screen->TakeElement(*objects);
        if (!native) {
            return false;
        }

        app.SetRoot(native.Value());
        return true;
    }

    bool AddParameter(material::MaterialParameterType type, StringView text) noexcept {
        if (!parameters.TryEmplaceBack(allocator)) {
            return false;
        }

        material::MaterialParameterInfo& parameter = parameters.Last();
        parameter.key.parameterId = Guid{0x10 + parameters.Size(), 1};
        parameter.type = type;
        auto interned = names.TryIntern(text);
        if (!interned) {
            return false;
        }

        parameter.name = interned.Value();
        return true;
    }

    Result<SharedPtr<MaterialBrush>> MakeBrush() noexcept {
        return MakeBrushFrom(parameters.View());
    }

    Result<SharedPtr<MaterialBrush>>
    MakeBrushFrom(Span<const material::MaterialParameterInfo> table) noexcept {
        UiMaterialDesc desc;
        desc.parameters = table;
        return MaterialBrush::TryCreate(*nullRenderer, desc, allocator);
    }

    Name Intern(StringView text) noexcept {
        auto interned = names.TryIntern(text);
        return interned ? interned.Value() : Name{};
    }

    // 곡선 하나(0초 from → 1초 to, 선형)다.
    bool Line(TangentCurve& curve, float from, float to) noexcept {
        return curve.TryAddKey(0, from) && curve.TryAddKey(1, to);
    }

    WidgetAnimation* NewClip() noexcept {
        const auto access = objects->OwnerAccess();
        auto made =
            objects->NewObject<WidgetAnimation>(access, GeneratedType<WidgetAnimation>::Id());
        if (!made) {
            return nullptr;
        }

        auto clip = objects->ResolveForWrite<WidgetAnimation>(access, made.Value().Handle());
        return clip ? clip.Value().Get().Value() : nullptr;
    }

    SystemAllocator allocator;
    NamePool names;
    TypeRegistry types;
    ModuleRegistration registration;
    Array<material::MaterialParameterInfo> parameters;
    UniquePtr<ObjectRegistry> objects;
    UniquePtr<NullUiRenderer> nullRenderer;
    SharedPtr<MaterialBrush> first;
    Application app;
    UserWidget* screen = nullptr;
    ImageWidget* picture = nullptr;
};

double Float(float value) noexcept {
    return static_cast<double>(value);
}

// 트랙 검사(41.13절 3항): 이름 규칙·범위·중복·Scalar/Vector 혼합, SetTrack은 머티리얼 채널 거부.
TEST(UiWidget_MaterialTrackValidation) {
    Bench bench;
    REQUIRE(bench.Build());
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    WidgetAnimation* clip = bench.NewClip();
    REQUIRE(clip != nullptr);
    TangentCurve curve(bench.allocator);
    REQUIRE(bench.Line(curve, 0, 1));
    const Name glow = bench.Intern("Glow");

    CHECK(clip->SetTrack({}, WidgetAnimationChannel::MaterialScalar, curve).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(clip->SetMaterialTrack({}, WidgetAnimationChannel::Opacity, glow, curve).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(
        clip->SetMaterialTrack({}, WidgetAnimationChannel::MaterialScalar, Name{}, curve).Error() ==
        ErrorCode::InvalidArgument);
    REQUIRE(clip->SetMaterialTrack({}, WidgetAnimationChannel::MaterialScalar, glow, curve));
    REQUIRE(clip->SetMaterialTrack({}, WidgetAnimationChannel::MaterialScalar, glow, curve));
    CHECK(clip->Tracks().Size() == 1);
    CHECK(
        clip->SetMaterialTrack({}, WidgetAnimationChannel::MaterialVectorR, glow, curve).Error() ==
        ErrorCode::TypeMismatch);
    // 머티리얼 채널은 변환 mask를 쓰지 않는다 — 변환 트랙과 함께 받는다.
    REQUIRE(clip->SetTrack({}, WidgetAnimationChannel::Opacity, curve));
    CHECK(ValidateWidgetAnimationTracks(clip->Tracks()));

    Array<WidgetAnimationTrack> tracks(bench.allocator);
    REQUIRE(tracks.TryEmplaceBack(bench.allocator));
    REQUIRE(tracks.Last().curve.TryCopyFrom(curve));
    tracks.Last().channel = WidgetAnimationChannelCount;
    tracks.Last().parameter = glow;
    CHECK(ValidateWidgetAnimationTracks(tracks.View()).Error() == ErrorCode::InvalidArgument);
    tracks.Last().channel = static_cast<uint8>(WidgetAnimationChannel::TranslationX);
    CHECK(ValidateWidgetAnimationTracks(tracks.View()).Error() == ErrorCode::InvalidArgument);
    tracks.Last().channel = static_cast<uint8>(WidgetAnimationChannel::MaterialVectorR);
    REQUIRE(tracks.TryEmplaceBack(bench.allocator));
    REQUIRE(tracks.Last().curve.TryCopyFrom(curve));
    tracks.Last().channel = static_cast<uint8>(WidgetAnimationChannel::MaterialVectorR);
    tracks.Last().parameter = glow;
    CHECK(ValidateWidgetAnimationTracks(tracks.View()).Error() == ErrorCode::AlreadyExists);
    tracks.Last().channel = static_cast<uint8>(WidgetAnimationChannel::MaterialScalar);
    CHECK(ValidateWidgetAnimationTracks(tracks.View()).Error() == ErrorCode::TypeMismatch);
    tracks.Last().channel = static_cast<uint8>(WidgetAnimationChannel::MaterialVectorA);
    CHECK(ValidateWidgetAnimationTracks(tracks.View()));
}

// 재생(41.13절 5항): 스칼라·벡터 R·A 채널이 값을 바꾸고 version·렌더러 보류가 생긴다.
// 애니메이션하지 않는 칸(G)은 재생 중 바꾼 값이 남고, restoreState는 처음 값(Play 뒤 첫 프레임 전
// 값)으로 되돌린다.
TEST(UiWidget_MaterialTrackAnimatesAndRestores) {
    Bench bench;
    REQUIRE(bench.Build());
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    WidgetAnimation* clip = bench.NewClip();
    REQUIRE(clip != nullptr);
    TangentCurve glow(bench.allocator), red(bench.allocator), alpha(bench.allocator);
    REQUIRE(bench.Line(glow, 0, 1) && bench.Line(red, 1, 0) && bench.Line(alpha, 0, 2));
    // 대상은 이미지 위젯이다(빈 GUID는 UserWidget 자신 — 머티리얼이 없다).
    const Guid image = bench.picture->StableId();
    WidgetAnimation* target = clip;
    REQUIRE(target->SetMaterialTrack(image, WidgetAnimationChannel::MaterialScalar,
                                     bench.Intern("Glow"), glow));
    REQUIRE(target->SetMaterialTrack(image, WidgetAnimationChannel::MaterialVectorR,
                                     bench.Intern("Tint"), red));
    REQUIRE(target->SetMaterialTrack(image, WidgetAnimationChannel::MaterialVectorA,
                                     bench.Intern("Tint"), alpha));

    MaterialBrush& brush = *bench.first;
    REQUIRE(brush.SetScalar(GlowSlot, 0.25f));
    REQUIRE(brush.SetVector(TintSlot, LinearColor(0.1f, 0.2f, 0.3f, 0.4f)));
    WidgetAnimationPlayback options;
    options.restoreState = true;
    WidgetAnimationEnd reason = WidgetAnimationEnd::Failed;
    options.onEnded = Delegate<void(WidgetAnimationEnd)>::CreateLambda(
        [&reason](WidgetAnimationEnd why) noexcept { reason = why; });
    auto player = bench.screen->QueuePlayAnimation(*bench.objects, *target, Move(options));
    REQUIRE(player);
    // Play 뒤 첫 프레임 전에 바꾼 값이 되돌리기 기준이다.
    REQUIRE(brush.SetScalar(GlowSlot, 0.75f));
    REQUIRE(bench.app.UpdatePaintCache(Geometry::Root({32, 32}, {}), 1));
    const uint64 started = brush.Instance().Version();
    REQUIRE(player.Value()->Advance(0.5));
    const auto& values = brush.Instance().Parameters();
    CHECK(values[GlowSlot].defaults[0] == Float(0.5f));
    CHECK(values[TintSlot].defaults[0] == Float(0.5f));
    CHECK(values[TintSlot].defaults[1] == Float(0.2f));
    CHECK(values[TintSlot].defaults[3] == Float(1.0f));
    CHECK(brush.Instance().Version() > started);
    CHECK(bench.nullRenderer->HasPendingMaterialUpdates());

    // 재생 중 G를 바꾸면 남는다(애니메이션하는 칸만 쓴다).
    REQUIRE(brush.SetVector(TintSlot, LinearColor(0.5f, 0.7f, 0.3f, 1.0f)));
    REQUIRE(player.Value()->Advance(0.25));
    CHECK(values[TintSlot].defaults[1] == Float(0.7f));
    REQUIRE(player.Value()->Advance(1));
    CHECK(reason == WidgetAnimationEnd::Finished);
    CHECK(values[GlowSlot].defaults[0] == Float(0.75f));
    CHECK(values[TintSlot].defaults[0] == Float(0.1f));
    CHECK(values[TintSlot].defaults[1] == Float(0.7f));
    CHECK(values[TintSlot].defaults[3] == Float(0.4f));
    bench.app.SetRoot({});
}

// Bind 오류(41.13절 4항): 동적 머티리얼 없음 NotReady, 없는 이름 NotFound, 종류 다름 TypeMismatch,
// 다른 pool의 이름 WrongContext.
TEST(UiWidget_MaterialTrackBindErrors) {
    Bench bench;
    REQUIRE(bench.Build());
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    TangentCurve curve(bench.allocator);
    REQUIRE(bench.Line(curve, 0, 1));
    const Guid image = bench.picture->StableId();
    NamePool other(bench.allocator);
    REQUIRE(other.Initialize());
    auto foreign = other.TryIntern("Glow");
    REQUIRE(foreign);

    struct Case {
        WidgetAnimationChannel channel;
        Name parameter;
        ErrorCode error;
    };
    const Case cases[] = {
        {WidgetAnimationChannel::MaterialScalar, bench.Intern("Missing"), ErrorCode::NotFound},
        {WidgetAnimationChannel::MaterialScalar, bench.Intern("Tint"), ErrorCode::TypeMismatch},
        {WidgetAnimationChannel::MaterialVectorG, bench.Intern("Glow"), ErrorCode::TypeMismatch},
        {WidgetAnimationChannel::MaterialScalar, foreign.Value(), ErrorCode::WrongContext},
    };
    for (const Case& entry : cases) {
        WidgetAnimation* clip = bench.NewClip();
        REQUIRE(clip != nullptr);
        REQUIRE(clip->SetMaterialTrack(image, entry.channel, entry.parameter, curve));
        auto played = bench.screen->PlayAnimation(*bench.objects, *clip);
        REQUIRE(!played);
        CHECK(played.Error() == entry.error);
    }

    WidgetAnimation* clip = bench.NewClip();
    REQUIRE(clip != nullptr);
    REQUIRE(clip->SetMaterialTrack(image, WidgetAnimationChannel::MaterialScalar,
                                   bench.Intern("Glow"), curve));
    bench.picture->SetMaterialBrush({});
    auto bare = bench.screen->PlayAnimation(*bench.objects, *clip);
    REQUIRE(!bare);
    CHECK(bare.Error() == ErrorCode::NotReady);
    bench.app.SetRoot({});
}

// 재생 중 brush 교체(41.13절 5항): 새 brush에서 파라미터를 다시 찾아 값을 넣고, restoreState면 옛
// brush는 그때 처음 값으로 돌아간다. 끝나면 새 brush도 교체 때 값으로 돌아간다.
TEST(UiWidget_MaterialTrackFollowsBrushSwap) {
    Bench bench;
    REQUIRE(bench.Build());
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    WidgetAnimation* clip = bench.NewClip();
    REQUIRE(clip != nullptr);
    TangentCurve curve(bench.allocator);
    REQUIRE(bench.Line(curve, 0, 1));
    REQUIRE(clip->SetMaterialTrack(bench.picture->StableId(),
                                   WidgetAnimationChannel::MaterialScalar, bench.Intern("Glow"),
                                   curve));
    auto second = bench.MakeBrush();
    REQUIRE(second);
    REQUIRE(second.Value()->SetScalar(GlowSlot, 3.0f));
    WidgetAnimationPlayback options;
    options.restoreState = true;
    auto player = bench.screen->PlayAnimation(*bench.objects, *clip, Move(options));
    REQUIRE(player);
    REQUIRE(player.Value()->Advance(0.5));
    CHECK(bench.first->Instance().Parameters()[GlowSlot].defaults[0] == Float(0.5f));

    bench.picture->SetMaterialBrush(second.Value());
    REQUIRE(player.Value()->Advance(0.25));
    CHECK(bench.first->Instance().Parameters()[GlowSlot].defaults[0] == 0.0);
    CHECK(second.Value()->Instance().Parameters()[GlowSlot].defaults[0] == Float(0.75f));
    REQUIRE(player.Value()->Advance(1));
    CHECK(second.Value()->Instance().Parameters()[GlowSlot].defaults[0] == Float(3.0f));
    bench.app.SetRoot({});
}

// 교체한 새 brush에 파라미터가 없으면 애니메이션은 Failed로 끝나고, 되돌리기는 기록이 마지막으로
// 쓴 옛 brush에 한다(41.13절 5항 — 구현 리뷰 7). restoreState가 없으면 교체 때 옛 brush 값이
// 남는다.
TEST(UiWidget_MaterialTrackSwapEdgeCases) {
    Bench bench;
    REQUIRE(bench.Build());
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    WidgetAnimation* clip = bench.NewClip();
    REQUIRE(clip != nullptr);
    TangentCurve curve(bench.allocator);
    REQUIRE(bench.Line(curve, 0, 1));
    REQUIRE(clip->SetMaterialTrack(bench.picture->StableId(),
                                   WidgetAnimationChannel::MaterialScalar, bench.Intern("Glow"),
                                   curve));
    // Tint 하나만 가진 표다(Glow가 없다).
    auto tintOnly = bench.MakeBrushFrom(bench.parameters.View().Slice(TintSlot, 1));
    REQUIRE(tintOnly);
    REQUIRE(bench.first->SetScalar(GlowSlot, 0.25f));

    WidgetAnimationPlayback options;
    options.restoreState = true;
    WidgetAnimationEnd reason = WidgetAnimationEnd::Finished;
    options.onEnded = Delegate<void(WidgetAnimationEnd)>::CreateLambda(
        [&reason](WidgetAnimationEnd why) noexcept { reason = why; });
    auto player = bench.screen->PlayAnimation(*bench.objects, *clip, Move(options));
    REQUIRE(player);
    REQUIRE(player.Value()->Advance(0.5));
    CHECK(bench.first->Instance().Parameters()[GlowSlot].defaults[0] == Float(0.5f));
    bench.picture->SetMaterialBrush(tintOnly.Value());
    (void)player.Value()->Advance(0.25);
    CHECK(reason == WidgetAnimationEnd::Failed);
    CHECK(bench.first->Instance().Parameters()[GlowSlot].defaults[0] == Float(0.25f));

    // restoreState 없이 바꾸면 옛 brush는 애니메이션 값 그대로다(새 brush만 이어 받는다).
    bench.picture->SetMaterialBrush(bench.first);
    auto second = bench.MakeBrush();
    REQUIRE(second);
    auto plain = bench.screen->PlayAnimation(*bench.objects, *clip);
    REQUIRE(plain);
    REQUIRE(plain.Value()->Advance(0.5));
    bench.picture->SetMaterialBrush(second.Value());
    REQUIRE(plain.Value()->Advance(0.25));
    CHECK(bench.first->Instance().Parameters()[GlowSlot].defaults[0] == Float(0.5f));
    CHECK(second.Value()->Instance().Parameters()[GlowSlot].defaults[0] == Float(0.75f));
    bench.screen->StopAllAnimations();
    bench.app.SetRoot({});
}

// 렌더러가 죽은 brush로는 재생을 시작하지 않는다(Destroyed — 아무것도 쓰지 않아 변환도 그대로,
// 41.13절 4항 구현 리뷰 1).
TEST(UiWidget_MaterialTrackRefusesDeadRenderer) {
    Bench bench;
    REQUIRE(bench.Build());
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    WidgetAnimation* clip = bench.NewClip();
    REQUIRE(clip != nullptr);
    TangentCurve curve(bench.allocator), travel(bench.allocator);
    REQUIRE(bench.Line(curve, 0, 1) && bench.Line(travel, 10, 40));
    REQUIRE(clip->SetTrack({}, WidgetAnimationChannel::TranslationX, travel));
    REQUIRE(clip->SetMaterialTrack(bench.picture->StableId(),
                                   WidgetAnimationChannel::MaterialScalar, bench.Intern("Glow"),
                                   curve));
    bench.nullRenderer.Reset();
    WidgetAnimationPlayback options;
    options.restoreState = true;
    auto played = bench.screen->PlayAnimation(*bench.objects, *clip, Move(options));
    REQUIRE(!played);
    CHECK(played.Error() == ErrorCode::Destroyed);
    CHECK(bench.screen->GetRenderTransform().translation.x == 0);
    CHECK(!bench.screen->IsAnyAnimationPlaying());
    bench.app.SetRoot({});
}

// WidgetAsset 컴파일이 머티리얼 트랙을 받는다(이름 pool이 있는 Registry — 트랙 이름이 저장된다).
TEST(UiWidget_AssetCompilesMaterialTracks) {
    Bench bench;
    REQUIRE(bench.Build());
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    ObjectRegistry& objects = *bench.objects;
    auto asset = objects.NewObject<WidgetAsset>(access, GeneratedType<WidgetAsset>::Id());
    REQUIRE(asset);
    auto borrowed = objects.ResolveForWrite<WidgetAsset>(access, asset.Value().Handle());
    REQUIRE(borrowed);
    auto* blueprint = borrowed.Value().Get().Value();
    REQUIRE(blueprint->Initialize(objects));
    auto tree = objects.ResolveForWrite<WidgetTree>(access, blueprint->Tree());
    REQUIRE(tree);
    auto widget = tree.Value().Get().Value()->ConstructWidget(
        objects, GeneratedType<ImageWidget>::Id(), "Glow");
    REQUIRE(widget);
    REQUIRE(tree.Value().Get().Value()->SetRoot(objects, widget.Value().Handle()));
    auto image = objects.Resolve<ImageWidget>(access, widget.Value().Handle());
    REQUIRE(image);
    auto created = blueprint->CreateAnimation(objects, "Pulse");
    REQUIRE(created);
    auto animation = objects.ResolveForWrite<WidgetAnimation>(access, created.Value().Handle());
    REQUIRE(animation);
    TangentCurve curve(bench.allocator);
    REQUIRE(bench.Line(curve, 0, 1));
    REQUIRE(animation.Value().Get().Value()->SetMaterialTrack(
        image.Value().Get().Value()->StableId(), WidgetAnimationChannel::MaterialVectorG,
        bench.Intern("Tint"), curve));
    auto compiled = blueprint->Compile(objects, bench.allocator);
    REQUIRE(compiled);
    bench.app.SetRoot({});
}

// 되돌리기는 끝까지 간다(41.13절 5항): 재생 중 렌더러가 소멸해 애니메이션이 실패해도 다른 위젯의
// 변환을 되돌린다(머티리얼 되돌리기의 Destroyed는 Warning).
TEST(UiWidget_MaterialTrackRestoreSurvivesRendererLoss) {
    Bench bench;
    REQUIRE(bench.Build());
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    WidgetAnimation* clip = bench.NewClip();
    REQUIRE(clip != nullptr);
    TangentCurve curve(bench.allocator), travel(bench.allocator);
    REQUIRE(bench.Line(curve, 0, 1) && bench.Line(travel, 0, 40));
    REQUIRE(clip->SetTrack({}, WidgetAnimationChannel::TranslationX, travel));
    REQUIRE(clip->SetMaterialTrack(bench.picture->StableId(),
                                   WidgetAnimationChannel::MaterialScalar, bench.Intern("Glow"),
                                   curve));
    WidgetAnimationPlayback options;
    options.restoreState = true;
    WidgetAnimationEnd reason = WidgetAnimationEnd::Finished;
    options.onEnded = Delegate<void(WidgetAnimationEnd)>::CreateLambda(
        [&reason](WidgetAnimationEnd why) noexcept { reason = why; });
    auto player = bench.screen->PlayAnimation(*bench.objects, *clip, Move(options));
    REQUIRE(player);
    REQUIRE(player.Value()->Advance(0.5));
    CHECK(bench.screen->GetRenderTransform().translation.x == 20);

    bench.nullRenderer.Reset();
    (void)player.Value()->Advance(0.25);
    CHECK(reason == WidgetAnimationEnd::Failed);
    CHECK(bench.screen->GetRenderTransform().translation.x == 0);
    bench.app.SetRoot({});
}

// ImageWidget(41.13절 1항): SetMaterialBrush가 만든 요소와 살아 있는 요소에 들어가고, 다른
// material의 SetBrush는 놓고, null은 정적 머티리얼을 지우지 않는다.
TEST(UiWidget_ImageWidgetMaterialBrush) {
    Bench bench;
    REQUIRE(bench.Build());
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    auto element = bench.picture->CachedElement();
    REQUIRE(element);
    auto& native = static_cast<Image&>(*element);
    CHECK(native.GetMaterialBrush().Get() == bench.first.Get());
    CHECK(native.GetBrush().material == bench.first->Id());
    CHECK(bench.picture->AnimatedMaterial().Get() == bench.first.Get());

    // 살아 있는 요소에 바로 넣는다.
    auto second = bench.MakeBrush();
    REQUIRE(second);
    bench.picture->SetMaterialBrush(second.Value());
    CHECK(native.GetMaterialBrush().Get() == second.Value().Get());
    CHECK(native.GetBrush().material == second.Value()->Id());

    // 다른 material의 brush는 놓는다(위젯과 요소 모두).
    Brush plain;
    plain.imageSize = {16, 16};
    plain.material = UiMaterialId{9, 1};
    REQUIRE(bench.picture->SetBrush(plain));
    CHECK(!bench.picture->GetMaterialBrush());
    CHECK(!native.GetMaterialBrush());
    CHECK(native.GetBrush().material == plain.material);
    // null은 정적 머티리얼을 지우지 않는다.
    bench.picture->SetMaterialBrush({});
    CHECK(bench.picture->GetBrush().material == plain.material);

    // 요소를 다시 만들면 MaterialBrush가 다시 들어간다.
    bench.picture->SetMaterialBrush(bench.first);
    bench.app.SetRoot({});
    element = {};
    bench.screen->ReleaseElements();
    auto rebuilt = bench.screen->TakeElement(*bench.objects);
    REQUIRE(rebuilt);
    auto again = bench.picture->CachedElement();
    REQUIRE(again);
    CHECK(static_cast<Image&>(*again).GetMaterialBrush().Get() == bench.first.Get());
}

// 저장·읽기: 머티리얼 트랙의 parameter 이름이 대상 Registry pool로 왕복하고, 변환 트랙은 None이다.
TEST(UiWidget_MaterialTrackSerializesParameterName) {
    Bench bench;
    REQUIRE(bench.Build());
    NamePool targetNames(bench.allocator);
    REQUIRE(targetNames.Initialize());
    RegistryOptions options;
    options.names = &targetNames;
    ObjectRegistry target(bench.allocator, bench.types, {0x554957, 4114}, options);
    Array<uint8> bytes(bench.allocator);
    {
        const auto access = bench.objects->OwnerAccess();
        ObjectAccessScope scope(access);
        WidgetAnimation* clip = bench.NewClip();
        REQUIRE(clip != nullptr);
        TangentCurve curve(bench.allocator);
        REQUIRE(bench.Line(curve, 0, 1));
        REQUIRE(clip->SetTrack({}, WidgetAnimationChannel::Opacity, curve));
        REQUIRE(clip->SetMaterialTrack({}, WidgetAnimationChannel::MaterialVectorB,
                                       bench.Intern("Tint"), curve));
        auto saved = SaveObjectGraph(bench.allocator, *bench.objects, access, clip->Handle());
        REQUIRE(saved);
        bytes = Move(saved.Value());
    }

    const auto access = target.OwnerAccess();
    ObjectAccessScope scope(access);
    auto loaded = LoadObjectGraph(bench.allocator, target, bench.types, access, bytes.View());
    REQUIRE(loaded);
    auto clip = target.Resolve<WidgetAnimation>(access, loaded.Value().Handle());
    REQUIRE(clip);
    auto tracks = clip.Value().Get().Value()->Tracks();
    REQUIRE(tracks.Size() == 2);
    auto tint = targetNames.TryIntern("Tint");
    REQUIRE(tint);
    CHECK(tracks[0].parameter.IsNone());
    CHECK(tracks[1].channel == static_cast<uint8>(WidgetAnimationChannel::MaterialVectorB));
    CHECK(tracks[1].parameter == tint.Value());
    CHECK(ValidateWidgetAnimationTracks(tracks));
}

// OffscreenLayerWidget effect 머티리얼(41.14절 6항): 머티리얼 트랙이 AnimatedMaterial로 effect
// 파라미터를 움직이고, 텍스처 파라미터 이름은 저장되어 대상 Registry pool로 돌아온다.
TEST(UiWidget_OffscreenLayerEffectMaterial) {
    Bench bench;
    REQUIRE(bench.Build());
    NamePool targetNames(bench.allocator);
    REQUIRE(targetNames.Initialize());
    RegistryOptions targetOptions;
    targetOptions.names = &targetNames;
    ObjectRegistry target(bench.allocator, bench.types, {0x554957, 4115}, targetOptions);
    Array<uint8> bytes(bench.allocator);
    {
        const auto access = bench.objects->OwnerAccess();
        ObjectAccessScope scope(access);
        auto root = bench.objects->NewObject<UserWidget>(access, GeneratedType<UserWidget>::Id());
        REQUIRE(root);
        auto owner = bench.objects->ResolveForWrite<UserWidget>(access, root.Value().Handle());
        REQUIRE(owner);
        UserWidget* screen = owner.Value().Get().Value();
        REQUIRE(screen->Initialize(*bench.objects));
        auto tree = bench.objects->ResolveForWrite<WidgetTree>(access, screen->Tree());
        REQUIRE(tree);
        auto id = tree.Value().Get().Value()->ConstructWidget(
            *bench.objects, GeneratedType<OffscreenLayerWidget>::Id(), "Ripple");
        REQUIRE(id);
        REQUIRE(tree.Value().Get().Value()->SetRoot(*bench.objects, id.Value().Handle()));
        auto widget =
            bench.objects->ResolveForWrite<OffscreenLayerWidget>(access, id.Value().Handle());
        REQUIRE(widget);
        OffscreenLayerWidget* ripple = widget.Value().Get().Value();
        ripple->SetEffectMaterial(bench.first);
        ripple->SetTextureParameter(bench.Intern("Glow"));
        CHECK(ripple->GetEffectMaterial().Get() == bench.first.Get());
        CHECK(ripple->AnimatedMaterial().Get() == bench.first.Get());
        auto native = screen->TakeElement(*bench.objects);
        REQUIRE(native);
        bench.app.SetRoot(native.Value());

        WidgetAnimation* clip = bench.NewClip();
        REQUIRE(clip != nullptr);
        TangentCurve curve(bench.allocator);
        REQUIRE(bench.Line(curve, 0, 1));
        REQUIRE(clip->SetMaterialTrack(ripple->StableId(), WidgetAnimationChannel::MaterialScalar,
                                       bench.Intern("Glow"), curve));
        auto player = screen->PlayAnimation(*bench.objects, *clip);
        REQUIRE(player);
        REQUIRE(player.Value()->Advance(0.5));
        CHECK(bench.first->Instance().Parameters()[GlowSlot].defaults[0] == Float(0.5f));
        screen->StopAllAnimations();
        bench.app.SetRoot({});

        // 저장은 따로 만든 위젯으로 한다(트리 안 위젯은 바깥 객체를 함께 끌고 간다).
        auto alone =
            bench.objects->NewObject<OffscreenLayerWidget>(access,
                                                           GeneratedType<OffscreenLayerWidget>::Id());
        REQUIRE(alone);
        auto stored =
            bench.objects->ResolveForWrite<OffscreenLayerWidget>(access, alone.Value().Handle());
        REQUIRE(stored);
        stored.Value().Get().Value()->SetEffectMaterial(bench.first);
        stored.Value().Get().Value()->SetTextureParameter(bench.Intern("Glow"));
        auto saved = SaveObjectGraph(bench.allocator, *bench.objects, access, alone.Value().Handle());
        REQUIRE(saved);
        bytes = Move(saved.Value());
    }

    const auto access = target.OwnerAccess();
    ObjectAccessScope scope(access);
    auto loaded = LoadObjectGraph(bench.allocator, target, bench.types, access, bytes.View());
    REQUIRE(loaded);
    auto ripple = target.Resolve<OffscreenLayerWidget>(access, loaded.Value().Handle());
    REQUIRE(ripple);
    auto glow = targetNames.TryIntern("Glow");
    REQUIRE(glow);
    CHECK(ripple.Value().Get().Value()->GetTextureParameter() == glow.Value());
    CHECK(!ripple.Value().Get().Value()->GetEffectMaterial());
}

} // namespace widget_material_animation_tests_file
