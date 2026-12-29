#pragma once

#include "ExchangeRigGraphTestSupport.h"
#include "ExchangeTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Text/Json.h>

// UE의 노드 목록(Tests/RigNodes/UnrealRigNodes.json)에서 노드를 꺼내 그래프를 만드는 시험의
// 환경이다(Docs/Design/UnrealExchange 27.14절).
namespace rocks::exchange_test {

inline constexpr StringView RigNodeListPath =
    "/Plugins/Importers/UnrealExchange/Tests/RigNodes/UnrealRigNodes.json";

// X축으로 10씩 떨어진 본 넷이다. 이름은 앞에서부터 a, b, c, d다.
inline constexpr StringView RigChainElements = R"([
  {"type": "Bone", "name": "a", "parents": [], "local": {}},
  {"type": "Bone", "name": "b", "parents": [{"type": "Bone", "name": "a"}],
    "local": {"Translation": {"X": 10, "Y": 0, "Z": 0}}},
  {"type": "Bone", "name": "c", "parents": [{"type": "Bone", "name": "b"}],
    "local": {"Translation": {"X": 10, "Y": 0, "Z": 0}}},
  {"type": "Bone", "name": "d", "parents": [{"type": "Bone", "name": "c"}],
    "local": {"Translation": {"X": 10, "Y": 0, "Z": 0}}}])";

// 목록의 노드는 핀의 기본값까지 UE의 것이다. 시험은 다른 값만 적는다.
//
//   RigListScene scene;
//   REQUIRE(scene.ready);
//   scene.text.Event();
//   scene.Execute("Snap", "RigUnit_SetTransform", {{"Item", R"({"Type": "Bone", "Name": "b"})"},
//                                                  {"Value.Translation.X", "4"}});
//   REQUIRE(scene.Begin());
//   scene.Run();
//   CHECK(scene.IsAt("b", {4.0, 0.0, 0.0}));
struct RigListScene : RigGraphScene {
    RigListScene() noexcept : bytes(allocator), list(allocator), types(allocator) {
        elements = RigChainElements;
        JsonWriter writer(types);
        ready = ready && ReadRepositoryFile(allocator, RigNodeListPath, bytes) &&
                list.Parse(StringView(bytes.Data(), bytes.Size())).Succeeded() &&
                writer.Value(list.Root().Find("types")).IsOk();
    }

    // 목록의 노드 type을 name으로 놓는다. edits의 path는 "핀"이나 "핀.칸"이다. 줄에는 잇지 않는다.
    void Place(StringView name, StringView type, std::initializer_list<JsonEdit> edits) noexcept {
        Place(name, type, Span<const JsonEdit>(edits.begin(), edits.size()));
    }

    void Place(StringView name, StringView type, Span<const JsonEdit> edits) noexcept {
        const JsonValue nodes = list.Root().Find("nodes");
        JsonValue node;
        for (usize index = 0; index < nodes.Size(); ++index) {
            const JsonValue path = nodes.At(index).Find("type");
            StringView package;
            StringView found;
            if (path.IsString() && path.GetString().Split(".", package, found) && found == type) {
                node = nodes.At(index);
            }
        }

        REQUIRE(node.IsValid());
        const JsonValue pins = node.Find("pins");
        StringBuilder<> paths[MaxEdits] = {
            StringBuilder<>(allocator), StringBuilder<>(allocator), StringBuilder<>(allocator),
            StringBuilder<>(allocator), StringBuilder<>(allocator), StringBuilder<>(allocator),
            StringBuilder<>(allocator), StringBuilder<>(allocator),
        };
        JsonEdit placed[MaxEdits];
        usize count = 0;
        for (const JsonEdit& edit : edits) {
            StringView pin = edit.path;
            StringView rest;
            if (!edit.path.Split(".", pin, rest)) {
                pin = edit.path;
                rest = StringView();
            }

            usize index = 0;
            while (index < pins.Size() && pins.At(index).Find("name").GetString() != pin) {
                ++index;
            }

            REQUIRE(index < pins.Size() && count < MaxEdits);
            CHECK(paths[count].TryAppendFormat(
                "{}.value{}{}", index, rest.IsEmpty() ? StringView() : StringView("."), rest));
            placed[count] = JsonEdit{paths[count].View(), edit.json};
            ++count;
        }

        StringBuilder<> written(allocator);
        CHECK(ToText(pins, Span<const JsonEdit>(placed, count), allocator, written));
        CHECK(text.nodes.TryAppendFormat(
            R"({}{{"name": "{}", "kind": "Unit", "type": "{}", "position": [{}, 0], "pins": {}}})",
            text.nodes.View().IsEmpty() ? StringView() : StringView(",\n"), name,
            node.Find("type").GetString(), text.nodeCount * 200, written.View()));
        ++text.nodeCount;
    }

    // Place하고 실행 줄에 잇는다. pin은 실행 핀의 이름이다.
    void Execute(StringView name, StringView type, std::initializer_list<JsonEdit> edits,
                 StringView pin = "ExecutePin") noexcept {
        Place(name, type, edits);
        text.Join(name, pin);
    }

    // 목록의 타입으로 옮기고 돌 준비를 한다. 경고가 없어야 한다.
    bool Begin() noexcept {
        return Start(types.View());
    }

    // 경고가 있어도 옮기고 돌 준비를 한다.
    bool BeginLoosely() noexcept {
        if (!Import(types.View()) || DisabledCount() != 0) {
            PrintWarnings();
            return false;
        }

        return Load();
    }

    Vec3d PlaceOf(StringView bone) noexcept {
        const uint32 element = pose.Find(RigElementKey{RigElementKind::Bone, Text(bone)});
        CHECK(element != RigHierarchy::NoElement);
        return element != RigHierarchy::NoElement
                   ? pose.Transform(element, RigSpace::Global).translation
                   : Vec3d();
    }

    bool IsAt(StringView bone, const Vec3d& expected, double tolerance = 1.0e-6) noexcept {
        const Vec3d found = PlaceOf(bone);
        const bool isNear = math::Abs(found.x - expected.x) <= tolerance &&
                            math::Abs(found.y - expected.y) <= tolerance &&
                            math::Abs(found.z - expected.z) <= tolerance;
        if (!isNear) {
            printf("  %.*s is at %g %g %g\n", static_cast<int>(bone.ByteCount()), bone.Data(),
                   found.x, found.y, found.z);
        }

        return isNear;
    }

    static constexpr usize MaxEdits = 8;

    Array<char> bytes;
    JsonDocument list;
    StringBuilder<> types;
};

} // namespace rocks::exchange_test
