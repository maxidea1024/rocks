#include "RichTextWidgetTestSupport.h"
#include "WarningCapture.h"

#include <Object/NativeClass.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Text/RichText/RichText.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Layout/SpacerWidget.generated.h>
#include <UiWidget/Text/RichTextBlockDecorator.generated.h>
#include <UiWidget/Text/RichTextWidgetDecorator.generated.h>

// 데코레이터 클래스와 인라인 Widget 시험이다(Docs/Design/UiToolkit/53-Ut6Completion/
// 53.09-Uh4Design.ko.md 53.9.3절 UH4b): 클래스 순서·건너뛰기, 다시 만들 때 앞 Widget 해체·수거,
// 실패하면 앞 Widget 유지, 명시 해제는 바로·버린 Element는 다음 프레임 해체, 툴팁 사본.

namespace rocks::ui {

using test::RichBench;

namespace {

constexpr Vec2 InlineProbeSize{20, 6};
constexpr StringView InlineProbeTag = "probe";
const Geometry InlineViewport = Geometry::Root({200, 60}, {});

// 만들기·해체를 세는 인라인 화면이다(크기는 InlineProbeSize).
class InlineProbe final : public UserWidget {
    ROCKS_NATIVE_TYPE(InlineProbe, rocks::ui::UserWidget, 0x5a0d1c5f3be24e18ull,
                      0x9c47f2a6d1b80e35ull)

public:
    explicit InlineProbe(Allocator& allocator) noexcept : UserWidget(allocator) {
    }

    Result<void> OnInitializeTree(ObjectRegistry& objects) noexcept override {
        const auto access = objects.OwnerAccess();
        auto tree = objects.ResolveForWrite<WidgetTree>(access, Tree());
        if (!tree) {
            return Result<void>::Failure(tree.Error());
        }

        WidgetTree& widgets = *tree.Value().Get().Value();
        auto made = widgets.ConstructWidget(objects, GeneratedType<SpacerWidget>::Id(), "Space");
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        auto space = objects.ResolveForWrite<SpacerWidget>(access, made.Value().Handle());
        if (!space) {
            return Result<void>::Failure(space.Error());
        }

        if (auto sized = space.Value().Get().Value()->SetSize(InlineProbeSize); !sized) {
            return sized;
        }

        return widgets.SetRoot(objects, made.Value().Handle());
    }

    void OnConstruct() noexcept override {
        ++constructs;
    }

    void OnDestruct() noexcept override {
        ++destructs;
        ++totalDestructs;
        // 한 번만 부른다(hook이 화면을 다시 만든다).
        Delegate<void()> hook = Move(onDestruct);
        hook.ExecuteIfBound();
    }

    // 모든 화면을 합친 해체 수다(만들기에 실패해 handle을 얻지 못한 화면까지 센다).
    static inline uint32 totalDestructs = 0;

    uint32 constructs = 0;
    uint32 destructs = 0;
    Delegate<void()> onDestruct;
};

// <probe/>를 InlineProbe로 바꾼다. 만든 handle을 순서대로 남긴다. fail이 켜져 있으면 IoError다.
class ProbeDecorator final : public RichTextWidgetDecorator {
    ROCKS_NATIVE_TYPE(ProbeDecorator, rocks::ui::RichTextWidgetDecorator, 0x2f64b1d87ac94c02ull,
                      0xb3e85d0917fa6c41ull)

public:
    explicit ProbeDecorator(Allocator& allocator) noexcept
        : RichTextWidgetDecorator(allocator), made(allocator) {
    }

    bool Supports(const RichTextTagView& tag) const noexcept override {
        return tag.Name() == InlineProbeTag;
    }

    Result<RootRef<Widget>> CreateWidget(ObjectRegistry& objects, ObjectHandle owner,
                                         const RichTextTagView&) noexcept override {
        using Made = Result<RootRef<Widget>>;
        if (fail) {
            return Made::Failure(ErrorCode::IoError);
        }

        auto widget = ConstructInlineWidget(objects, owner, ObjectTypeIdOf<InlineProbe>());
        if (widget) {
            if (auto kept = made.TryPushBack(widget.Value().Handle()); !kept) {
                return Made::Failure(kept.Error());
            }
        }

        return widget;
    }

    Array<ObjectHandle> made;
    bool fail = false;
};

// 같은 태그를 빨간 글자로 바꾸는 데코레이터 클래스다(클래스 순서 시험).
class RedTagDecorator final : public RichTextBlockDecorator {
    ROCKS_NATIVE_TYPE(RedTagDecorator, rocks::ui::RichTextBlockDecorator, 0x71c3e95a0d284bf6ull,
                      0x8a16cf43be705d29ull)

public:
    explicit RedTagDecorator(Allocator& allocator) noexcept : RichTextBlockDecorator(allocator) {
    }

    class Styler final : public RichTextDecorator {
    public:
        bool Supports(const RichTextTagView& tag) const noexcept override {
            return tag.Name() == InlineProbeTag;
        }

        Result<RichTextDecoration> Decorate(Allocator&, const RichTextTagView&,
                                            const FontStyle&) noexcept override {
            RichTextDecoration decoration;
            decoration.style.underline = true;
            return Result<RichTextDecoration>::Success(Move(decoration));
        }
    };

    Result<SharedPtr<RichTextDecorator>> CreateDecorator(ObjectRegistry& objects,
                                                         ObjectHandle) noexcept override {
        using Made = Result<SharedPtr<RichTextDecorator>>;
        auto styler = SharedPtr<Styler>::TryMake(objects.ObjectAllocator());
        return styler ? Made::Success(SharedPtr<RichTextDecorator>(styler.Value()))
                      : Made::Failure(styler.Error());
    }
};

// 시험이 다루는 글자 위젯이다. 객체의 함수는 그 객체의 Borrow를 쥔 채 불러야 하므로(참조 배열을
// 바꾸는 함수가 확인한다) `->`로 부르는 동안만 쥔다. 부름 사이에는 놓아 수집을 막지 않는다.
class InlineText {
public:
    class Held {
    public:
        explicit Held(Borrow<RichTextBlockWidget>&& borrow) noexcept : borrow_(Move(borrow)) {
        }

        RichTextBlockWidget* operator->() noexcept {
            return borrow_.Get().Value();
        }

    private:
        Borrow<RichTextBlockWidget> borrow_;
    };

    InlineText() noexcept = default;

    InlineText(ObjectRegistry& objects, ObjectHandle handle) noexcept
        : objects_(&objects), handle_(handle) {
    }

    // 살아 있는 글자 위젯을 가리키는지다.
    explicit operator bool() const noexcept {
        return objects_ != nullptr &&
               objects_->Resolve<RichTextBlockWidget>(objects_->OwnerAccess(), handle_);
    }

    // 살아 있을 때만 부른다.
    Held operator->() const noexcept {
        auto borrow =
            objects_->ResolveForWrite<RichTextBlockWidget>(objects_->OwnerAccess(), handle_);
        return Held(Move(borrow.Value()));
    }

private:
    ObjectRegistry* objects_ = nullptr;
    ObjectHandle handle_;
};

// 시험 화면과 시험 클래스 등록이다.
struct DecoratorBench {
    bool Build(uint32 seed, StringView markup) noexcept {
        if (!rich.Build(seed, markup)) {
            return false;
        }

        auto probe = RegisterNativeClass<InlineProbe>(rich.types);
        auto decorator = RegisterNativeClass<ProbeDecorator>(rich.types);
        auto red = RegisterNativeClass<RedTagDecorator>(rich.types);
        return probe && decorator && red;
    }

    ObjectRegistry& Objects() noexcept {
        return *rich.objects;
    }

    InlineText Text() noexcept {
        return InlineText(Objects(), rich.handle);
    }

    ProbeDecorator* Decorator() noexcept {
        const InlineText text = Text();
        if (!text) {
            return nullptr;
        }

        auto decorator = Objects().ResolveForWrite<ProbeDecorator>(
            Objects().OwnerAccess(),
            text->FindDecorator(Objects(), ObjectTypeIdOf<ProbeDecorator>()));
        return decorator ? decorator.Value().Get().Value() : nullptr;
    }

    // 살아 있지 않으면 null이다.
    InlineProbe* Probe(ObjectHandle handle) noexcept {
        auto probe = Objects().ResolveForWrite<InlineProbe>(Objects().OwnerAccess(), handle);
        return probe ? probe.Value().Get().Value() : nullptr;
    }

    RichBench rich;
};

const ClassRef<RichTextBlockDecorator> ProbeClasses[] = {
    ClassRef<RichTextBlockDecorator>(ObjectTypeIdOf<ProbeDecorator>())};

} // namespace

// 태그 자리에 Widget이 놓이고 줄 폭을 차지한다. 글자를 바꾸면 새 Widget이 생기고, 앞 Widget은 다음
// 프레임에 해체되어 수거된다. 명시 해제는 바로 해체하고 데코레이터 객체도 남지 않는다.
TEST(UiWidget_RichTextInlineWidgetFollowsTheMarkup) {
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    DecoratorBench bench;
    REQUIRE(bench.Build(20, "ab<probe alt=\"[p]\"/>c"));
    ObjectRegistry& objects = bench.Objects();
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    const InlineText text = bench.Text();
    REQUIRE(text);
    REQUIRE(text->SetDecoratorClasses(ProbeClasses));
    Application app(bench.rich.allocator);
    ObjectHandle first;
    ObjectHandle second;
    ObjectHandle decoratorHandle;
    {
        auto element = text->TakeElement(objects);
        REQUIRE(element);
        app.SetRoot(element.Value());
        REQUIRE(app.PrepareLayout(InlineViewport, 1));
        RichText& rich = StaticElementCast<RichText>(*element.Value());
        REQUIRE(rich.ObjectCount() == 1);
        CHECK(rich.ObjectKind(0) == RichTextObjectKind::Element);
        CHECK(rich.DefaultAccessibleText().SourcePattern() == "ab[p]c");
        const Optional<Box2<float>> bounds = rich.ObjectBounds(0);
        REQUIRE(bounds);
        CHECK(bounds->max - bounds->min == InlineProbeSize);
        // 붙은 뒤에는 클래스를 바꾸지 못한다.
        CHECK(text->SetDecoratorClasses({}).Error() == ErrorCode::Busy);
    }

    ProbeDecorator* decorator = bench.Decorator();
    REQUIRE(decorator);
    decoratorHandle = decorator->Handle();
    REQUIRE(decorator->made.Size() == 1);
    first = decorator->made[0];
    REQUIRE(bench.Probe(first));
    CHECK(bench.Probe(first)->constructs == 1);

    const Text next = Text::FromValue("<probe/>d");
    REQUIRE(text->SetText(next));
    REQUIRE(decorator->made.Size() == 2);
    second = decorator->made[1];
    // 소멸자 안에서는 사용자 hook이 돌지 않고, 대기열이 붙잡아 수거되지 않는다.
    REQUIRE(objects.Collect(access));
    REQUIRE(bench.Probe(first));
    CHECK(bench.Probe(first)->destructs == 0);
    CHECK(app.PendingTeardownCount() == 1);
    app.BeginFrame();
    REQUIRE(bench.Probe(first));
    CHECK(bench.Probe(first)->destructs == 1);
    REQUIRE(objects.Collect(access));
    CHECK(!bench.Probe(first));
    REQUIRE(bench.Probe(second));
    CHECK(bench.Probe(second)->destructs == 0);

    // 명시 해제다.
    text->ReleaseElements();
    REQUIRE(bench.Probe(second));
    CHECK(bench.Probe(second)->destructs == 1);
    CHECK(app.PendingTeardownCount() == 0);
    CHECK(text->FindDecorator(objects, ObjectTypeIdOf<ProbeDecorator>()).IsNull());
    app.SetRoot({});
    REQUIRE(objects.Collect(access));
    CHECK(!bench.Probe(second));
    CHECK(!objects.Resolve<ProbeDecorator>(access, decoratorHandle));
    app.Shutdown();
    CHECK(warnings.UiWarnings() == 0);
}

// 다시 만들기가 실패하면(셰이핑 오류) 앞 Widget과 Element가 그대로 남고, 만들다 만 Widget은
// 해체된다. 색 바꾸기도 같다.
TEST(UiWidget_RichTextInlineWidgetSurvivesAFailedRebuild) {
    DecoratorBench bench;
    REQUIRE(bench.Build(21, "a<probe/>b"));
    ObjectRegistry& objects = bench.Objects();
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    const InlineText text = bench.Text();
    REQUIRE(text);
    REQUIRE(text->SetDecoratorClasses(ProbeClasses));
    Application app(bench.rich.allocator);
    auto element = text->TakeElement(objects);
    REQUIRE(element);
    app.SetRoot(element.Value());
    REQUIRE(app.PrepareLayout(InlineViewport, 1));
    ProbeDecorator* decorator = bench.Decorator();
    REQUIRE(decorator && decorator->made.Size() == 1);
    RichText& rich = StaticElementCast<RichText>(*element.Value());
    const Element* before = rich.ChildAt(1);

    const Text next = Text::FromValue("<probe/>cd");
    bench.rich.shaper->failNext = true;
    CHECK(text->SetText(next).Error() == ErrorCode::IoError);
    bench.rich.shaper->failNext = true;
    CHECK(text->SetTint({1, 0, 0, 1}).Error() == ErrorCode::IoError);
    REQUIRE(decorator->made.Size() == 3);
    CHECK(rich.ChildAt(1) == before);
    CHECK(rich.GetPlainText() == "a\xEF\xBF\xBC"
                                 "b");
    REQUIRE(app.PrepareLayout(InlineViewport, 1));
    const Optional<Box2<float>> bounds = rich.ObjectBounds(0);
    REQUIRE(bounds);
    CHECK(bounds->max - bounds->min == InlineProbeSize);
    app.BeginFrame();
    REQUIRE(bench.Probe(decorator->made[0]) && bench.Probe(decorator->made[1]) &&
            bench.Probe(decorator->made[2]));
    CHECK(bench.Probe(decorator->made[0])->destructs == 0);
    CHECK(bench.Probe(decorator->made[1])->destructs == 1);
    CHECK(bench.Probe(decorator->made[2])->destructs == 1);

    // Widget을 못 만들면 알 수 없는 태그처럼 아무것도 넣지 않는다.
    decorator->fail = true;
    REQUIRE(text->SetText(next));
    CHECK(rich.GetPlainText() == "cd" && rich.ObjectCount() == 0);
    text->ReleaseElements();
    app.SetRoot({});
    app.Shutdown();
}

// 해제 없이 버린 화면은 다음 프레임에 인라인 Widget을 해체한다. 말줄임 전체 글자 툴팁은 새 Widget을
// 만든다.
TEST(UiWidget_RichTextInlineWidgetToolTipCopyAndDroppedTree) {
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    DecoratorBench bench;
    REQUIRE(bench.Build(22, "<probe/>abcdefghijklmnopqrstuvwxyz"));
    ObjectRegistry& objects = bench.Objects();
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    const InlineText text = bench.Text();
    REQUIRE(text);
    REQUIRE(text->SetDecoratorClasses(ProbeClasses));
    Application app(bench.rich.allocator);
    ProbeDecorator* decorator = nullptr;
    {
        auto element = text->TakeElement(objects);
        REQUIRE(element);
        RichText& rich = StaticElementCast<RichText>(*element.Value());
        REQUIRE(rich.SetOverflow(TextOverflow::End));
        app.SetRoot(element.Value());
        REQUIRE(app.PrepareLayout(Geometry::Root({50, 20}, {}), 1));
        REQUIRE(rich.Label()->IsElided());
        decorator = bench.Decorator();
        REQUIRE(decorator && decorator->made.Size() == 1);
        auto tip = rich.MakeToolTip();
        REQUIRE(tip && tip.Value());
        REQUIRE(decorator->made.Size() == 2);
        CHECK(decorator->made[0] != decorator->made[1]);
    }

    // 툴팁을 버렸다 — 그 Widget만 다음 프레임에 해체한다.
    app.BeginFrame();
    REQUIRE(bench.Probe(decorator->made[0]) && bench.Probe(decorator->made[1]));
    CHECK(bench.Probe(decorator->made[0])->destructs == 0);
    CHECK(bench.Probe(decorator->made[1])->destructs == 1);

    // 화면을 해제 없이 버렸다.
    const ObjectHandle shown = decorator->made[0];
    app.SetRoot({});
    REQUIRE(bench.Probe(shown));
    CHECK(bench.Probe(shown)->destructs == 0);
    app.BeginFrame();
    REQUIRE(bench.Probe(shown));
    CHECK(bench.Probe(shown)->destructs == 1);

    // 다시 만들면 앞 데코레이터를 놓고 새 객체로 시작한다.
    {
        auto again = text->TakeElement(objects);
        REQUIRE(again);
        text->ReleaseElements();
    }

    app.Shutdown();
    CHECK(warnings.UiWarnings() == 0);
}

// 글자 사이 그림 Widget의 자리는 누름을 받지 않는다. 뒤에 놓인 요소가 눌린다.
TEST(UiWidget_RichTextInlineWidgetLetsPointersThrough) {
    DecoratorBench bench;
    REQUIRE(bench.Build(24, "ab<probe/>c"));
    ObjectRegistry& objects = bench.Objects();
    ObjectAccessScope scope(objects.OwnerAccess());
    const InlineText text = bench.Text();
    REQUIRE(text);
    REQUIRE(text->SetDecoratorClasses(ProbeClasses));
    Allocator& allocator = bench.rich.allocator;
    Application app(allocator);
    auto element = text->TakeElement(objects);
    auto root = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto behind = SharedPtr<Button>::TryMake(allocator, allocator);
    REQUIRE(element && root && behind);
    behind.Value()->SetDesiredSize(InlineViewport.size);
    REQUIRE(root.Value()->TryAddChild(behind.Value()));
    REQUIRE(root.Value()->TryAddChild(element.Value()));
    app.SetRoot(root.Value());
    REQUIRE(app.PrepareLayout(InlineViewport, 1));
    const Optional<Box2<float>> bounds =
        StaticElementCast<RichText>(*element.Value()).ObjectBounds(0);
    REQUIRE(bounds);
    CHECK(app.HitTest((bounds->min + bounds->max) * 0.5f) == behind.Value().Get());
    text->ReleaseElements();
    app.SetRoot({});
    app.Shutdown();
}

// 해체 hook이 같은 글자 위젯을 다시 만들면 새 화면의 데코레이터와 Widget은 놓이지 않는다.
TEST(UiWidget_RichTextInlineWidgetTeardownMayRebuild) {
    DecoratorBench bench;
    REQUIRE(bench.Build(25, "a<probe/>b"));
    ObjectRegistry& objects = bench.Objects();
    ObjectAccessScope scope(objects.OwnerAccess());
    const InlineText text = bench.Text();
    REQUIRE(text);
    const ClassRef<RichTextBlockDecorator> classes[] = {
        ClassRef<RichTextBlockDecorator>(ObjectTypeIdOf<ProbeDecorator>()),
        ClassRef<RichTextBlockDecorator>(ObjectTypeIdOf<RedTagDecorator>())};
    REQUIRE(text->SetDecoratorClasses(classes));
    SharedPtr<Element> rebuilt;
    {
        auto element = text->TakeElement(objects);
        REQUIRE(element);
        const ProbeDecorator* decorator = bench.Decorator();
        REQUIRE(decorator && decorator->made.Size() == 1);
        InlineProbe* probe = bench.Probe(decorator->made[0]);
        REQUIRE(probe);
        probe->onDestruct = Delegate<void()>::CreateLambda([&objects, &rebuilt, text]() noexcept {
            if (auto again = text->TakeElement(objects)) {
                rebuilt = Move(again.Value());
            }
        });
        text->ReleaseElements();
    }

    REQUIRE(rebuilt);
    CHECK(text->CachedElement() == rebuilt);
    const ProbeDecorator* decorator = bench.Decorator();
    REQUIRE(decorator && decorator->made.Size() == 1);
    REQUIRE(bench.Probe(decorator->made[0]));
    CHECK(bench.Probe(decorator->made[0])->destructs == 0);
    CHECK(!text->FindDecorator(objects, ObjectTypeIdOf<RedTagDecorator>()).IsNull());
    text->ReleaseElements();
    CHECK(text->FindDecorator(objects, ObjectTypeIdOf<ProbeDecorator>()).IsNull());
}

// 앱에 붙기 전에 버려진 인라인 Widget도 해체된다: 글자를 바꾸면 다음에 만들 때, 첫 만들기가
// 실패하면 바로.
TEST(UiWidget_RichTextInlineWidgetDroppedBeforeAttachIsReleased) {
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    DecoratorBench bench;
    REQUIRE(bench.Build(26, "a<probe/>b"));
    ObjectRegistry& objects = bench.Objects();
    ObjectAccessScope scope(objects.OwnerAccess());
    const InlineText text = bench.Text();
    REQUIRE(text);
    REQUIRE(text->SetDecoratorClasses(ProbeClasses));
    InlineProbe::totalDestructs = 0;
    // 본문 셰이핑이 실패한다. RichText가 그 실패를 Warning 하나로 남긴다.
    bench.rich.shaper->failNext = true;
    CHECK(text->TakeElement(objects).Error() == ErrorCode::IoError);
    CHECK(InlineProbe::totalDestructs == 1);
    CHECK(warnings.UiWarnings() == 1);

    {
        auto element = text->TakeElement(objects);
        REQUIRE(element);
        REQUIRE(text->SetText(Text::FromValue("<probe/>c")));
        CHECK(InlineProbe::totalDestructs == 1);
        REQUIRE(text->SetText(Text::FromValue("<probe/>d")));
        CHECK(InlineProbe::totalDestructs == 2);
        text->ReleaseElements();
        CHECK(InlineProbe::totalDestructs == 4);
    }

    CHECK(warnings.UiWarnings() == 1);
}

// 순서는 SetDecorators로 준 것 → 클래스 순이다. 빈 참조는 조용히, 추상·미등록 클래스는 Warning을
// 남기고 건너뛴다.
TEST(UiWidget_RichTextDecoratorClassOrderAndSkips) {
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    DecoratorBench bench;
    REQUIRE(bench.Build(23, "<probe>a</>"));
    ObjectRegistry& objects = bench.Objects();
    ObjectAccessScope scope(objects.OwnerAccess());
    const InlineText text = bench.Text();
    REQUIRE(text);
    using Decorator = ClassRef<RichTextBlockDecorator>;
    const Decorator redFirst[] = {
        Decorator{}, Decorator(GeneratedType<RichTextWidgetDecorator>::Id()),
        Decorator(TypeId{0x4e4f4e45, 1}), Decorator(ObjectTypeIdOf<RedTagDecorator>()),
        Decorator(ObjectTypeIdOf<ProbeDecorator>())};
    REQUIRE(text->SetDecoratorClasses(redFirst));
    CHECK(text->DecoratorClasses().Size() == 5);
    warnings.Watch("UiWidget.RichTextBlock", "decorator class is skipped");
    {
        auto element = text->TakeElement(objects);
        REQUIRE(element);
        // 앞 클래스가 이긴다 — 글자가 남고 객체는 없다.
        const RichText& rich = StaticElementCast<RichText>(*element.Value());
        CHECK(rich.GetPlainText() == "a" && rich.ObjectCount() == 0);
    }

    CHECK(warnings.Watched() == 2);
    text->ReleaseElements();
    const Decorator probeFirst[] = {Decorator(ObjectTypeIdOf<ProbeDecorator>()),
                                    Decorator(ObjectTypeIdOf<RedTagDecorator>())};
    REQUIRE(text->SetDecoratorClasses(probeFirst));
    {
        auto element = text->TakeElement(objects);
        REQUIRE(element);
        CHECK(StaticElementCast<RichText>(*element.Value()).ObjectCount() == 1);
        text->ReleaseElements();
    }

    // SetDecorators로 준 것이 클래스보다 먼저다.
    auto styler = SharedPtr<RedTagDecorator::Styler>::TryMake(bench.rich.allocator);
    REQUIRE(styler);
    const SharedPtr<RichTextDecorator> own[] = {styler.Value()};
    REQUIRE(text->SetDecorators(own));
    {
        auto element = text->TakeElement(objects);
        REQUIRE(element);
        CHECK(StaticElementCast<RichText>(*element.Value()).ObjectCount() == 0);
        text->ReleaseElements();
    }
}

} // namespace rocks::ui
