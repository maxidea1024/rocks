#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <ReflectionTestFixtures/FunctionFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Base/InitializerList.h>
#include <Core/Containers/OrderedSet.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/Text.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectFieldEdit.h>
#include <Object/ObjectFieldShape.h>
#include <Object/ObjectFieldView.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/ValueLocation.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/Vm.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// 미리 풀어 둔 경로로 Sparks 필드를 읽는 시험이다(Docs/Design/StateTree 13.2절 —
// ResolveObjectValueLocation·ObjectFieldView). 필드 종류마다(수·문자열·Text·enum·수학·약한 참조·
// Sparks struct·배열·Map·Set) 값 자리와 읽은 값, Sparks struct 멤버와 원소, Optional의 거부, 필드
// 형식이 바뀐 것의 거부를 본다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::CallTarget;
namespace script_field_view_tests_file {

namespace {

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "CallTarget", "id": @{CallTarget}, "kind": "object", "scriptExtensible": true }
] })";

constexpr StringView Program = R"(enum Mood {
    Calm,
    Wild
}

struct Gem {
    var Shine: int32 = 3;
    var Small: int8 = -4;
    var Ratio: float = 0.5;
    var Name = "gem";
    var Feel: Mood = Mood.Wild;
    var Spot = vec3(4.0, 5.0, 6.0);
    var Marks: Array<int32> = [8, 9];
    var Moods: Array<Mood> = [Mood.Calm, Mood.Wild];
    var Title: Text = Loc("ScriptFieldView.Gem", "Gem title");
    var Buddy: CallTarget?;
}

class Box : CallTarget {
    var Count: int32 = 7;
    var Tiny: uint8 = 200;
    var Ready = true;
    var Caption = "box";
    var Title: Text = Loc("ScriptFieldView.Box", "Box title");
    var Feel: Mood = Mood.Wild;
    var Spot = vec3(1.0, 2.0, 3.0);
    var Stone = Gem(Shine: 11);
    var Numbers: Array<int32> = [10, 20];
    var Words: Array<string> = ["one", "two"];
    var Moods: Array<Mood> = [Mood.Wild, Mood.Calm];
    var Stones: Array<Gem> = [Gem(Shine: 1), Gem(Shine: 2)];
    var Named: Map<string, int32> = ["a": 4];
    var Kinds: Set<int32> = [5, 6];
    var Maybe: int32?;
    var MaybeFeel: Mood?;
    var MaybeStone: Gem?;
    var Buddy: CallTarget?;

    fn SCount(v: int32) {
        Count = v;
        Stone.Shine = v;
    }
}
)";

constexpr StringView TypeNames[] = {"Mood", "Gem", "Box"};
constexpr StringView CaseNames[] = {"Mood.Calm", "Mood.Wild"};
constexpr StringView FieldNames[] = {
    "Gem.Shine",   "Gem.Small",     "Gem.Ratio",      "Gem.Name",   "Gem.Feel",  "Gem.Spot",
    "Gem.Marks",   "Gem.Moods",     "Gem.Title",      "Gem.Buddy",  "Box.Count", "Box.Tiny",
    "Box.Ready",   "Box.Caption",   "Box.Title",      "Box.Feel",   "Box.Spot",  "Box.Stone",
    "Box.Numbers", "Box.Words",     "Box.Moods",      "Box.Stones", "Box.Named", "Box.Kinds",
    "Box.Maybe",   "Box.MaybeFeel", "Box.MaybeStone", "Box.Buddy"};

constexpr uint32 FirstTypeId = 0xb01;
constexpr TypeId MoodType{0, FirstTypeId};
constexpr TypeId GemType{0, FirstTypeId + 1};
constexpr TypeId BoxType{0, FirstTypeId + 2};
constexpr uint32 FirstCaseId = 0xb11;
constexpr int64 CalmValue = FirstCaseId;
constexpr int64 WildValue = FirstCaseId + 1;
constexpr uint32 FirstFieldId = 0xb21;

// 이름마다 번호를 하나씩 준 매니페스트 항목이다.
void AppendEntries(StringBuilderBase& out, StringView kind, Span<const StringView> names,
                   uint32 firstId, bool& first) noexcept {
    for (usize index = 0; index < names.Size(); ++index) {
        if (!first) {
            out.Append(",");
        }

        first = false;
        out.Append("\n{ \"kind\": \"").Append(kind).Append("\", \"name\": \"Game/Boxes.");
        out.Append(names[index]).Append("\", \"id\": ");
        AppendStableId(out, Guid{0, firstId + index});
        out.Append(", \"aliases\": [], \"retired\": false }");
    }
}

// Box 객체 하나와 그 Sparks 등록이다.
struct Scene {
    SystemAllocator allocator;
    ManualScriptLogs logs;
    LogInstallScope installed{logs.logs};
    TypeRegistry types{allocator};
    ModuleRegistration registration{types, allocator};
    ObjectRegistry registry{allocator, types, {0x5346, 61}};
    ObjectAccessContext access = registry.OwnerAccess();
    Compiled compiled{allocator};
    ScriptRuntime runtime{allocator, registry, access};
    const sparks::BytecodeModule* module = nullptr;
    const sparks::VmLinkedModule* linked = nullptr;
    RootRef<CallTarget> root;

    bool Start() noexcept {
        if (!generated::ReflectionTestFixtures::RegisterModuleTypes(registration)) {
            return false;
        }

        StringBuilder<512> schema(allocator);
        StringBuilder<8192> manifest(allocator);
        manifest.Append("{ \"schema\": 1, \"entries\": [");
        bool first = true;
        AppendEntries(manifest, "type", TypeNames, FirstTypeId, first);
        AppendEntries(manifest, "enumCase", CaseNames, FirstCaseId, first);
        AppendEntries(manifest, "field", FieldNames, FirstFieldId, first);
        manifest.Append("\n] }");
        if (!ExpandSchema(types, {}, SchemaText, schema) || manifest.HasFailed()) {
            return false;
        }

        module = compiled.Build(schema.View(), Program, "Boxes.spark", manifest.View());
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        StringBuilder<256> reason(allocator);
        auto added = runtime.AddModule(*module, reason);
        if (!added) {
            return FailWith("link", reason.View());
        }

        linked = added.Value();
        if (!runtime.RegisterClasses(*linked, reason)) {
            return FailWith("register", reason.View());
        }

        auto made = registry.NewObject<CallTarget>(access, BoxType, {}, {});
        if (!made) {
            return false;
        }

        root = Move(made.Value());
        return true;
    }

    bool Stop() noexcept {
        root.Reset();
        return registry.Shutdown(access) && runtime.UnregisterClasses() &&
               registration.Unregister();
    }

    // Box의 text 경로를 푼다.
    Result<void> Resolve(StringView text, ValueLocation& out,
                         PropertyPathFailure* failure = nullptr) noexcept {
        auto type = types.Acquire(BoxType);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        PropertyPathBuffer path;
        if (auto parsed = ParsePropertyPath(type.Value(), text, path); !parsed) {
            return parsed;
        }

        return ResolveObjectValueLocation(registry, access, type.Value(), path.View(), {}, out,
                                          failure);
    }

    // Box의 필드 id다.
    Guid FieldId(StringView name) noexcept {
        auto type = types.Acquire(BoxType);
        if (type) {
            for (const FieldSchema& field : type.Value().Schema().fields) {
                if (StringView(field.name.Data(), field.name.Size()) == name) {
                    return field.id;
                }
            }
        }

        return Guid{};
    }

    // 경로를 풀고 그 필드를 연 뒤 끝 값의 주소를 준다. 끝 값이 칸이면 칸의 주소다.
    void* Read(ObjectFieldView& view, StringView text, ValueLocation& location) noexcept {
        if (!Resolve(text, location)) {
            return nullptr;
        }

        usize end = 0;
        while (end < text.ByteCount() && text.Data()[end] != '.' && text.Data()[end] != '[') {
            ++end;
        }

        if (!view.Open(registry, access, root.Handle(), BoxType,
                       FieldId(StringView(text.Data(), end)))) {
            return nullptr;
        }

        return ResolveValueSteps(location.Steps(), const_cast<void*>(view.Value()));
    }

    // text 경로의 약한 참조가 객체 자신을 가리키게 한다.
    bool PointAtSelf(StringView text) noexcept {
        auto type = types.Acquire(BoxType);
        PropertyPathBuffer path;
        if (!type || !ParsePropertyPath(type.Value(), text, path)) {
            return false;
        }

        FieldValue value(allocator);
        value.kind = ValueKind::WeakObjectReference;
        value.reference = root.Handle();
        return PathWrite(registry, access, root.Handle(), path.View(), value).IsOk();
    }

    // C++ 형식 주소가 있는 끝 값이다.
    template <class T>
    const T* ValueAt(ObjectFieldView& view, StringView text) noexcept {
        ValueLocation location;
        void* const value = Read(view, text, location);
        return location.SlotAccess() == nullptr ? static_cast<const T*>(value) : nullptr;
    }

    // 접근 표로 읽는 끝 값이다.
    template <class T>
    Result<T> SlotAt(ObjectFieldView& view, StringView text) noexcept {
        ValueLocation location;
        const void* const value = Read(view, text, location);
        T out{};
        if (value == nullptr || location.SlotAccess() == nullptr ||
            location.SlotAccess()->native->size != sizeof(T)) {
            return Result<T>::Failure(ErrorCode::TypeMismatch);
        }

        if (auto loaded = location.SlotAccess()->load(value, &out); !loaded) {
            return Result<T>::Failure(loaded.Error());
        }

        return Result<T>::Success(out);
    }
};

template <class T>
bool Holds(const Result<T>& result, T expected) noexcept {
    return result && result.Value() == expected;
}

template <class T>
bool Holds(const T* value, T expected) noexcept {
    return value != nullptr && *value == expected;
}

} // namespace

// 필드 통째의 값과, C++ 형식 상자 안으로 이어지는 경로다.
TEST(ScriptFieldView_ReadsFields) {
    Scene scene;
    REQUIRE(scene.Start());
    REQUIRE(scene.PointAtSelf("Buddy"));
    {
        ObjectFieldView view(scene.allocator);
        CHECK(Holds(scene.ValueAt<int32>(view, "Count"), 7));
        CHECK(Holds(scene.ValueAt<uint8>(view, "Tiny"), uint8{200}));
        CHECK(Holds(scene.ValueAt<bool>(view, "Ready"), true));
        const String* const label = scene.ValueAt<String>(view, "Caption");
        CHECK(label != nullptr && label->View() == "box");
        const Text* const title = scene.ValueAt<Text>(view, "Title");
        CHECK(title != nullptr && !title->IsEmpty());
        CHECK(Holds(scene.ValueAt<double>(view, "Spot.y"), 2.0));
        CHECK(Holds(scene.ValueAt<int32>(view, "Numbers[1]"), 20));
        CHECK(scene.ValueAt<int32>(view, "Numbers[2]") == nullptr);
        const String* const word = scene.ValueAt<String>(view, "Words[0]");
        CHECK(word != nullptr && word->View() == "one");

        ValueLocation location;
        const void* buddy = scene.Read(view, "Buddy", location);
        REQUIRE(buddy);
        CHECK(location.Kind() == ValueKind::WeakObjectReference);
        CHECK(location.TargetType() == GeneratedType<CallTarget>::Id());
        CHECK(static_cast<const WeakObjectRef<>*>(buddy)->Handle() == scene.root.Handle());

        // enum 상자는 접근 표로 읽는다. 값 형식은 underlying이다.
        REQUIRE(scene.Read(view, "Feel", location));
        CHECK(location.Kind() == ValueKind::Enum && location.TargetType() == MoodType);
        CHECK(location.CanCopy());
        CHECK(Holds(scene.SlotAt<int64>(view, "Feel"), WildValue));

        // 컨테이너 통째다.
        void* const numbers = scene.Read(view, "Numbers", location);
        REQUIRE(numbers && location.ElementAddress() != nullptr);
        CHECK(location.ErasedCopy() == nullptr && location.ArrayResize() != nullptr);
        CHECK(static_cast<const Array<int32>*>(numbers)->Size() == 2);
        void* const moods = scene.Read(view, "Moods", location);
        REQUIRE(moods && location.ElementAddress() != nullptr);
        CHECK(location.ElementTargetType() == MoodType && location.ElementOps() == nullptr);
        REQUIRE(location.ElementSlotAccess());
        CHECK(location.ErasedCopy() != nullptr);
        int64 mood = 0;
        REQUIRE(location.ElementSlotAccess()->load(location.ElementAddress()(moods, 1), &mood));
        CHECK(mood == CalmValue);
        CHECK(location.ElementAddress()(moods, 2) == nullptr);
        CHECK(Holds(scene.SlotAt<int64>(view, "Moods[0]"), WildValue));
        REQUIRE(scene.Read(view, "Named", location));
        CHECK(location.Kind() == ValueKind::Map && location.ErasedCopy() != nullptr);
        CHECK(location.KeyKind() == ValueKind::Utf8String);
        void* const kinds = scene.Read(view, "Kinds", location);
        REQUIRE(kinds);
        CHECK(location.ErasedCopy() == nullptr);
        CHECK(static_cast<const OrderedSet<int32>*>(kinds)->Count() == 2);
    }

    CHECK(scene.Stop());
}

// Sparks struct의 멤버는 칸에 있다. 필드의 struct와 배열 원소의 struct를 같은 규칙으로 푼다.
TEST(ScriptFieldView_ReadsStructMembers) {
    Scene scene;
    REQUIRE(scene.Start());
    REQUIRE(scene.PointAtSelf("Stone.Buddy"));
    {
        ObjectFieldView view(scene.allocator);
        CHECK(Holds(scene.SlotAt<int32>(view, "Stone.Shine"), 11));
        CHECK(Holds(scene.SlotAt<int8>(view, "Stone.Small"), int8{-4}));
        CHECK(Holds(scene.SlotAt<double>(view, "Stone.Ratio"), 0.5));
        const String* const name = scene.ValueAt<String>(view, "Stone.Name");
        CHECK(name != nullptr && name->View() == "gem");
        const Text* const title = scene.ValueAt<Text>(view, "Stone.Title");
        CHECK(title != nullptr && !title->IsEmpty());
        CHECK(Holds(scene.SlotAt<int64>(view, "Stone.Feel"), WildValue));
        CHECK(Holds(scene.ValueAt<double>(view, "Stone.Spot.z"), 6.0));
        CHECK(Holds(scene.ValueAt<int32>(view, "Stone.Marks[1]"), 9));
        CHECK(Holds(scene.SlotAt<int64>(view, "Stone.Moods[0]"), CalmValue));
        auto buddy = scene.SlotAt<WeakObjectRef<>>(view, "Stone.Buddy");
        REQUIRE(buddy);
        CHECK(buddy.Value().Handle() == scene.root.Handle());

        CHECK(Holds(scene.SlotAt<int32>(view, "Stones[1].Shine"), 2));
        CHECK(Holds(scene.ValueAt<double>(view, "Stones[0].Spot.x"), 4.0));
        ValueLocation location;
        CHECK(scene.Read(view, "Stones[2].Shine", location) == nullptr);
        void* const stone = scene.Read(view, "Stone", location);
        REQUIRE(stone);
        CHECK(location.Kind() == ValueKind::Struct && location.TargetType() == GemType);
        CHECK(location.CanCopy() && location.SlotAccess() == nullptr);

        // 사본은 열 때의 값이다. 다시 열면 스크립트가 바꾼 값을 본다.
        const uint32 instance =
            scene.runtime.Session().Find(scene.runtime.Host().ToVm(scene.root.Handle()).Value());
        const uint64 thirty[] = {30};
        auto called = scene.runtime.Session().Call(
            instance, *scene.linked, FunctionNamed(*scene.module, "Box.SCount"), thirty, {}, {});
        REQUIRE(called && called.Value().outcome == sparks::VmOutcome::Returned);
        CHECK(Holds(scene.SlotAt<int32>(view, "Stone.Shine"), 30));
        CHECK(Holds(scene.ValueAt<int32>(view, "Count"), 30));
    }

    CHECK(scene.Stop());
}

// 값 자리를 줄 수 없는 필드와, 풀 때와 형식이 달라진 필드다.
TEST(ScriptFieldView_RefusesOtherShapes) {
    Scene scene;
    REQUIRE(scene.Start());
    {
        ValueLocation location;
        PropertyPathFailure failure;
        for (const StringView name : {StringView("MaybeFeel"), StringView("MaybeStone")}) {
            auto resolved = scene.Resolve(name, location, &failure);
            CHECK(!resolved && resolved.Error() == ErrorCode::Unsupported);
            CHECK(failure.reason == PropertyPathError::NoPathAccess);
        }

        // C++ 형식의 Optional은 통째로 읽는다. 안으로는 내려가지 않는다.
        ObjectFieldView view(scene.allocator);
        const auto* const maybe = scene.ValueAt<Optional<int32>>(view, "Maybe");
        CHECK(maybe != nullptr && !maybe->HasValue());

        auto type = scene.types.Acquire(BoxType);
        REQUIRE(type);
        const Guid count = scene.FieldId("Count");
        const Guid stone = scene.FieldId("Stone");
        const ObjectFieldShape countShape =
            ObjectFieldShape::Of(type.Value(), type.Value().FieldIndex(count));
        const ObjectFieldShape stoneShape =
            ObjectFieldShape::Of(type.Value(), type.Value().FieldIndex(stone));
        CHECK(!countShape.Matches(stoneShape));
        REQUIRE(view.Open(scene.registry, scene.access, scene.root.Handle(), BoxType, count,
                          &countShape));
        CHECK(view.Value() != nullptr);
        auto other = view.Open(scene.registry, scene.access, scene.root.Handle(), BoxType, count,
                               &stoneShape);
        CHECK(!other && other.Error() == ErrorCode::Unsupported);
        CHECK(view.Value() == nullptr);

        // 같은 id의 struct가 다른 배치로 다시 등록된 것과 같다.
        ObjectFieldShape moved = stoneShape;
        moved.valueNativeType = &moved;
        other =
            view.Open(scene.registry, scene.access, scene.root.Handle(), BoxType, stone, &moved);
        CHECK(!other && other.Error() == ErrorCode::Unsupported);
    }

    CHECK(scene.Stop());
}

// ObjectFieldEdit가 host 상자를 통째로 바꾼다. 연 값은 상자의 사본이다.
TEST(ScriptFieldView_WritesFields) {
    Scene scene;
    REQUIRE(scene.Start());
    {
        ObjectFieldEdit edit(scene.registry.ObjectAllocator());
        const auto open = [&](StringView name) noexcept {
            return edit.Open(scene.registry, scene.access, scene.root.Handle(), BoxType,
                             scene.FieldId(name));
        };
        REQUIRE(open("Count"));
        *static_cast<int32*>(edit.Value()) = 21;
        REQUIRE(edit.Commit());
        REQUIRE(open("Numbers"));
        REQUIRE(static_cast<Array<int32>*>(edit.Value())->TryPushBack(30));
        REQUIRE(edit.Commit());

        ObjectFieldView view(scene.allocator);
        CHECK(Holds(scene.ValueAt<int32>(view, "Count"), 21));
        CHECK(Holds(scene.ValueAt<int32>(view, "Numbers[2]"), 30));

        // Sparks struct의 멤버와 enum 상자는 접근 표로 바꾼다.
        ValueLocation shine;
        REQUIRE(scene.Resolve("Stone.Shine", shine));
        REQUIRE(open("Stone"));
        auto* const member = static_cast<int32*>(ResolveValueSteps(shine.Steps(), edit.Value()));
        REQUIRE(member);
        CHECK(*member == 11);
        *member = 12;
        REQUIRE(edit.Commit());
        CHECK(Holds(scene.SlotAt<int32>(view, "Stone.Shine"), 12));

        ValueLocation feel;
        REQUIRE(scene.Resolve("Feel", feel));
        REQUIRE(open("Feel"));
        REQUIRE(feel.SlotAccess()->store(edit.Value(), &CalmValue));
        REQUIRE(edit.Commit());
        CHECK(Holds(scene.SlotAt<int64>(view, "Feel"), CalmValue));
    }

    CHECK(scene.Stop());
}

} // namespace script_field_view_tests_file
