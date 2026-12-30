#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiScreens/InputIconSet.generated.h>
#include <UiScreens/InputIconSet.h>
#include <UiScreens/Screen.h>

namespace rocks::ui {

namespace {

// 아이콘 자료 시험 장면이다: 자료 하나와 그림 대신 쓸 객체 둘(어느 객체든 그림 칸에 이을 수 있다).
struct InputIconSetScene {
    SystemAllocator allocator;
    TypeRegistry types{allocator};
    ModuleRegistration modules{types, allocator};
    bool registered = RegisterScreenTypes(modules).IsOk();
    ObjectRegistry objects{allocator, types, {0x494953, 1}};
    ObjectAccessContext access = objects.OwnerAccess();
    RootRef<InputIconSet> set;
    RootRef<InputIconSet> imageA;
    RootRef<InputIconSet> imageB;

    bool Start() noexcept {
        if (!registered) {
            return false;
        }

        auto made = objects.NewObject<InputIconSet>(access, GeneratedType<InputIconSet>::Id());
        auto a = objects.NewObject<InputIconSet>(access, GeneratedType<InputIconSet>::Id());
        auto b = objects.NewObject<InputIconSet>(access, GeneratedType<InputIconSet>::Id());
        if (!made || !a || !b) {
            return false;
        }

        set = Move(made.Value());
        imageA = Move(a.Value());
        imageB = Move(b.Value());
        return true;
    }

    InputIconSet& Set() noexcept {
        return *objects.Resolve<InputIconSet>(access, set.Handle()).Value().Get().Value();
    }

    // key 이름 하나의 아이콘을 더한다(image가 null이면 그림 없음). 원소 추가·참조 쓰기는 owner
    // Borrow를 쥔 채 한다(StructRefArray 계약).
    bool AddKey(const char* key, ObjectHandle image) noexcept {
        auto borrow = objects.Resolve<InputIconSet>(access, set.Handle());
        if (!borrow) {
            return false;
        }

        InputIconSet& owner = *borrow.Value().Get().Value();
        auto index = objects.AddElement(access, set.Handle(), owner.keyIcons);
        if (!index) {
            return false;
        }

        InputKeyIcon& entry = owner.keyIcons[index.Value()];
        if (!entry.key.TryAssign(key)) {
            return false;
        }

        return image.IsNull() || objects
                                     .SetElementReference(access, set.Handle(), owner.keyIcons,
                                                          index.Value(), entry.icon.image, image)
                                     .IsOk();
    }

    bool AddKeySet(Span<const char* const> keys, ObjectHandle image) noexcept {
        auto borrow = objects.Resolve<InputIconSet>(access, set.Handle());
        if (!borrow) {
            return false;
        }

        InputIconSet& owner = *borrow.Value().Get().Value();
        auto index = objects.AddElement(access, set.Handle(), owner.keySetIcons);
        if (!index) {
            return false;
        }

        InputKeySetIcon& entry = owner.keySetIcons[index.Value()];
        for (const char* key : keys) {
            String name(allocator);
            if (!name.TryAssign(key) || !entry.keys.TryPushBack(Move(name))) {
                return false;
            }
        }

        return image.IsNull() || objects
                                     .SetElementReference(access, set.Handle(), owner.keySetIcons,
                                                          index.Value(), entry.icon.image, image)
                                     .IsOk();
    }
};

bool InputIconSetHasDiagnostic(const Array<InputIconDiagnostic>& found,
                               InputIconDiagnosticKind kind, bool keySet, uint32 index,
                               uint32 keyIndex) noexcept {
    for (const InputIconDiagnostic& diagnostic : found) {
        if (diagnostic.kind == kind && diagnostic.keySet == keySet && diagnostic.index == index &&
            diagnostic.keyIndex == keyIndex) {
            return true;
        }
    }

    return false;
}

} // namespace

// key 하나 조회(UE TryGetInputBrush 98–116행): key 표의 첫 항목이고, 이름은 UE key 이름이며, 없는
// key와 빈 key 목록은 null이다. 그림이 없는 항목은 건너뛰어 같은 key의 뒤 항목을 쓴다(UE는 저장 때
// 그런 항목을 지운다).
TEST(UiScreens_InputIconSetFindsSingleKeyIcons) {
    InputIconSetScene scene;
    ObjectAccessScope scope(scene.access);
    REQUIRE(scene.Start());
    REQUIRE(scene.AddKey("SpaceBar", scene.imageA.Handle()));
    REQUIRE(scene.AddKey("Gamepad_FaceButton_Bottom", scene.imageB.Handle()));
    REQUIRE(scene.AddKey("Enter", ObjectHandle{}));
    REQUIRE(scene.AddKey("Enter", scene.imageA.Handle()));
    InputIconSet& set = scene.Set();

    const input::InputKey space[] = {input::InputKey::FromKey(input::Key::Space)};
    const InputIconBrush* found = set.FindIcon(space);
    REQUIRE(found != nullptr);
    CHECK(found->image.Handle() == scene.imageA.Handle());
    CHECK(found->imageSize.x == 32.0f && found->tint.a == 1.0f);

    const input::InputKey south[] = {
        input::InputKey::FromGamepadButton(input::GamepadButton::South)};
    found = set.FindIcon(south);
    REQUIRE(found != nullptr);
    CHECK(found->image.Handle() == scene.imageB.Handle());

    const input::InputKey enter[] = {input::InputKey::FromKey(input::Key::Enter)};
    found = set.FindIcon(enter);
    REQUIRE(found != nullptr);
    CHECK(found->image.Handle() == scene.imageA.Handle());
    const input::InputKey missing[] = {input::InputKey::FromKey(input::Key::F1)};
    CHECK(set.FindIcon(missing) == nullptr);
    CHECK(set.FindIcon(Span<const input::InputKey>{}) == nullptr);
}

// key 묶음 조회(UE 46–80행): 원소 둘 이상·개수 같음·keys를 모두 담은 첫 항목이다. 순서는 보지 않고,
// 원소가 하나뿐인 묶음은 쓰이지 않으며, key 둘 이상이면 key 표를 보지 않는다.
TEST(UiScreens_InputIconSetFindsKeySetIcons) {
    InputIconSetScene scene;
    ObjectAccessScope scope(scene.access);
    REQUIRE(scene.Start());
    const char* const single[] = {"W"};
    const char* const arrows[] = {"Up", "Down", "Left", "Right"};
    const char* const wasd[] = {"W", "A", "S", "D"};
    REQUIRE(scene.AddKey("W", scene.imageA.Handle()));
    REQUIRE(scene.AddKeySet(single, scene.imageA.Handle()));
    REQUIRE(scene.AddKeySet(arrows, scene.imageA.Handle()));
    REQUIRE(scene.AddKeySet(wasd, scene.imageB.Handle()));
    InputIconSet& set = scene.Set();

    const input::InputKey wasdOrder[] = {
        input::InputKey::FromKey(input::Key::D), input::InputKey::FromKey(input::Key::S),
        input::InputKey::FromKey(input::Key::A), input::InputKey::FromKey(input::Key::W)};
    const InputIconBrush* found = set.FindIcon(wasdOrder);
    REQUIRE(found != nullptr);
    CHECK(found->image.Handle() == scene.imageB.Handle());

    const input::InputKey three[] = {input::InputKey::FromKey(input::Key::W),
                                     input::InputKey::FromKey(input::Key::A),
                                     input::InputKey::FromKey(input::Key::S)};
    CHECK(set.FindIcon(three) == nullptr);

    const input::InputKey mixed[] = {
        input::InputKey::FromKey(input::Key::Up), input::InputKey::FromKey(input::Key::Down),
        input::InputKey::FromKey(input::Key::Left), input::InputKey::FromKey(input::Key::W)};
    CHECK(set.FindIcon(mixed) == nullptr);
}

// 자료 진단: 그림 없음·모르는 key 이름·그림 있는 앞 항목과 같은 key·원소 하나 묶음·묶음 안 중복
// key·같은 key 묶음(순서·대소문자 무관)·패드 아닌 자료의 패드 이름을 모두 알린다. 문제없는 자료는
// 아무것도 더하지 않는다.
TEST(UiScreens_InputIconSetDiagnosesEntries) {
    InputIconSetScene scene;
    ObjectAccessScope scope(scene.access);
    REQUIRE(scene.Start());
    Array<InputIconDiagnostic> found(scene.allocator);
    REQUIRE(scene.AddKey("SpaceBar", scene.imageA.Handle()));
    REQUIRE(scene.Set().Diagnose(found));
    CHECK(found.IsEmpty());

    REQUIRE(scene.AddKey("Enter", ObjectHandle{}));
    REQUIRE(scene.AddKey("NotAKey", scene.imageA.Handle()));
    REQUIRE(scene.AddKey("SpaceBar", scene.imageB.Handle()));
    const char* const single[] = {"W"};
    const char* const repeated[] = {"A", "A", "Bogus"};
    REQUIRE(scene.AddKeySet(single, ObjectHandle{}));
    REQUIRE(scene.AddKeySet(repeated, scene.imageA.Handle()));
    // 그림 없는 앞 Enter는 쓰이지 않으므로 그림 있는 뒤 Enter는 중복이 아니다.
    REQUIRE(scene.AddKey("Enter", scene.imageA.Handle()));
    const char* const upDown[] = {"Up", "Down"};
    const char* const downUp[] = {"down", "up"};
    REQUIRE(scene.AddKeySet(upDown, scene.imageA.Handle()));
    REQUIRE(scene.AddKeySet(downUp, scene.imageB.Handle()));
    InputIconSet& set = scene.Set();
    REQUIRE(set.gamepadName.TryAssign("XSX"));
    REQUIRE(set.Diagnose(found));

    using Kind = InputIconDiagnosticKind;
    CHECK(found.Size() == 9);
    CHECK(!InputIconSetHasDiagnostic(found, Kind::DuplicateKey, false, 4, 0));
    CHECK(InputIconSetHasDiagnostic(found, Kind::DuplicateKeySet, true, 3, 0));
    CHECK(!InputIconSetHasDiagnostic(found, Kind::DuplicateKeySet, true, 2, 0));
    CHECK(InputIconSetHasDiagnostic(found, Kind::GamepadNameOnNonGamepad, false, 0, 0));
    CHECK(InputIconSetHasDiagnostic(found, Kind::MissingImage, false, 1, 0));
    CHECK(InputIconSetHasDiagnostic(found, Kind::UnknownKey, false, 2, 0));
    CHECK(InputIconSetHasDiagnostic(found, Kind::DuplicateKey, false, 3, 0));
    CHECK(InputIconSetHasDiagnostic(found, Kind::MissingImage, true, 0, 0));
    CHECK(InputIconSetHasDiagnostic(found, Kind::ShortKeySet, true, 0, 0));
    CHECK(InputIconSetHasDiagnostic(found, Kind::DuplicateKey, true, 1, 1));
    CHECK(InputIconSetHasDiagnostic(found, Kind::UnknownKey, true, 1, 2));

    set.device = ScreenInputDevice::Gamepad;
    found.Clear();
    REQUIRE(set.Diagnose(found));
    CHECK(!InputIconSetHasDiagnostic(found, Kind::GamepadNameOnNonGamepad, false, 0, 0));
}

} // namespace rocks::ui
