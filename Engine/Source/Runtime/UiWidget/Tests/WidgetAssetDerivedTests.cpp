#include <Core/Memory/SystemAllocator.h>
#include <Object/ConstructionContext.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiWidget/Controls/ButtonWidget.generated.h>
#include <UiWidget/Controls/CheckBoxWidget.generated.h>
#include <UiWidget/Layout/HorizontalBoxWidget.generated.h>
#include <UiWidget/Core/ContentWidget.generated.h>
#include <UiWidget/Core/NamedSlotWidget.generated.h>
#include <UiWidget/Core/PanelWidget.generated.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/Widget.generated.h>
#include <UiWidget/Core/WidgetAsset.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Layout/BorderWidget.generated.h>

// 파생 WidgetAsset 시험이다(Docs/Design/UiToolkit/51-Ut5Completion/51.08-Ug4Design.ko.md UG4a —
// UE 자식 위젯 블루프린트의 트리 주인과 이름 있는 slot 내용):
//   - 파생 인스턴스가 부모 트리와 자기 slot 내용을 갖고, 부모를 고친 뒤 다시 Compile하면 반영된다
//   - 세 단계 사슬: 부모 내용 안의 slot을 손자가 채운다
//   - 거절: 안정 ID·이름 충돌, 순환 부모, 없는 slot, 두 번 채움·원래 내용 있는 slot, 주인 위 트리
//   - slot 내용 API 규칙
namespace rocks::ui {

namespace {

struct DerivedBench {
    explicit DerivedBench(Allocator& allocator) noexcept
        : types(allocator), modules(types, allocator), objects(allocator, types, {0x55473441, 1}),
          game(allocator, types, {0x55473441, 2}) {
    }

    TypeRegistry types;
    ModuleRegistration modules;
    ObjectRegistry objects;
    // 템플릿을 인스턴스로 만드는 다른 Registry다.
    ObjectRegistry game;
};

// 새 WidgetAsset을 만든다(트리 포함 — objects 범위 안에서 부른다).
ObjectHandle DerivedMakeAsset(ObjectRegistry& objects, Array<RootRef<WidgetAsset>>& keep) noexcept {
    auto made =
        objects.NewObject<WidgetAsset>(objects.OwnerAccess(), GeneratedType<WidgetAsset>::Id());
    if (!made) {
        return ObjectHandle{};
    }

    auto asset = objects.ResolveForWrite<WidgetAsset>(objects.OwnerAccess(), made.Value().Handle());
    if (!asset || !asset.Value().Get().Value()->Initialize(objects)) {
        return ObjectHandle{};
    }

    const ObjectHandle handle = made.Value().Handle();
    return keep.TryPushBack(Move(made.Value())) ? handle : ObjectHandle{};
}

// asset 트리에 type의 name Widget을 만든다(트리에 붙이지 않는다).
ObjectHandle DerivedConstruct(ObjectRegistry& objects, ObjectHandle asset, TypeId type,
                              StringView name) noexcept {
    auto widgetAsset = objects.Resolve<WidgetAsset>(objects.OwnerAccess(), asset);
    if (!widgetAsset) {
        return ObjectHandle{};
    }

    auto tree = objects.ResolveForWrite<WidgetTree>(objects.OwnerAccess(),
                                                    widgetAsset.Value().Get().Value()->Tree());
    if (!tree) {
        return ObjectHandle{};
    }

    auto made = tree.Value().Get().Value()->ConstructWidget(objects, type, name);
    return made ? made.Value().Handle() : ObjectHandle{};
}

// asset 트리에 위젯 접근 함수 fn(WidgetTree&)을 부른다.
template <class Fn>
bool DerivedEditTree(ObjectRegistry& objects, ObjectHandle asset, Fn&& fn) noexcept {
    auto widgetAsset = objects.Resolve<WidgetAsset>(objects.OwnerAccess(), asset);
    if (!widgetAsset) {
        return false;
    }

    auto tree = objects.ResolveForWrite<WidgetTree>(objects.OwnerAccess(),
                                                    widgetAsset.Value().Get().Value()->Tree());
    return tree && fn(*tree.Value().Get().Value());
}

// content(BorderWidget)의 내용을 child로 한다.
bool DerivedSetContent(ObjectRegistry& objects, ObjectHandle content, ObjectHandle child) noexcept {
    auto widget = objects.ResolveForWrite<ContentWidget>(objects.OwnerAccess(), content);
    return widget && widget.Value().Get().Value()->SetContent(objects, child).IsOk();
}

// 부모 트리: root "Frame"(Border) 안에 slot "Body".
ObjectHandle DerivedMakeParent(DerivedBench& bench, Array<RootRef<WidgetAsset>>& keep,
                               ObjectHandle& frame) noexcept {
    ObjectRegistry& objects = bench.objects;
    const ObjectHandle parent = DerivedMakeAsset(objects, keep);
    frame = DerivedConstruct(objects, parent, GeneratedType<BorderWidget>::Id(), "Frame");
    const ObjectHandle body =
        DerivedConstruct(objects, parent, GeneratedType<NamedSlotWidget>::Id(), "Body");
    const bool built = !frame.IsNull() && !body.IsNull() &&
                       DerivedSetContent(objects, frame, body) &&
                       DerivedEditTree(objects, parent, [&](WidgetTree& tree) noexcept {
                           return tree.SetRoot(objects, frame).IsOk();
                       });
    return built ? parent : ObjectHandle{};
}

// asset이 parent의 slot에 type의 name Widget을 넣는 파생 에셋이 되게 한다(만든 내용 handle).
ObjectHandle DerivedFill(ObjectRegistry& objects, ObjectHandle asset, ObjectHandle parent,
                         StringView slot, TypeId type, StringView name) noexcept {
    const ObjectHandle content = DerivedConstruct(objects, asset, type, name);
    if (content.IsNull()) {
        return ObjectHandle{};
    }

    auto widgetAsset = objects.ResolveForWrite<WidgetAsset>(objects.OwnerAccess(), asset);
    if (!widgetAsset || !widgetAsset.Value().Get().Value()->SetParentAsset(objects, parent)) {
        return ObjectHandle{};
    }

    const bool set = DerivedEditTree(objects, asset, [&](WidgetTree& tree) noexcept {
        return tree.SetNamedSlotContent(objects, slot, content).IsOk();
    });
    return set ? content : ObjectHandle{};
}

// source Widget을 그래프로 복사해 asset 트리의 Widget으로 만든다(안정 ID·이름이 그대로다 — 다른
// 에셋에서 붙여 넣은 Widget). 만든 handle이다.
ObjectHandle DerivedCopy(ObjectRegistry& objects, ObjectHandle source, ObjectHandle asset,
                         Allocator& allocator, Array<RootRef<Widget>>& keep) noexcept {
    const auto access = objects.OwnerAccess();
    ObjectGraphSaveOptions options;
    options.externals = GraphExternalPolicy::Include;
    options.writeNodeTable = true;
    auto saved = SaveObjectGraphSet(allocator, objects, access, {&source, 1}, options);
    auto widgetAsset = objects.Resolve<WidgetAsset>(access, asset);
    if (!saved || !widgetAsset) {
        return ObjectHandle{};
    }

    const ObjectHandle tree = widgetAsset.Value().Get().Value()->Tree();
    widgetAsset = Result<Borrow<WidgetAsset>>::Failure(ErrorCode::NotFound);
    Array<uint8> bytes = saved.Value().TakeBytes();
    ObjectGraphStage stage(allocator, objects, objects.Types(), access);
    ConstructionContext transaction(objects, access);
    auto outer = transaction.DescribeOuter(tree);
    if (!outer) {
        return ObjectHandle{};
    }

    ObjectGraphInput input{};
    input.bytes = bytes.View();
    input.hasBase = true;
    input.base = outer.Value();
    auto loaded = stage.Validate(input);
    if (loaded) {
        loaded = stage.CreateObjects(transaction, tree);
    }

    if (loaded) {
        loaded = stage.ApplyFields(transaction);
    }

    if (loaded) {
        loaded = stage.CheckRequired(transaction);
    }

    if (!loaded) {
        return ObjectHandle{};
    }

    const ObjectHandle copy = stage.Nodes()[0];
    auto committed = transaction.Commit();
    auto pinned = committed ? objects.TryPin<Widget>(access, copy)
                            : Result<RootRef<Widget>>::Failure(committed.Error());
    return pinned && keep.TryPushBack(Move(pinned.Value())) ? copy : ObjectHandle{};
}

Result<WidgetTemplate> DerivedCompile(ObjectRegistry& objects, ObjectHandle asset,
                                      Allocator& allocator,
                                      WidgetCompileDiagnostic* diagnostic = nullptr) noexcept {
    auto widgetAsset = objects.Resolve<WidgetAsset>(objects.OwnerAccess(), asset);
    return widgetAsset
               ? widgetAsset.Value().Get().Value()->Compile(objects, allocator, nullptr, diagnostic)
               : Result<WidgetTemplate>::Failure(widgetAsset.Error());
}

// 실패 원인 코드다(51.9절 — 성공이면 None).
WidgetCompileDiagnosticCode DerivedCode(ObjectRegistry& objects, ObjectHandle asset,
                                        Allocator& allocator, StringView* slot = nullptr) noexcept {
    static thread_local char slotText[64];
    WidgetCompileDiagnostic diagnostic(allocator);
    auto built = DerivedCompile(objects, asset, allocator, &diagnostic);
    if (built) {
        return WidgetCompileDiagnosticCode::None;
    }

    if (slot != nullptr) {
        const usize bytes =
            diagnostic.slot.ByteCount() < sizeof(slotText) ? diagnostic.slot.ByteCount() : 0;
        for (usize index = 0; index < bytes; ++index) {
            slotText[index] = diagnostic.slot.View().Data()[index];
        }

        *slot = StringView(slotText, bytes);
    }

    return diagnostic.code;
}

// 인스턴스 트리에서 slot의 내용 이름이다(없으면 빈 문자열 — game 범위 안에서 부른다).
bool DerivedSlotHolds(ObjectRegistry& game, ObjectHandle screen, StringView slot,
                      StringView content) noexcept {
    const auto access = game.OwnerAccess();
    auto user = game.Resolve<UserWidget>(access, screen);
    auto tree = user ? game.Resolve<WidgetTree>(access, user.Value().Get().Value()->Tree())
                     : Result<Borrow<WidgetTree>>::Failure(user.Error());
    auto slotHandle = tree ? tree.Value().Get().Value()->FindWidget(game, slot)
                           : Result<ObjectHandle>::Failure(tree.Error());
    auto named = slotHandle ? game.Resolve<NamedSlotWidget>(access, slotHandle.Value())
                            : Result<Borrow<NamedSlotWidget>>::Failure(slotHandle.Error());
    auto held = named ? named.Value().Get().Value()->GetContent(game)
                      : Result<ObjectHandle>::Failure(named.Error());
    if (!held || held.Value().IsNull()) {
        return false;
    }

    String name(game.ObjectAllocator());
    return game.GetName(access, held.Value(), name).IsOk() && name.View() == content;
}

} // namespace

// 파생 인스턴스는 부모 트리와 자기 slot 내용을 갖는다. 부모를 고친 뒤 다시 Compile하면 반영된다.
TEST(UiWidget_DerivedAssetUsesTheParentTreeAndFillsItsSlot) {
    SystemAllocator allocator;
    DerivedBench bench(allocator);
    REQUIRE(RegisterWidgetTypes(bench.modules));
    Array<RootRef<WidgetAsset>> keep(allocator);
    WidgetTemplate compiled(allocator);
    ObjectHandle parent;
    ObjectHandle child;
    ObjectHandle frame;
    {
        ObjectAccessScope scope(bench.objects.OwnerAccess());
        parent = DerivedMakeParent(bench, keep, frame);
        REQUIRE(!parent.IsNull());
        child = DerivedMakeAsset(bench.objects, keep);
        REQUIRE(!DerivedFill(bench.objects, child, parent, "body",
                             GeneratedType<CheckBoxWidget>::Id(), "Accept")
                     .IsNull());
        auto built = DerivedCompile(bench.objects, child, allocator);
        REQUIRE(built);
        compiled = Move(built.Value());
    }

    {
        ObjectAccessScope scope(bench.game.OwnerAccess());
        auto screen = compiled.Instantiate(bench.game);
        REQUIRE(screen);
        CHECK(DerivedSlotHolds(bench.game, screen.Value().Handle(), "Body", "Accept"));
    }

    // 부모에 Widget을 더하면(Frame 내용을 바꿈 — slot을 새 Border 안으로) 다시 Compile한 결과에
    // 보인다.
    {
        ObjectAccessScope scope(bench.objects.OwnerAccess());
        const ObjectHandle inner =
            DerivedConstruct(bench.objects, parent, GeneratedType<BorderWidget>::Id(), "Inner");
        auto frameWidget =
            bench.objects.ResolveForWrite<ContentWidget>(bench.objects.OwnerAccess(), frame);
        REQUIRE(frameWidget);
        auto body = frameWidget.Value().Get().Value()->GetContent(bench.objects);
        REQUIRE(body);
        REQUIRE(frameWidget.Value().Get().Value()->SetContent(bench.objects, inner));
        frameWidget = Result<Borrow<ContentWidget>>::Failure(ErrorCode::NotFound);
        REQUIRE(DerivedSetContent(bench.objects, inner, body.Value()));
        auto built = DerivedCompile(bench.objects, child, allocator);
        REQUIRE(built);
        compiled = Move(built.Value());
    }

    {
        ObjectAccessScope scope(bench.game.OwnerAccess());
        auto screen = compiled.Instantiate(bench.game);
        REQUIRE(screen);
        CHECK(DerivedSlotHolds(bench.game, screen.Value().Handle(), "Body", "Accept"));
        auto user =
            bench.game.Resolve<UserWidget>(bench.game.OwnerAccess(), screen.Value().Handle());
        REQUIRE(user);
        auto tree = bench.game.Resolve<WidgetTree>(bench.game.OwnerAccess(),
                                                   user.Value().Get().Value()->Tree());
        REQUIRE(tree);
        CHECK(tree.Value().Get().Value()->FindWidget(bench.game, "Inner"));
    }
}

// 세 단계 사슬: 조부모 트리, 부모가 Body를 채우고(그 안에 slot Detail), 자기가 Detail을 채운다.
TEST(UiWidget_DerivedAssetChainFillsNestedSlots) {
    SystemAllocator allocator;
    DerivedBench bench(allocator);
    REQUIRE(RegisterWidgetTypes(bench.modules));
    Array<RootRef<WidgetAsset>> keep(allocator);
    WidgetTemplate compiled(allocator);
    {
        ObjectRegistry& objects = bench.objects;
        ObjectAccessScope scope(objects.OwnerAccess());
        ObjectHandle frame;
        const ObjectHandle grandparent = DerivedMakeParent(bench, keep, frame);
        REQUIRE(!grandparent.IsNull());
        const ObjectHandle parent = DerivedMakeAsset(objects, keep);
        const ObjectHandle panel = DerivedFill(objects, parent, grandparent, "Body",
                                               GeneratedType<BorderWidget>::Id(), "Panel");
        REQUIRE(!panel.IsNull());
        const ObjectHandle detail =
            DerivedConstruct(objects, parent, GeneratedType<NamedSlotWidget>::Id(), "Detail");
        REQUIRE(DerivedSetContent(objects, panel, detail));
        const ObjectHandle self = DerivedMakeAsset(objects, keep);
        REQUIRE(!DerivedFill(objects, self, parent, "Detail", GeneratedType<CheckBoxWidget>::Id(),
                             "Toggle")
                     .IsNull());
        auto built = DerivedCompile(objects, self, allocator);
        REQUIRE(built);
        compiled = Move(built.Value());
    }

    ObjectAccessScope scope(bench.game.OwnerAccess());
    auto screen = compiled.Instantiate(bench.game);
    REQUIRE(screen);
    CHECK(DerivedSlotHolds(bench.game, screen.Value().Handle(), "Body", "Panel"));
    CHECK(DerivedSlotHolds(bench.game, screen.Value().Handle(), "Detail", "Toggle"));
}

// 거절: 없는 slot NotFound, 원래 내용 있는 slot·두 번 채움·이름·안정 ID 충돌 AlreadyExists, 순환
// 부모·주인 위 트리 InvalidArgument.
TEST(UiWidget_DerivedAssetRejectsBrokenChains) {
    SystemAllocator allocator;
    DerivedBench bench(allocator);
    REQUIRE(RegisterWidgetTypes(bench.modules));
    Array<RootRef<WidgetAsset>> keep(allocator);
    ObjectRegistry& objects = bench.objects;
    ObjectAccessScope scope(objects.OwnerAccess());
    ObjectHandle frame;
    const ObjectHandle parent = DerivedMakeParent(bench, keep, frame);
    REQUIRE(!parent.IsNull());

    // 없는 slot.
    {
        const ObjectHandle child = DerivedMakeAsset(objects, keep);
        REQUIRE(!DerivedFill(objects, child, parent, "Missing", GeneratedType<CheckBoxWidget>::Id(),
                             "A")
                     .IsNull());
        auto built = DerivedCompile(objects, child, allocator);
        REQUIRE(!built);
        CHECK(built.Error() == ErrorCode::NotFound);
        StringView slot;
        CHECK(DerivedCode(objects, child, allocator, &slot) ==
              WidgetCompileDiagnosticCode::NamedSlotMissing);
        CHECK(slot == "Missing");
    }

    // 이름 충돌(부모의 Frame과 같은 이름 — 대소문자 무시).
    {
        const ObjectHandle child = DerivedMakeAsset(objects, keep);
        REQUIRE(!DerivedFill(objects, child, parent, "Body", GeneratedType<CheckBoxWidget>::Id(),
                             "frame")
                     .IsNull());
        auto built = DerivedCompile(objects, child, allocator);
        REQUIRE(!built);
        CHECK(built.Error() == ErrorCode::AlreadyExists);
        CHECK(DerivedCode(objects, child, allocator) ==
              WidgetCompileDiagnosticCode::DuplicateWidgetName);
    }

    // 안정 ID 충돌: 부모의 Frame을 복사해(안정 ID 그대로) 자식 slot 내용으로 쓴다.
    {
        Array<RootRef<Widget>> copies(allocator);
        const ObjectHandle child = DerivedMakeAsset(objects, keep);
        const ObjectHandle copy = DerivedCopy(objects, frame, child, allocator, copies);
        REQUIRE(!copy.IsNull());
        auto asset = objects.ResolveForWrite<WidgetAsset>(objects.OwnerAccess(), child);
        REQUIRE(asset);
        REQUIRE(asset.Value().Get().Value()->SetParentAsset(objects, parent));
        asset = Result<Borrow<WidgetAsset>>::Failure(ErrorCode::NotFound);
        REQUIRE(DerivedEditTree(objects, child, [&](WidgetTree& tree) noexcept {
            return tree.SetNamedSlotContent(objects, "Body", copy).IsOk();
        }));
        auto built = DerivedCompile(objects, child, allocator);
        REQUIRE(!built);
        CHECK(built.Error() == ErrorCode::AlreadyExists);
        CHECK(DerivedCode(objects, child, allocator) ==
              WidgetCompileDiagnosticCode::DuplicateStableId);
    }

    // 두 번 채움: 부모가 Body를 채운 뒤 자식이 또 채운다.
    {
        const ObjectHandle middle = DerivedMakeAsset(objects, keep);
        REQUIRE(!DerivedFill(objects, middle, parent, "Body", GeneratedType<CheckBoxWidget>::Id(),
                             "First")
                     .IsNull());
        const ObjectHandle child = DerivedMakeAsset(objects, keep);
        REQUIRE(!DerivedFill(objects, child, middle, "Body", GeneratedType<CheckBoxWidget>::Id(),
                             "Second")
                     .IsNull());
        auto built = DerivedCompile(objects, child, allocator);
        REQUIRE(!built);
        CHECK(built.Error() == ErrorCode::AlreadyExists);
        CHECK(DerivedCode(objects, child, allocator) ==
              WidgetCompileDiagnosticCode::NamedSlotConflict);
    }

    // 순환 부모(자기 → 다른 에셋 → 자기).
    {
        const ObjectHandle first = DerivedMakeAsset(objects, keep);
        const ObjectHandle second = DerivedMakeAsset(objects, keep);
        auto a = objects.ResolveForWrite<WidgetAsset>(objects.OwnerAccess(), first);
        REQUIRE(a);
        CHECK(a.Value().Get().Value()->SetParentAsset(objects, first).Error() ==
              ErrorCode::InvalidArgument);
        REQUIRE(a.Value().Get().Value()->SetParentAsset(objects, second));
        a = Result<Borrow<WidgetAsset>>::Failure(ErrorCode::NotFound);
        auto b = objects.ResolveForWrite<WidgetAsset>(objects.OwnerAccess(), second);
        REQUIRE(b);
        REQUIRE(b.Value().Get().Value()->SetParentAsset(objects, first));
        b = Result<Borrow<WidgetAsset>>::Failure(ErrorCode::NotFound);
        auto built = DerivedCompile(objects, first, allocator);
        REQUIRE(!built);
        CHECK(built.Error() == ErrorCode::InvalidArgument);
        CHECK(DerivedCode(objects, first, allocator) ==
              WidgetCompileDiagnosticCode::ParentChainInvalid);
    }

    // 주인 위 트리: 자식도 root를 가지면 부모 트리를 쓰지 않는다 — 조용히 버리지 않고 거절한다.
    {
        const ObjectHandle child = DerivedMakeAsset(objects, keep);
        const ObjectHandle root =
            DerivedConstruct(objects, child, GeneratedType<CheckBoxWidget>::Id(), "Own");
        REQUIRE(DerivedEditTree(objects, child, [&](WidgetTree& tree) noexcept {
            return tree.SetRoot(objects, root).IsOk();
        }));
        auto asset = objects.ResolveForWrite<WidgetAsset>(objects.OwnerAccess(), child);
        REQUIRE(asset);
        REQUIRE(asset.Value().Get().Value()->SetParentAsset(objects, parent));
        asset = Result<Borrow<WidgetAsset>>::Failure(ErrorCode::NotFound);
        auto built = DerivedCompile(objects, child, allocator);
        REQUIRE(!built);
        CHECK(built.Error() == ErrorCode::InvalidArgument);
    }
}

// 원래 트리에서 이미 내용이 있는 slot은 채울 수 없다(UE NamedSlotAlreadyFilledInOriginalTree).
TEST(UiWidget_DerivedAssetRejectsAFilledOriginalSlot) {
    SystemAllocator allocator;
    DerivedBench bench(allocator);
    REQUIRE(RegisterWidgetTypes(bench.modules));
    Array<RootRef<WidgetAsset>> keep(allocator);
    ObjectRegistry& objects = bench.objects;
    ObjectAccessScope scope(objects.OwnerAccess());
    ObjectHandle frame;
    const ObjectHandle parent = DerivedMakeParent(bench, keep, frame);
    REQUIRE(!parent.IsNull());
    // 부모 트리의 Body에 내용을 둔다.
    const ObjectHandle inline_ =
        DerivedConstruct(objects, parent, GeneratedType<CheckBoxWidget>::Id(), "Inline");
    auto frameWidget = objects.Resolve<ContentWidget>(objects.OwnerAccess(), frame);
    REQUIRE(frameWidget);
    auto body = frameWidget.Value().Get().Value()->GetContent(objects);
    REQUIRE(body);
    frameWidget = Result<Borrow<ContentWidget>>::Failure(ErrorCode::NotFound);
    REQUIRE(DerivedSetContent(objects, body.Value(), inline_));
    const ObjectHandle child = DerivedMakeAsset(objects, keep);
    REQUIRE(
        !DerivedFill(objects, child, parent, "Body", GeneratedType<CheckBoxWidget>::Id(), "Late")
             .IsNull());
    auto built = DerivedCompile(objects, child, allocator);
    REQUIRE(!built);
    CHECK(built.Error() == ErrorCode::AlreadyExists);
}

// slot 내용 API: 빈 이름 InvalidArgument, 다른 트리 WrongContext, root·이미 다른 이름
// AlreadyExists, 같은 이름은 바꾸고 빈 handle은 지운다. 순회는 root 아래 다음에 slot 내용이다.
TEST(UiWidget_NamedSlotContentRules) {
    SystemAllocator allocator;
    DerivedBench bench(allocator);
    REQUIRE(RegisterWidgetTypes(bench.modules));
    Array<RootRef<WidgetAsset>> keep(allocator);
    ObjectRegistry& objects = bench.objects;
    ObjectAccessScope scope(objects.OwnerAccess());
    const ObjectHandle asset = DerivedMakeAsset(objects, keep);
    const ObjectHandle other = DerivedMakeAsset(objects, keep);
    const ObjectHandle root =
        DerivedConstruct(objects, asset, GeneratedType<CheckBoxWidget>::Id(), "Root");
    const ObjectHandle first =
        DerivedConstruct(objects, asset, GeneratedType<CheckBoxWidget>::Id(), "First");
    const ObjectHandle second =
        DerivedConstruct(objects, asset, GeneratedType<CheckBoxWidget>::Id(), "Second");
    const ObjectHandle foreign =
        DerivedConstruct(objects, other, GeneratedType<CheckBoxWidget>::Id(), "Foreign");
    REQUIRE(DerivedEditTree(objects, asset, [&](WidgetTree& tree) noexcept {
        CHECK(tree.SetRoot(objects, root));
        CHECK(tree.SetNamedSlotContent(objects, "", first).Error() == ErrorCode::InvalidArgument);
        CHECK(tree.SetNamedSlotContent(objects, "A", foreign).Error() == ErrorCode::WrongContext);
        CHECK(tree.SetNamedSlotContent(objects, "A", root).Error() == ErrorCode::AlreadyExists);
        CHECK(tree.SetNamedSlotContent(objects, "A", first));
        CHECK(tree.SetNamedSlotContent(objects, "B", first).Error() == ErrorCode::AlreadyExists);
        CHECK(tree.SetNamedSlotContent(objects, "B", second));
        CHECK(tree.NamedSlotContent("a") == first);
        auto all = tree.GetAllWidgets(objects);
        CHECK(all && all.Value().Size() == 3 && all.Value()[0] == root && all.Value()[1] == first &&
              all.Value()[2] == second);
        CHECK(tree.SetNamedSlotContent(objects, "A", second).Error() == ErrorCode::AlreadyExists);
        CHECK(tree.SetNamedSlotContent(objects, "A", {}));
        CHECK(tree.NamedSlotContent("A").IsNull());
        CHECK(tree.NamedSlotBindings().Size() == 1);
        return true;
    }));
}

// navigation 규칙(51.8절 UG4b 1항): 자식 slot 내용의 Explicit 규칙(대상 — 부모 트리 Widget의 안정
// ID)이 Compile·인스턴스 뒤 그대로 남고, Navigate가 공간상 이웃이 아니라 그 대상으로 간다(파생
// 사슬의 다른 에셋 Widget으로 풀린다).
TEST(UiWidget_DerivedAssetNavigationRulesResolveAcrossTheChain) {
    SystemAllocator allocator;
    DerivedBench bench(allocator);
    REQUIRE(RegisterWidgetTypes(bench.modules));
    Array<RootRef<WidgetAsset>> keep(allocator);
    WidgetTemplate compiled(allocator);
    Guid rightId{};
    {
        ObjectRegistry& objects = bench.objects;
        ObjectAccessScope scope(objects.OwnerAccess());
        const ObjectHandle parent = DerivedMakeAsset(objects, keep);
        const ObjectHandle row =
            DerivedConstruct(objects, parent, GeneratedType<HorizontalBoxWidget>::Id(), "Row");
        const ObjectHandle left =
            DerivedConstruct(objects, parent, GeneratedType<ButtonWidget>::Id(), "Left");
        const ObjectHandle body =
            DerivedConstruct(objects, parent, GeneratedType<NamedSlotWidget>::Id(), "Body");
        const ObjectHandle right =
            DerivedConstruct(objects, parent, GeneratedType<ButtonWidget>::Id(), "Right");
        {
            auto panel = objects.ResolveForWrite<PanelWidget>(objects.OwnerAccess(), row);
            REQUIRE(panel);
            REQUIRE(panel.Value().Get().Value()->AddChild(objects, left));
            REQUIRE(panel.Value().Get().Value()->AddChild(objects, body));
            REQUIRE(panel.Value().Get().Value()->AddChild(objects, right));
        }

        REQUIRE(DerivedEditTree(objects, parent, [&](WidgetTree& tree) noexcept {
            return tree.SetRoot(objects, row).IsOk();
        }));
        auto rightWidget = objects.Resolve<Widget>(objects.OwnerAccess(), right);
        REQUIRE(rightWidget);
        rightId = rightWidget.Value().Get().Value()->StableId();
        rightWidget = Result<Borrow<Widget>>::Failure(ErrorCode::NotFound);
        const ObjectHandle child = DerivedMakeAsset(objects, keep);
        const ObjectHandle accept = DerivedFill(objects, child, parent, "Body",
                                                GeneratedType<ButtonWidget>::Id(), "Accept");
        REQUIRE(!accept.IsNull());
        auto acceptWidget = objects.ResolveForWrite<Widget>(objects.OwnerAccess(), accept);
        REQUIRE(acceptWidget);
        REQUIRE(acceptWidget.Value().Get().Value()->SetNavigationRule(
            FocusDirection::Left, NavigationRule::Explicit, rightId));
        acceptWidget = Result<Borrow<Widget>>::Failure(ErrorCode::NotFound);
        auto built = DerivedCompile(objects, child, allocator);
        REQUIRE(built);
        compiled = Move(built.Value());
    }

    ObjectRegistry& game = bench.game;
    const auto access = game.OwnerAccess();
    ObjectAccessScope scope(access);
    auto screen = compiled.Instantiate(game);
    REQUIRE(screen);
    Application app(allocator);
    SharedPtr<Element> acceptElement;
    SharedPtr<Element> rightElement;
    {
        auto user = game.ResolveForWrite<UserWidget>(access, screen.Value().Handle());
        REQUIRE(user);
        auto element = user.Value().Get().Value()->TakeElement(game);
        REQUIRE(element);
        app.SetRoot(element.Value());
        auto tree = game.Resolve<WidgetTree>(access, user.Value().Get().Value()->Tree());
        REQUIRE(tree);
        auto acceptHandle = tree.Value().Get().Value()->FindWidget(game, "Accept");
        auto rightHandle = tree.Value().Get().Value()->FindWidget(game, "Right");
        REQUIRE(acceptHandle && rightHandle);
        auto acceptWidget = game.Resolve<Widget>(access, acceptHandle.Value());
        auto rightWidget = game.Resolve<Widget>(access, rightHandle.Value());
        REQUIRE(acceptWidget && rightWidget);
        const NavigationBoundary kept =
            acceptWidget.Value().Get().Value()->GetNavigationRule(FocusDirection::Left);
        CHECK(kept.rule == NavigationRule::Explicit);
        CHECK(kept.target == rightId);
        acceptElement = acceptWidget.Value().Get().Value()->CachedElement();
        rightElement = rightWidget.Value().Get().Value()->CachedElement();
    }

    REQUIRE(acceptElement && rightElement);
    REQUIRE(app.UpdatePaintCache(Geometry::Root({300, 40}, {}), 1));
    REQUIRE(app.SetFocus(0, acceptElement));
    auto moved = app.Navigate(0, FocusDirection::Left);
    REQUIRE(moved);
    CHECK(moved.Value());
    CHECK(app.GetFocus(0) == rightElement);
    acceptElement.Reset();
    rightElement.Reset();
    app.SetRoot(nullptr);
    auto user = game.ResolveForWrite<UserWidget>(access, screen.Value().Handle());
    REQUIRE(user);
    user.Value().Get().Value()->ReleaseElements();
    app.Shutdown();
}

// Explicit navigation 대상이 트리에 없으면 Compile이 거절한다(51.9절 RUI1009 — 대상 widget은 규칙을
// 가진 Widget). 대상을 트리 Widget으로 고치면 통과한다.
TEST(UiWidget_CompileRejectsAMissingNavigationTarget) {
    SystemAllocator allocator;
    DerivedBench bench(allocator);
    REQUIRE(RegisterWidgetTypes(bench.modules));
    Array<RootRef<WidgetAsset>> keep(allocator);
    ObjectRegistry& objects = bench.objects;
    ObjectAccessScope scope(objects.OwnerAccess());
    ObjectHandle frame;
    const ObjectHandle asset = DerivedMakeParent(bench, keep, frame);
    REQUIRE(!asset.IsNull());
    Guid frameId{};
    {
        auto widget = objects.ResolveForWrite<Widget>(objects.OwnerAccess(), frame);
        REQUIRE(widget);
        frameId = widget.Value().Get().Value()->StableId();
        REQUIRE(widget.Value().Get().Value()->SetNavigationRule(
            FocusDirection::Down, NavigationRule::Explicit, Guid{0x5255493130303900ull, 9}));
    }

    WidgetCompileDiagnostic diagnostic(allocator);
    auto built = DerivedCompile(objects, asset, allocator, &diagnostic);
    REQUIRE(!built);
    CHECK(built.Error() == ErrorCode::NotFound);
    CHECK(diagnostic.code == WidgetCompileDiagnosticCode::NavigationTargetMissing);
    CHECK(diagnostic.widget == frameId);
    {
        auto widget = objects.ResolveForWrite<Widget>(objects.OwnerAccess(), frame);
        REQUIRE(widget);
        REQUIRE(widget.Value().Get().Value()->SetNavigationRule(FocusDirection::Down,
                                                                NavigationRule::Explicit, frameId));
    }

    CHECK(DerivedCompile(objects, asset, allocator));
    CHECK(WidgetCompileDiagnosticName(WidgetCompileDiagnosticCode::NavigationTargetMissing) ==
          "NavigationTargetMissing");
}

} // namespace rocks::ui
