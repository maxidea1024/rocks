#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/Test.h>
#include <UiWidget/Animation/WidgetAnimation.generated.h>
#include <UiWidget/Core/AlignedWidgetSlot.generated.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/WidgetAsset.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Layout/BorderWidget.generated.h>
#include <UiWidget/Layout/OverlayWidget.generated.h>
#include <UiWidget/Text/TextLabelWidget.generated.h>

// 속성 트랙(여백·색)과 보이기 트랙 시험이다(Docs/Design/UiToolkit/53-Ut6Completion/
// 53.06-Uh2Design.ko.md 53.6.2절 — UH2b).
namespace rocks::ui {

namespace {

// Overlay 루트 아래 Border("Frame")와 TextLabel("Label")을 둔 화면이다. 이름 pool을 단 Registry라
// 속성 이름(Name)을 쓸 수 있다. asset이면 WidgetAsset의 설계 트리(Compile 시험), 아니면 바로 재생할
// UserWidget이다.
struct PropertyAnimationBench {
    explicit PropertyAnimationBench(bool asset = false) noexcept
        : names(allocator), types(allocator), registration(types, allocator), app(allocator),
          useAsset(asset) {
    }

    bool Build() noexcept {
        if (!names.Initialize() || !RegisterWidgetTypes(registration)) {
            return false;
        }

        RegistryOptions options;
        options.names = &names;
        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                       ContextId{0x554957, 4141}, options);
        if (!made) {
            return false;
        }

        objects = Move(made.Value());
        const auto access = objects->OwnerAccess();
        ObjectAccessScope scope(access);
        ObjectHandle treeHandle{};
        if (useAsset) {
            auto created =
                objects->NewObject<WidgetAsset>(access, GeneratedType<WidgetAsset>::Id());
            if (!created) {
                return false;
            }

            auto borrowed = objects->ResolveForWrite<WidgetAsset>(access, created.Value().Handle());
            if (!borrowed || !borrowed.Value().Get().Value()->Initialize(*objects)) {
                return false;
            }

            asset = borrowed.Value().Get().Value();
            treeHandle = asset->Tree();
        } else {
            auto created = objects->NewObject<UserWidget>(access, GeneratedType<UserWidget>::Id());
            if (!created) {
                return false;
            }

            auto borrowed = objects->ResolveForWrite<UserWidget>(access, created.Value().Handle());
            if (!borrowed || !borrowed.Value().Get().Value()->Initialize(*objects)) {
                return false;
            }

            screen = borrowed.Value().Get().Value();
            treeHandle = screen->Tree();
        }

        auto tree = objects->ResolveForWrite<WidgetTree>(access, treeHandle);
        if (!tree) {
            return false;
        }

        auto* design = tree.Value().Get().Value();
        auto root = design->ConstructWidget(*objects, GeneratedType<OverlayWidget>::Id(), "Root");
        auto border = design->ConstructWidget(*objects, GeneratedType<BorderWidget>::Id(), "Frame");
        auto text =
            design->ConstructWidget(*objects, GeneratedType<TextLabelWidget>::Id(), "Label");
        if (!root || !border || !text || !design->SetRoot(*objects, root.Value().Handle())) {
            return false;
        }

        auto overlay = objects->ResolveForWrite<OverlayWidget>(access, root.Value().Handle());
        if (!overlay) {
            return false;
        }

        auto frameSlot = overlay.Value().Get().Value()->AddChild(*objects, border.Value().Handle());
        auto labelSlot = overlay.Value().Get().Value()->AddChild(*objects, text.Value().Handle());
        if (!frameSlot || !labelSlot) {
            return false;
        }

        frameHandle = border.Value().Handle();
        labelHandle = text.Value().Handle();
        labelSlotHandle = labelSlot.Value();
        auto frameWidget = objects->Resolve<BorderWidget>(access, frameHandle);
        auto labelWidget = objects->Resolve<TextLabelWidget>(access, labelHandle);
        if (!frameWidget || !labelWidget) {
            return false;
        }

        frameId = frameWidget.Value().Get().Value()->StableId();
        labelId = labelWidget.Value().Get().Value()->StableId();
        if (useAsset) {
            return true;
        }

        auto native = screen->TakeElement(*objects);
        if (!native) {
            return false;
        }

        app.SetRoot(native.Value());
        return true;
    }

    Name Intern(StringView text) noexcept {
        auto interned = names.TryIntern(text);
        return interned ? interned.Value() : Name{};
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

    WidgetAnimation* NewAssetClip(StringView name) noexcept {
        const auto access = objects->OwnerAccess();
        // CreateAnimation의 AddReference는 owner(에셋) Borrow를 쥔 호출자만 부를 수 있다.
        auto owner = objects->ResolveForWrite<WidgetAsset>(access, asset->Handle());
        if (!owner) {
            return nullptr;
        }

        auto made = asset->CreateAnimation(*objects, name);
        if (!made) {
            return nullptr;
        }

        auto clip = objects->ResolveForWrite<WidgetAnimation>(access, made.Value().Handle());
        return clip ? clip.Value().Get().Value() : nullptr;
    }

    BorderWidget& Frame() noexcept {
        return *objects->ResolveForWrite<BorderWidget>(objects->OwnerAccess(), frameHandle)
                    .Value()
                    .Get()
                    .Value();
    }

    TextLabelWidget& Label() noexcept {
        return *objects->ResolveForWrite<TextLabelWidget>(objects->OwnerAccess(), labelHandle)
                    .Value()
                    .Get()
                    .Value();
    }

    Vec4 LabelSlotPadding() noexcept {
        auto slot = objects->Resolve<AlignedWidgetSlot>(objects->OwnerAccess(), labelSlotHandle);
        return slot ? slot.Value().Get().Value()->Layout().padding : Vec4{-1, -1, -1, -1};
    }

    bool SetLabelSlotPadding(Vec4 value) noexcept {
        auto slot =
            objects->ResolveForWrite<AlignedWidgetSlot>(objects->OwnerAccess(), labelSlotHandle);
        return slot && slot.Value().Get().Value()->SetPadding(*objects, value);
    }

    SystemAllocator allocator;
    NamePool names;
    TypeRegistry types;
    ModuleRegistration registration;
    UniquePtr<ObjectRegistry> objects;
    Application app;
    bool useAsset = false;
    WidgetAsset* asset = nullptr;
    UserWidget* screen = nullptr;
    ObjectHandle frameHandle{};
    ObjectHandle labelHandle{};
    ObjectHandle labelSlotHandle{};
    Guid frameId{};
    Guid labelId{};
};

// RUI1018 시험의 대상 위젯이다.
enum class PropertyProbeTarget : uint8 {
    Frame,
    Label,
    Self
};

// 곡선 하나(0초 from → 1초 to, 선형)다.
bool PropertyAnimationLine(TangentCurve& curve, float from, float to) noexcept {
    return curve.TryAddKey(0, from) && curve.TryAddKey(1, to);
}

// 계단 키 하나(Constant 보간)를 더한다.
bool PropertyAnimationStep(TangentCurve& curve, float time, float value) noexcept {
    auto added = curve.TryAddKey(time, value);
    return added && curve.TrySetKeyInterp(added.Value(), CurveInterp::Constant);
}

// 새 에셋에 속성 트랙 하나인 애니메이션을 두고 Compile이 RUI1018과 expected로 실패하고 대상 칸이
// 애니메이션 stable ID인지 본다(53.6.2절 4항).
bool PropertyCompileRejects(PropertyProbeTarget which, bool slot, WidgetAnimationChannel channel,
                            StringView property, ErrorCode expected) noexcept {
    PropertyAnimationBench bench(true);
    if (!bench.Build()) {
        return false;
    }

    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    TangentCurve curve(bench.allocator);
    WidgetAnimation* probe = bench.NewAssetClip("Probe");
    if (!PropertyAnimationLine(curve, 0, 4) || probe == nullptr) {
        return false;
    }

    const Guid target = which == PropertyProbeTarget::Frame   ? bench.frameId
                        : which == PropertyProbeTarget::Label ? bench.labelId
                                                              : Guid{};
    if (!probe->SetPropertyTrack(target, slot, channel, bench.Intern(property), curve)) {
        return false;
    }

    WidgetCompileDiagnostic diagnostic(bench.allocator);
    auto failed = bench.asset->Compile(*bench.objects, bench.allocator, nullptr, &diagnostic);
    return !failed && failed.Error() == expected &&
           diagnostic.code == WidgetCompileDiagnosticCode::AnimationPropertyInvalid &&
           diagnostic.widget == probe->StableId();
}

} // namespace

// 여백(slot padding·Border padding)과 색(Border tint 칸 넷)의 보간 값, 애니메이션하지 않는 칸 유지,
// restoreState 되돌림(53.6.2절 2항).
TEST(UiWidget_PropertyTrackAnimatesMarginsAndColors) {
    PropertyAnimationBench bench;
    REQUIRE(bench.Build());
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    WidgetAnimation* clip = bench.NewClip();
    REQUIRE(clip != nullptr);
    const Name padding = bench.Intern("padding");
    const Name tint = bench.Intern("tint");
    TangentCurve left(bench.allocator), right(bench.allocator), top(bench.allocator);
    TangentCurve red(bench.allocator), green(bench.allocator), blue(bench.allocator),
        alpha(bench.allocator);
    REQUIRE(PropertyAnimationLine(left, 0, 20) && PropertyAnimationLine(right, 10, 30));
    REQUIRE(PropertyAnimationLine(top, 4, 8));
    REQUIRE(PropertyAnimationLine(red, 0, 1) && PropertyAnimationLine(green, 1, 0) &&
            PropertyAnimationLine(blue, 0.5f, 0.5f) && PropertyAnimationLine(alpha, 0, 2));
    REQUIRE(clip->SetPropertyTrack(bench.labelId, true, WidgetAnimationChannel::MarginLeft, padding,
                                   left));
    REQUIRE(clip->SetPropertyTrack(bench.labelId, true, WidgetAnimationChannel::MarginRight,
                                   padding, right));
    REQUIRE(clip->SetPropertyTrack(bench.frameId, false, WidgetAnimationChannel::MarginTop, padding,
                                   top));
    REQUIRE(
        clip->SetPropertyTrack(bench.frameId, false, WidgetAnimationChannel::ColorR, tint, red));
    REQUIRE(
        clip->SetPropertyTrack(bench.frameId, false, WidgetAnimationChannel::ColorG, tint, green));
    REQUIRE(
        clip->SetPropertyTrack(bench.frameId, false, WidgetAnimationChannel::ColorB, tint, blue));
    REQUIRE(
        clip->SetPropertyTrack(bench.frameId, false, WidgetAnimationChannel::ColorA, tint, alpha));
    // 같은 정체는 곡선만 바꾼다(트랙 수 그대로).
    REQUIRE(clip->SetPropertyTrack(bench.labelId, true, WidgetAnimationChannel::MarginLeft, padding,
                                   left));
    CHECK(clip->Tracks().Size() == 7);

    REQUIRE(bench.SetLabelSlotPadding({1, 2, 3, 4}));
    REQUIRE(bench.Frame().SetPadding({5, 1, 7, 8}));
    REQUIRE(bench.Frame().SetTint(LinearColor(0.1f, 0.2f, 0.3f, 0.4f)));
    WidgetAnimationPlayback options;
    options.restoreState = true;
    WidgetAnimationEnd reason = WidgetAnimationEnd::Failed;
    options.onEnded = Delegate<void(WidgetAnimationEnd)>::CreateLambda(
        [&reason](WidgetAnimationEnd why) noexcept { reason = why; });
    auto player = bench.screen->PlayAnimation(*bench.objects, *clip, Move(options));
    REQUIRE(player);
    CHECK(bench.LabelSlotPadding() == Vec4(0, 2, 10, 4));
    CHECK(bench.Frame().Padding() == Vec4(5, 4, 7, 8));
    REQUIRE(player.Value()->Advance(0.5));
    // 애니메이션하는 칸만 바뀐다(slot Top·Bottom, Border Left·Right·Bottom은 그대로).
    CHECK(bench.LabelSlotPadding() == Vec4(10, 2, 20, 4));
    CHECK(bench.Frame().Padding() == Vec4(5, 6, 7, 8));
    const LinearColor half = bench.Frame().Tint();
    CHECK(half.r == 0.5f && half.g == 0.5f && half.b == 0.5f && half.a == 1.0f);

    // 재생 중 애니메이션하지 않는 칸을 바꾸면 남는다.
    REQUIRE(bench.SetLabelSlotPadding({10, 9, 20, 4}));
    REQUIRE(player.Value()->Advance(0.25));
    CHECK(bench.LabelSlotPadding() == Vec4(15, 9, 25, 4));
    // 값은 자르지 않는다(UE와 같다 — 알파 1.5).
    CHECK(bench.Frame().Tint().a == 1.5f);
    REQUIRE(player.Value()->Advance(1));
    CHECK(reason == WidgetAnimationEnd::Finished);
    // 애니메이션한 칸만 처음 값으로 돌아간다(재생 중 바꾼 Top 9는 남는다).
    CHECK(bench.LabelSlotPadding() == Vec4(1, 9, 3, 4));
    CHECK(bench.Frame().Padding() == Vec4(5, 1, 7, 8));
    const LinearColor restored = bench.Frame().Tint();
    CHECK(restored.r == 0.1f && restored.g == 0.2f && restored.b == 0.3f && restored.a == 0.4f);
    bench.app.SetRoot({});
}

// 보이기 트랙은 계단이다(키 사이는 앞 키 값 — 53.6.2절 3항). Constant가 아닌 키·정수가 아닌 값·범위
// 밖은 거절, restoreState는 처음 보이기로 되돌린다.
TEST(UiWidget_VisibilityTrackSteps) {
    PropertyAnimationBench bench;
    REQUIRE(bench.Build());
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    WidgetAnimation* clip = bench.NewClip();
    REQUIRE(clip != nullptr);
    TangentCurve steps(bench.allocator);
    REQUIRE(PropertyAnimationStep(
        steps, 0, static_cast<float>(static_cast<uint8>(WidgetVisibility::Hidden))));
    REQUIRE(PropertyAnimationStep(
        steps, 0.5f, static_cast<float>(static_cast<uint8>(WidgetVisibility::Collapsed))));
    REQUIRE(PropertyAnimationStep(
        steps, 1, static_cast<float>(static_cast<uint8>(WidgetVisibility::Visible))));
    REQUIRE(clip->SetTrack(bench.labelId, WidgetAnimationChannel::Visibility, steps));

    // 선형 키·정수가 아닌 값·범위 밖 값은 InvalidArgument다.
    TangentCurve linear(bench.allocator), fraction(bench.allocator), outside(bench.allocator);
    REQUIRE(PropertyAnimationLine(linear, 0, 1));
    REQUIRE(PropertyAnimationStep(fraction, 0, 1.5f));
    REQUIRE(PropertyAnimationStep(outside, 0, 9));
    const TangentCurve* invalids[] = {&linear, &fraction, &outside};
    for (const TangentCurve* invalid : invalids) {
        auto refused = clip->SetTrack(bench.frameId, WidgetAnimationChannel::Visibility, *invalid);
        REQUIRE(!refused);
        CHECK(refused.Error() == ErrorCode::InvalidArgument);
    }

    // 보이기는 이름을 쓰지 않는다(SetPropertyTrack은 속성 채널만).
    auto named = clip->SetPropertyTrack(bench.labelId, false, WidgetAnimationChannel::Visibility,
                                        bench.Intern("visibility"), steps);
    REQUIRE(!named);
    CHECK(named.Error() == ErrorCode::InvalidArgument);

    REQUIRE(bench.Label().SetVisibility(WidgetVisibility::SelfHitTestInvisible));
    auto player = bench.screen->PlayAnimation(*bench.objects, *clip, {.restoreState = true});
    REQUIRE(player);
    CHECK(bench.Label().GetVisibility() == Visibility::Hidden);
    REQUIRE(player.Value()->Advance(0.25));
    CHECK(bench.Label().GetVisibility() == Visibility::Hidden);
    REQUIRE(player.Value()->Advance(0.5));
    CHECK(bench.Label().GetVisibility() == Visibility::Collapsed);
    REQUIRE(player.Value()->Advance(1));
    CHECK(player.Value()->Status() == WidgetAnimationStatus::Ended);
    CHECK(bench.Label().GetVisibility() == Visibility::SelfHitTestInvisible);
    bench.app.SetRoot({});
}

// 트랙 규칙(53.6.2절 2항): 같은 칸 중복 AlreadyExists, 여백·색 혼합 TypeMismatch, 이름 None·속성이
// 아닌 채널 InvalidArgument, slot은 속성 채널만. 재생 시작: 테이블에 없는 속성·slot 없음 NotFound,
// 종류 다름 TypeMismatch.
TEST(UiWidget_PropertyTrackRules) {
    PropertyAnimationBench bench;
    REQUIRE(bench.Build());
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    TangentCurve curve(bench.allocator);
    REQUIRE(PropertyAnimationLine(curve, 0, 1));
    const Name padding = bench.Intern("padding");
    const Name tint = bench.Intern("tint");

    WidgetAnimation* clip = bench.NewClip();
    REQUIRE(clip != nullptr);
    REQUIRE(clip->SetPropertyTrack(bench.frameId, false, WidgetAnimationChannel::MarginLeft,
                                   padding, curve));
    auto mixed = clip->SetPropertyTrack(bench.frameId, false, WidgetAnimationChannel::ColorR,
                                        padding, curve);
    REQUIRE(!mixed);
    CHECK(mixed.Error() == ErrorCode::TypeMismatch);
    // slot 속성은 다른 정체다(섞임이 아니다).
    REQUIRE(clip->SetPropertyTrack(bench.frameId, true, WidgetAnimationChannel::MarginLeft, padding,
                                   curve));
    auto unnamed =
        clip->SetPropertyTrack(bench.frameId, false, WidgetAnimationChannel::ColorR, Name{}, curve);
    REQUIRE(!unnamed);
    CHECK(unnamed.Error() == ErrorCode::InvalidArgument);
    auto transform =
        clip->SetPropertyTrack(bench.frameId, false, WidgetAnimationChannel::Opacity, tint, curve);
    REQUIRE(!transform);
    CHECK(transform.Error() == ErrorCode::InvalidArgument);
    auto viaSetTrack = clip->SetTrack(bench.frameId, WidgetAnimationChannel::ColorA, curve);
    REQUIRE(!viaSetTrack);
    CHECK(viaSetTrack.Error() == ErrorCode::InvalidArgument);

    // 트랙 묶음 검사(저장된 트랙 — 에셋 Compile·재생 Bind와 같은 규칙).
    WidgetAnimationTrack first(bench.allocator), second(bench.allocator);
    first.target = second.target = bench.frameId;
    first.channel = second.channel = WidgetAnimationChannel::ColorG;
    first.parameter = second.parameter = tint;
    REQUIRE(first.curve.TryCopyFrom(curve) && second.curve.TryCopyFrom(curve));
    const WidgetAnimationTrack duplicate[] = {Move(first), Move(second)};
    auto repeated = ValidateWidgetAnimationTracks(Span<const WidgetAnimationTrack>(duplicate, 2));
    REQUIRE(!repeated);
    CHECK(repeated.Error() == ErrorCode::AlreadyExists);
    WidgetAnimationTrack slotted(bench.allocator);
    slotted.channel = WidgetAnimationChannel::TranslationX;
    slotted.slot = true;
    REQUIRE(slotted.curve.TryCopyFrom(curve));
    auto slotOnTransform = ValidateWidgetAnimationTrack(slotted);
    REQUIRE(!slotOnTransform);
    CHECK(slotOnTransform.Error() == ErrorCode::InvalidArgument);

    // 재생 시작 검사(코드로 만든 애니메이션 — 53.6.2절 4항).
    const auto refuse = [&](Guid target, bool slot, WidgetAnimationChannel channel, Name name,
                            ErrorCode expected) noexcept {
        WidgetAnimation* probe = bench.NewClip();
        if (probe == nullptr || !probe->SetPropertyTrack(target, slot, channel, name, curve)) {
            return false;
        }

        auto player = bench.screen->PlayAnimation(*bench.objects, *probe);
        return !player && player.Error() == expected;
    };
    CHECK(refuse(bench.frameId, false, WidgetAnimationChannel::MarginLeft, bench.Intern("bogus"),
                 ErrorCode::NotFound));
    // slot에는 tint가 없다.
    CHECK(refuse(bench.labelId, true, WidgetAnimationChannel::ColorR, tint, ErrorCode::NotFound));
    // TextLabel에는 padding이 없다.
    CHECK(refuse(bench.labelId, false, WidgetAnimationChannel::MarginTop, padding,
                 ErrorCode::NotFound));
    // 재생 UserWidget 자신은 slot이 없다.
    CHECK(refuse({}, true, WidgetAnimationChannel::MarginTop, padding, ErrorCode::NotFound));
    // Border padding은 여백이다(색 채널은 종류 다름).
    CHECK(refuse(bench.frameId, false, WidgetAnimationChannel::ColorB, padding,
                 ErrorCode::TypeMismatch));
    bench.app.SetRoot({});
}

// 저장·복원 뒤 새 채널과 slot이 남는다.
TEST(UiWidget_PropertyTrackSerializesChannelAndSlot) {
    PropertyAnimationBench bench;
    REQUIRE(bench.Build());
    Array<uint8> bytes(bench.allocator);
    const Name padding = bench.Intern("padding");
    {
        const auto access = bench.objects->OwnerAccess();
        ObjectAccessScope scope(access);
        WidgetAnimation* clip = bench.NewClip();
        REQUIRE(clip != nullptr);
        TangentCurve curve(bench.allocator), steps(bench.allocator);
        REQUIRE(PropertyAnimationLine(curve, 0, 12));
        REQUIRE(PropertyAnimationStep(steps, 0, 2));
        REQUIRE(clip->SetPropertyTrack(bench.labelId, true, WidgetAnimationChannel::MarginBottom,
                                       padding, curve));
        REQUIRE(clip->SetTrack(bench.frameId, WidgetAnimationChannel::Visibility, steps));
        auto saved = SaveObjectGraph(bench.allocator, *bench.objects, access, clip->Handle());
        REQUIRE(saved);
        bytes = Move(saved.Value());
    }

    NamePool otherNames(bench.allocator);
    REQUIRE(otherNames.Initialize());
    RegistryOptions options;
    options.names = &otherNames;
    ObjectRegistry target(bench.allocator, bench.types, {0x554957, 4142}, options);
    {
        const auto access = target.OwnerAccess();
        ObjectAccessScope scope(access);
        auto loaded = LoadObjectGraph(bench.allocator, target, bench.types, access, bytes.View());
        REQUIRE(loaded);
        auto clip = target.Resolve<WidgetAnimation>(access, loaded.Value().Handle());
        REQUIRE(clip);
        auto tracks = clip.Value().Get().Value()->Tracks();
        REQUIRE(tracks.Size() == 2);
        CHECK(tracks[0].target == bench.labelId && tracks[0].slot);
        CHECK(tracks[0].channel == WidgetAnimationChannel::MarginBottom);
        auto name = otherNames.Acquire(tracks[0].parameter);
        REQUIRE(name);
        CHECK(name.Value().View() == StringView("padding"));
        CHECK(tracks[0].curve.Evaluate(0.5f) == 6.0f);
        CHECK(tracks[1].channel == WidgetAnimationChannel::Visibility && !tracks[1].slot);
        CHECK(tracks[1].curve.Keys()[0].interp == CurveInterp::Constant);
    }

    // 화면 정리는 bench Registry 접근 안에서 한다(target 접근으로 bench 객체를 풀지 않는다).
    const auto benchAccess = bench.objects->OwnerAccess();
    ObjectAccessScope benchScope(benchAccess);
    bench.app.SetRoot({});
}

// 에셋 Compile의 RUI1018(53.6.2절 4항): 테이블에 없는 속성, slot 트랙인데 slot 형식에 속성이 없음,
// 종류 불일치. 대상 칸은 애니메이션 stable ID다. 맞는 트랙은 Compile·인스턴스 재생이 된다.
TEST(UiWidget_AssetCompileRejectsInvalidAnimationProperty) {
    PropertyAnimationBench bench(true);
    REQUIRE(bench.Build());
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    TangentCurve curve(bench.allocator);
    REQUIRE(PropertyAnimationLine(curve, 0, 4));
    WidgetAnimation* clip = bench.NewAssetClip("Slide");
    REQUIRE(clip != nullptr);
    REQUIRE(clip->SetPropertyTrack(bench.labelId, true, WidgetAnimationChannel::MarginLeft,
                                   bench.Intern("padding"), curve));
    auto compiled = bench.asset->Compile(*bench.objects, bench.allocator);
    REQUIRE(compiled);
    auto instance = compiled.Value().Instantiate(*bench.objects);
    REQUIRE(instance);

    using Probe = PropertyProbeTarget;
    CHECK(PropertyCompileRejects(Probe::Frame, false, WidgetAnimationChannel::ColorR, "glow",
                                 ErrorCode::NotFound));
    CHECK(PropertyCompileRejects(Probe::Label, true, WidgetAnimationChannel::ColorR, "tint",
                                 ErrorCode::NotFound));
    CHECK(PropertyCompileRejects(Probe::Self, true, WidgetAnimationChannel::MarginTop, "padding",
                                 ErrorCode::NotFound));
    CHECK(PropertyCompileRejects(Probe::Label, false, WidgetAnimationChannel::MarginTop, "padding",
                                 ErrorCode::NotFound));
    CHECK(PropertyCompileRejects(Probe::Frame, false, WidgetAnimationChannel::ColorA, "padding",
                                 ErrorCode::TypeMismatch));
    CHECK(WidgetCompileDiagnosticName(WidgetCompileDiagnosticCode::AnimationPropertyInvalid) ==
          StringView("AnimationPropertyInvalid"));
}

} // namespace rocks::ui
