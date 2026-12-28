#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <ReflectionTestFixtures/EditorButtonFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionFixture.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Object/EditorButtons.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <stdio.h>

// C++ 버튼 함수(ROCKS_FUNCTION(EditorButton) — Docs/Design/ScriptRuntime/55-EI13.ko.md 55.4절)
// 시험이다: 생성 코드가 싣는 정보, 등록의 복사와 거부, 사슬의 버튼 모으기와 순서, 호출과 실패.
// Sparks 버튼은 ScriptRuntime 시험(ScriptEditorButtonTests)이 본다.
using namespace rocks;
using reflection_fixture::AbstractBase;
using reflection_fixture::EditorButtonChild;
using reflection_fixture::EditorButtonTarget;
using reflection_fixture::PropertyNode;
namespace editor_button_tests_file {

namespace {

StringView View(Span<const char> text) noexcept {
    return StringView(text.Data(), text.Size());
}

Span<const char> Text(StringView text) noexcept {
    return Span<const char>(text.Data(), text.ByteCount());
}

// EditorButtonTarget이 선언한 함수의 ID다(없으면 빈 ID).
Guid FunctionId(StringView name) noexcept {
    for (const FunctionSchema& function : GeneratedType<EditorButtonTarget>::Schema().functions) {
        if (View(function.name) == name) {
            return function.id;
        }
    }

    return Guid{};
}

const EditorButtonMeta* FindButton(const TypeSchema& schema, StringView name) noexcept {
    for (const EditorButtonMeta& button : schema.editor->buttons) {
        if (View(button.name) == name) {
            return &button;
        }
    }

    return nullptr;
}

EditorButtonMeta Button(StringView function) noexcept {
    EditorButtonMeta button;
    button.function = FunctionId(function);
    button.name = Text(function);
    return button;
}

// EditorButtonTarget의 버튼 목록을 buttons로 바꿔 등록한 결과다.
ErrorCode RegisterWith(Span<const EditorButtonMeta> buttons) noexcept {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    TypeSchema schema = GeneratedType<EditorButtonTarget>::Schema();
    TypeEditorMeta meta;
    meta.buttons = buttons;
    schema.editor = &meta;
    auto registered = types.Register(schema, GeneratedType<EditorButtonTarget>::Ops());
    return registered ? ErrorCode::None : registered.Error();
}

bool NamesAre(Span<const EditorButton> buttons, StringView expected) noexcept {
    SystemAllocator allocator;
    StringBuilder<256> names(allocator);
    for (const EditorButton& button : buttons) {
        names.Append(names.View().IsEmpty() ? StringView() : StringView(","))
            .Append(View(button.meta->name));
    }

    if (names.View() != expected) {
        printf("  buttons: %.*s\n", static_cast<int>(names.View().ByteCount()),
               names.View().Data());
    }

    return names.View() == expected;
}

int32 Presses(ObjectRegistry& registry, ObjectHandle handle) noexcept {
    auto borrow = registry.Resolve<EditorButtonTarget>(registry.OwnerAccess(), handle);
    if (!borrow) {
        return -1;
    }

    auto target = borrow.Value().Get();
    return target ? target.Value()->presses : -1;
}

} // namespace

// 생성 코드가 선언한 버튼만 선언 순서로 싣고, 쓰지 않은 글은 비운다. 등록은 글까지 복사한다.
TEST(EditorButton_GeneratedAndCopied) {
    const TypeSchema& schema = GeneratedType<EditorButtonTarget>::Schema();
    REQUIRE(schema.editor != nullptr);
#if ROCKS_WITH_EDITOR
    REQUIRE(schema.editor->buttons.Size() == 4);
    CHECK(View(schema.editor->buttons[3].name) == "Inspect");
#else
    REQUIRE(schema.editor->buttons.Size() == 3);
#endif
    CHECK(View(schema.editor->buttons[0].name) == "Rebuild");
    CHECK(View(schema.editor->buttons[1].name) == "Validate");
    CHECK(View(schema.editor->buttons[2].name) == "Clear");
    const EditorButtonMeta& rebuild = schema.editor->buttons[0];
    CHECK(rebuild.function == FunctionId("Rebuild"));
    CHECK(View(rebuild.displayName) == "Rebuild Preview");
    CHECK(View(rebuild.category) == "Preview|Build");
    CHECK(View(rebuild.help) == "Rebuilds the preview.");
    CHECK(rebuild.priority == 2);
    CHECK(schema.editor->buttons[1].priority == -1);
    const EditorButtonMeta& clear = schema.editor->buttons[2];
    CHECK(clear.displayName.Size() == 0 && clear.category.Size() == 0 && clear.help.Size() == 0);
    CHECK(clear.priority == 0);

    SystemAllocator allocator;
    TypeRegistry types(allocator);
    char name[] = "Clear";
    char label[] = "Clear All";
    char category[] = "Tools";
    char help[] = "Clears.";
    EditorButtonMeta button = Button("Clear");
    button.name = {name, 5};
    button.displayName = {label, 9};
    button.category = {category, 5};
    button.help = {help, 7};
    button.priority = 9;
    TypeEditorMeta meta;
    meta.buttons = {&button, 1};
    TypeSchema changed = schema;
    changed.editor = &meta;
    REQUIRE(types.Register(changed, GeneratedType<EditorButtonTarget>::Ops()));
    name[0] = label[0] = category[0] = help[0] = 'X';
    button.priority = 0;
    {
        auto lease = types.Acquire(schema.id);
        REQUIRE(lease);
        const EditorButtonMeta* copied = FindButton(lease.Value().Schema(), "Clear");
        REQUIRE(copied != nullptr);
        CHECK(lease.Value().Schema().editor->buttons.Size() == 1);
        CHECK(copied->function == FunctionId("Clear"));
        CHECK(View(copied->displayName) == "Clear All");
        CHECK(View(copied->category) == "Tools");
        CHECK(View(copied->help) == "Clears.");
        CHECK(copied->priority == 9);
    }

    CHECK(types.Shutdown());
}

// 등록 거부: 빈·겹친 ID와 이름, 잘못된 글, 이 클래스에 없는 함수, 매개변수·값 반환·static 함수,
// 개수 상한, struct의 버튼.
TEST(EditorButton_RegistrationRejects) {
    const EditorButtonMeta good[] = {Button("Clear"), Button("Plain")};
    CHECK(RegisterWith(good) == ErrorCode::None);

    struct Case {
        const char* name;
        void (*apply)(EditorButtonMeta&) noexcept;
    };
    const Case rejected[] = {
        {"empty function", [](EditorButtonMeta& b) noexcept { b.function = Guid{}; }},
        {"unknown function", [](EditorButtonMeta& b) noexcept { b.function = Guid{1, 2}; }},
        {"repeated function",
         [](EditorButtonMeta& b) noexcept { b.function = FunctionId("Clear"); }},
        {"parameter", [](EditorButtonMeta& b) noexcept { b.function = FunctionId("Take"); }},
        {"result", [](EditorButtonMeta& b) noexcept { b.function = FunctionId("Total"); }},
        {"static", [](EditorButtonMeta& b) noexcept { b.function = FunctionId("Nothing"); }},
        {"empty name", [](EditorButtonMeta& b) noexcept { b.name = {}; }},
        {"repeated name", [](EditorButtonMeta& b) noexcept { b.name = Text("Clear"); }},
        {"name control", [](EditorButtonMeta& b) noexcept { b.name = Text("a\nb"); }},
        {"display control", [](EditorButtonMeta& b) noexcept { b.displayName = Text("a\nb"); }},
        {"category segment", [](EditorButtonMeta& b) noexcept { b.category = Text("A||B"); }},
        {"help control", [](EditorButtonMeta& b) noexcept { b.help = Text("a\tb"); }},
    };
    for (const Case& test : rejected) {
        EditorButtonMeta buttons[] = {Button("Clear"), Button("Plain")};
        test.apply(buttons[1]);
        const ErrorCode error = RegisterWith(buttons);
        if (error != ErrorCode::InvalidArgument) {
            printf("  case: %s\n", test.name);
        }

        CHECK(error == ErrorCode::InvalidArgument);
    }

    SystemAllocator allocator;
    Array<EditorButtonMeta> many(allocator);
    REQUIRE(many.TryResize(MaxTypeEditorButtons + 1));
    CHECK(RegisterWith(many.View()) == ErrorCode::InvalidArgument);

    TypeRegistry types(allocator);
    TypeSchema entry{TypeId{0x4544425554544f4eull, 1}, 1, {}, {"ButtonStruct", 12}};
    TypeEditorMeta meta;
    meta.buttons = good;
    entry.editor = &meta;
    CHECK(types.RegisterStruct(entry, MakeRuntimeStructOps<int32>()).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(types.Shutdown());
}

// 사슬의 버튼을 범주, 순위, 이름 순으로 모은다. 버튼이 없는 타입은 빈 목록이고, 실패하면 남아 있던
// 목록도 비운다.
TEST(EditorButton_CollectsChainInOrder) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(GeneratedType<AbstractBase>::Register(types));
    REQUIRE(GeneratedType<PropertyNode>::Register(types));
    REQUIRE(GeneratedType<EditorButtonTarget>::Register(types));
    auto childType = GeneratedType<EditorButtonChild>::Register(types);
    REQUIRE(childType);
    {
        Array<EditorButton> buttons(allocator);
        REQUIRE(CollectEditorButtons(types, TypeIdOf<EditorButtonChild>(), buttons));
#if ROCKS_WITH_EDITOR
        CHECK(NamesAre(buttons.View(), "Clear,Inspect,Apply,Validate,Rebuild"));
#else
        CHECK(NamesAre(buttons.View(), "Clear,Apply,Validate,Rebuild"));
#endif
        for (const EditorButton& button : buttons) {
            CHECK(button.owner.Id() == (View(button.meta->name) == "Apply"
                                            ? TypeIdOf<EditorButtonChild>()
                                            : TypeIdOf<EditorButtonTarget>()));
        }

        // 목록이 선언한 타입을 붙잡는다.
        CHECK(types.Unregister(childType.Value()).Error() == ErrorCode::Busy);
        CHECK(CollectEditorButtons(types, TypeId{1, 2}, buttons).Error() == ErrorCode::NotFound);
        CHECK(buttons.IsEmpty());
        REQUIRE(CollectEditorButtons(types, TypeIdOf<PropertyNode>(), buttons));
        CHECK(buttons.IsEmpty());
    }

    CHECK(types.Unregister(childType.Value()));
    CHECK(types.Shutdown());
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 버튼 호출은 C++ 가상 호출이라 재정의가 돌고, `Result<void>` 실패는 끝난 호출의 오류다. 버튼이
// 아닌 함수, 다른 클래스의 버튼, 죽은 객체는 부르지 못한 호출이다.
TEST(EditorButton_CallsNativeFunctions) {
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        REQUIRE(GeneratedType<EditorButtonTarget>::Register(types));
        REQUIRE(GeneratedType<EditorButtonChild>::Register(types));
        ObjectRegistry registry(allocator, types, {0x45424e31, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        auto base = registry.NewObject<EditorButtonTarget>(access, TypeIdOf<EditorButtonTarget>());
        auto child = registry.NewObject<EditorButtonChild>(access, TypeIdOf<EditorButtonChild>());
        REQUIRE(base && child);
        const ObjectHandle first = base.Value().Handle();
        const ObjectHandle second = child.Value().Handle();
        const Guid apply = GeneratedType<EditorButtonChild>::Schema().functions[0].id;

        EditorButtonOutcome pressed =
            CallEditorButton(registry, access, first, FunctionId("Validate"));
        CHECK(pressed.finished && pressed.error == ErrorCode::InvalidArgument);
        CHECK(!pressed.Succeeded());
        CHECK(CallEditorButton(registry, access, first, FunctionId("Rebuild")).Succeeded());
        CHECK(Presses(registry, first) == 1);
        CHECK(CallEditorButton(registry, access, first, FunctionId("Validate")).Succeeded());
        CHECK(CallEditorButton(registry, access, second, FunctionId("Rebuild")).Succeeded());
        CHECK(Presses(registry, second) == 10);
        CHECK(CallEditorButton(registry, access, second, apply).Succeeded());
        CHECK(Presses(registry, second) == 7);
#if ROCKS_WITH_EDITOR
        CHECK(CallEditorButton(registry, access, second, FunctionId("Inspect")).Succeeded());
        CHECK(Presses(registry, second) == 107);
#endif
        CHECK(!registry.InEditorScriptScope());

        const Guid missing[] = {apply, FunctionId("Plain"), Guid{1, 2}, Guid{}};
        for (const Guid& function : missing) {
            pressed = CallEditorButton(registry, access, first, function);
            CHECK(!pressed.finished && pressed.error == ErrorCode::NotFound);
        }

        CHECK(Presses(registry, first) == 1);
        pressed = CallEditorButton(registry, ObjectAccessContext{{0x9999, 1}}, first,
                                   FunctionId("Clear"));
        CHECK(!pressed.finished && pressed.error == ErrorCode::WrongContext);
        REQUIRE(registry.RequestDestroy(access, first));
        pressed = CallEditorButton(registry, access, first, FunctionId("Clear"));
        CHECK(!pressed.finished && pressed.error == ErrorCode::Destroyed);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace editor_button_tests_file
#endif
