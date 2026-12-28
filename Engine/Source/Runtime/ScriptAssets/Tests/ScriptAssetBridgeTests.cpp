#include "ScriptAssetTestScene.h"

#include "../../AssetRuntime/Tests/LoaderTestSupport.h"

#include <AssetRuntime/AssetManager.h>
#include <AssetTestFixtures/EditableAssets.generated.h>
#include <AssetTestFixtures/EditableAssets.h>
#include <AssetTestFixtures/ScriptSoftAssets.generated.h>
#include <AssetTestFixtures/ScriptSoftAssets.h>
#include <Core/Error.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/CultureTag.h>
#include <Object/ClassDefaults.h>
#include <Object/PathKey.h>
#include <Object/PropertyPath.h>
#include <ObjectSerialization/ClassDefaults.h>
#include <ScriptAssets/ScriptAssetBridge.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>
#include <stdio.h>

// ScriptAssets bridge 시험이다(Docs/Design/ScriptRuntime/25-EI4-Plan.ko.md 29.5절 — EI4a1): 쿠킹한
// 패키지 장면(AssetManager)에서 Sparks `want.Load()`의 성공(같은 에셋 두 번 로드의 같은 값), 없는
// 에셋 `Error.NotFound`, 타입이 다른 에셋 `Error.LoadFailed`와 Warning, 결과를 꺼내기 전 요청
// 해제의 관심 반환, 표시 회수(정지 frame이 쥔 값은 유지 — 놓으면 다음 회수와 프레임 끝 회수가
// lease를 놓음), runtime 닫힘의 전부 해제, bind 거부(AssetManager 없음·에셋이 아닌 타입 인자)를
// 본다. EI4a2a(29.7절): 에셋 타입 필드·배열 원소·Map 값·struct 멤버의 엔진 칸(소프트 참조)과 읽기,
// 엔진 쓰기(상주 에셋만 — 없는·상주가 아닌·타입이 다른 에셋·경로·필수 자리의 빈 id 거부), 필드가
// 쥔 값의 회수. EI4a2b(29.9절): 에셋 클래스를 객체 참조로 노출한 엔진 함수·필드의 링크 거부.
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_asset_bridge_tests_file {

namespace {

constexpr usize SchemaBytes = 2048;
constexpr double Frame = 1.0 / 60.0;
// Pump·Tick 한 쌍을 되풀이하는 상한이다(로드 완료는 몇 번의 Pump 안에 정해진다 — 시간 기다림이
// 아니다).
constexpr uint32 MaxSettleRounds = 16;

// 장면 패키지 id다(asset_test::FixedId 하위 값 — 매니페스트는 오름차순).
constexpr uint64 PackPackage = 1;
constexpr uint64 EditablePackage = 2;
constexpr uint64 SparePackage = 3;
constexpr uint64 MissingPackage = 99;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object" },
{ "name": "Component", "id": @{Component}, "kind": "object" },
{ "name": "ScriptableComponent", "id": @{ScriptableComponent}, "kind": "object", "base": "Component", "scriptExtensible": true },
{ "name": "Error", "id": "53524553000000000000000000000001", "kind": "enum", "cases": [ "NotFound", "InvalidArgument", "LoadFailed", "SpawnFailed", "NotAuthority", "AlreadyTraveling", "ModuleUnloading", "Unsupported", "Busy", "Failed" ] },
{ "name": "ScriptPack", "id": @{ScriptPack}, "kind": "asset" },
{ "name": "Fake", "id": @{ScriptSoftTarget}, "kind": "asset" }
] })";

// 에셋 클래스를 객체 참조로 노출한 엔진 멤버 시험의 schema다(ScriptSoftTarget을 object로 —
// SchemaText의 Fake와 같은 타입이라 따로 둔다).
constexpr StringView UserSchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object" },
{ "name": "Component", "id": @{Component}, "kind": "object" },
{ "name": "ScriptableComponent", "id": @{ScriptableComponent}, "kind": "object", "base": "Component", "scriptExtensible": true },
{ "name": "Error", "id": "53524553000000000000000000000001", "kind": "enum", "cases": [ "NotFound", "InvalidArgument", "LoadFailed", "SpawnFailed", "NotAuthority", "AlreadyTraveling", "ModuleUnloading", "Unsupported", "Busy", "Failed" ] },
{ "name": "ScriptPack", "id": @{ScriptPack}, "kind": "asset" },
{ "name": "Target", "id": @{ScriptSoftTarget}, "kind": "object", "fields": [
  { "name": "Held", "id": @{ScriptSoftTarget.held}, "type": "ScriptPack?", "access": "readWrite" } ],
  "functions": [
  { "name": "Takes", "id": @{ScriptSoftTarget:Takes}, "parameters": [ { "name": "pack", "type": "ScriptPack?" } ], "returns": "bool" },
  { "name": "Holds", "id": @{ScriptSoftTarget:Holds}, "parameters": [ { "name": "value", "type": "Soft<ScriptPack>?" } ], "returns": "bool" } ] }
] })";

// Loader는 Start에서 Want를 로드한다(로드 대기는 Start가 기다릴 수 있는 준비 대기다 — `on Tick()`은
// 기다릴 수 없다). 시험은 component를 붙인 뒤 첫 Tick 전에 필드를 쓴다. Mode 0은 로드해 세기, 2는
// 같은 에셋을 한 번 더 로드하기(에셋 값은 Sparks `==`로 비교할 수 없다 — 같은 값은 에셋 표 칸 수로
// 본다), 3은 요청만 내고 그 결과를 기다리지 않기(곧 끝나는 Other 로드 하나를 기다린 뒤 Start가
// 끝나 아직 진행 중인 요청 handle이 놓인다). Hold가 참인 동안은
// 처음 결과를 지역에 쥔 채 로드를 되풀이해 정지해 있는다(`while`은 프레임 대기 문맥 전용이라 상한
// 있는 `for` — 64번이면 시험보다 길다).
constexpr StringView Program = R"(class Loader : ScriptableComponent {
    var Want: Soft<ScriptPack>? = null;
    var Other: Soft<ScriptPack>? = null;
    var Mode: int = 0;
    var Hold = false;
    var Loaded: int = 0;
    var Missing: int = 0;
    var Failed: int = 0;
    var Pending = false;

    on Start() {
        if (let target = Want) {
            if (Mode == 3) {
                let ticket = target.Load();
                Pending = !ticket.IsDone;
                if (let second = Other) {
                    let absent = await second.Load();
                    if (absent.Value == null) {
                        Missing = Missing + 1;
                    }
                }

                return;
            }

            let result = await target.Load();
            if (result.Value != null) {
                Loaded = Loaded + 1;
                if (Mode == 2) {
                    let again = await target.Load();
                    if (again.Value != null) {
                        Loaded = Loaded + 1;
                    }
                }

                for (round in 0..<64) {
                    if (!Hold) {
                        break;
                    }

                    let more = await target.Load();
                    if (more.Value == null) {
                        Failed = Failed + round;
                    }
                }
            } else if (result.Error == Error.NotFound) {
                Missing = Missing + 1;
            } else if (result.Error == Error.LoadFailed) {
                Failed = Failed + 1;
            }
        }
    }
}
)";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Loader", "id": "00000000000000000000000000000d01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Loader.Want", "id": "00000000000000000000000000000d11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Loader.Mode", "id": "00000000000000000000000000000d14", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Loader.Hold", "id": "00000000000000000000000000000d15", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Loader.Loaded", "id": "00000000000000000000000000000d16", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Loader.Missing", "id": "00000000000000000000000000000d17", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Loader.Failed", "id": "00000000000000000000000000000d18", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Loader.Pending", "id": "00000000000000000000000000000d19", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Loader.Other", "id": "00000000000000000000000000000d1b", "aliases": [], "retired": false }
] })json";

// 에셋이 아닌 타입 인자의 로드다(bind 거부 — Fake는 에셋 schema로 적었지만 엔진 클래스는
// rocks::Asset 파생이 아니다).
constexpr StringView FakeProgram = R"(class Faker : ScriptableComponent {
    var Want: Soft<Fake>? = null;
    var Done = false;

    on Start() {
        if (let target = Want) {
            let result = await target.Load();
            Done = result.Value != null;
        }
    }
}
)";

constexpr StringView FakeManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Faker", "id": "00000000000000000000000000000d02", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Faker.Want", "id": "00000000000000000000000000000d21", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Faker.Done", "id": "00000000000000000000000000000d22", "aliases": [], "retired": false }
] })json";

// 에셋 타입 Sparks 필드·원소·Map 값·struct 멤버다(25장 29.7절 a2-D2). Start가 Want를 로드해 모든
// 자리에 두고, Tick은 Drop이면 모두 비운 뒤 쥔 값 수를 Seen에 센다.
constexpr StringView FieldProgram = R"(struct Bag {
    var Item: ScriptPack?;
    var Pool: Array<ScriptPack>;
}

class Keeper : ScriptableComponent {
    var Want: Soft<ScriptPack>? = null;
    var Got: ScriptPack? = null;
    var List: Array<ScriptPack> = [];
    var ByName: Map<string, ScriptPack> = [];
    var Box = Bag(Item: null, Pool: []);
    var Drop = false;
    var Seen: int = 0;

    on Start() {
        if (let target = Want) {
            let result = await target.Load();
            if (let pack = result.Value) {
                Got = pack;
                List = [pack, pack];
                var named: Map<string, ScriptPack> = [];
                named["a"] = pack;
                ByName = named;
                Box = Bag(Item: pack, Pool: [pack]);
            }
        }
    }

    on Tick() {
        if (Drop) {
            Got = null;
            List = [];
            ByName = [];
            Box = Bag(Item: null, Pool: []);
        }

        var held = List.Count + ByName.Count + Box.Pool.Count;
        if (Got != null) {
            held = held + 1;
        }

        if (Box.Item != null) {
            held = held + 1;
        }

        Seen = held;
    }
}
)";

constexpr StringView FieldManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Bag", "id": "00000000000000000000000000000d04", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Bag.Item", "id": "00000000000000000000000000000d41", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Bag.Pool", "id": "00000000000000000000000000000d42", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Keeper", "id": "00000000000000000000000000000d03", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Got", "id": "00000000000000000000000000000d31", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Want", "id": "00000000000000000000000000000d32", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.List", "id": "00000000000000000000000000000d33", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.ByName", "id": "00000000000000000000000000000d34", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Box", "id": "00000000000000000000000000000d35", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Drop", "id": "00000000000000000000000000000d36", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Seen", "id": "00000000000000000000000000000d37", "aliases": [], "retired": false }
] })json";

// 에셋 클래스를 객체 참조로 노출한 엔진 함수·필드를 쓰는 모듈이다(a2b-D1 — 링크 거부). 모듈마다
// 한 멤버만 쓴다(필드 선언은 ID manifest와 맞게 셋이 같다).
constexpr StringView TakesProgram = R"(class User : ScriptableComponent {
    var Want: Soft<ScriptPack>? = null;
    var Other: Target? = null;
    var Took = false;
    var Found = false;
    var Same = false;

    on Start() {
        if (let target = Want) {
            let result = await target.Load();
            if (let peer = Other) {
                Took = peer.Takes(result.Value);
            }
        }
    }
}
)";

constexpr StringView HeldProgram = R"(class User : ScriptableComponent {
    var Want: Soft<ScriptPack>? = null;
    var Other: Target? = null;
    var Took = false;
    var Found = false;
    var Same = false;

    on Tick() {
        if (let peer = Other) {
            Found = peer.Held != null;
        }
    }
}
)";

// 같은 에셋을 Soft로 받는 엔진 함수는 링크된다(a2b-D2 — 에셋을 엔진에 넘기는 길).
constexpr StringView SoftProgram = R"(class User : ScriptableComponent {
    var Want: Soft<ScriptPack>? = null;
    var Other: Target? = null;
    var Took = false;
    var Found = false;
    var Same = false;

    on Tick() {
        if (let peer = Other) {
            Same = peer.Holds(Want);
        }
    }
}
)";

constexpr StringView UserManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.User", "id": "00000000000000000000000000000d06", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.User.Want", "id": "00000000000000000000000000000d61", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.User.Other", "id": "00000000000000000000000000000d62", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.User.Took", "id": "00000000000000000000000000000d63", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.User.Found", "id": "00000000000000000000000000000d64", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.User.Same", "id": "00000000000000000000000000000d65", "aliases": [], "retired": false }
] })json";

// 에셋 값 Set 원소는 받지 않는다(a2-D6 — 같음 비교가 없다, 컴파일러가 먼저 거부한다).
constexpr StringView KeyProgram = R"(class Sorter : ScriptableComponent {
    var Packs: Set<ScriptPack> = [];
}
)";

constexpr StringView KeyManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Sorter", "id": "00000000000000000000000000000d05", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Sorter.Packs", "id": "00000000000000000000000000000d51", "aliases": [], "retired": false }
] })json";

// Batcher는 Start에서 Lead·Tail(있는 것만)을 `Assets.LoadAll`로 함께 로드한다(25장 29.11절 a3a).
// 요청 직후 Progress를 Before에, 끝난 뒤를 After에 둔다. Mode 2는 Lead 단독 로드를 먼저 기다린 뒤
// 진행 중 Progress를 Middle에 두고(Tail 로드를 worker가 붙잡은 동안), 3은 요청만 내고 기다리지
// 않는다. 성공이면 결과 배열을 Got에 두고 Count에 센다. 첫 실패의 오류는 Missing·Failed에 센다.
constexpr StringView BatchProgram = R"(class Batcher : ScriptableComponent {
    var Lead: Soft<ScriptPack>? = null;
    var Tail: Soft<ScriptPack>? = null;
    var Mode: int = 0;
    var Got: Array<ScriptPack> = [];
    var Count: int = -1;
    var Missing: int = 0;
    var Failed: int = 0;
    var Before = -1.0;
    var Middle = -1.0;
    var After = -1.0;
    var Pending = false;

    on Start() {
        var list: Array<Soft<ScriptPack>> = [];
        if (let first = Lead) {
            list.Add(first);
        }

        if (let last = Tail) {
            list.Add(last);
        }

        let request = Assets.LoadAll<ScriptPack>(list);
        Before = request.Progress;
        if (Mode == 3) {
            Pending = !request.IsDone;
            return;
        }

        if (Mode == 2) {
            if (let first = Lead) {
                let alone = await first.Load();
                if (alone.Value != null) {
                    Middle = request.Progress;
                }
            }
        }

        let result = await request;
        After = request.Progress;
        if (let packs = result.Value) {
            Got = packs;
            Count = packs.Count;
        } else if (result.Error == Error.NotFound) {
            Missing = Missing + 1;
        } else if (result.Error == Error.LoadFailed) {
            Failed = Failed + 1;
        }
    }
}
)";

constexpr StringView BatchManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Batcher", "id": "00000000000000000000000000000d07", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Batcher.Lead", "id": "00000000000000000000000000000d71", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Batcher.Tail", "id": "00000000000000000000000000000d72", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Batcher.Mode", "id": "00000000000000000000000000000d73", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Batcher.Got", "id": "00000000000000000000000000000d74", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Batcher.Count", "id": "00000000000000000000000000000d75", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Batcher.Missing", "id": "00000000000000000000000000000d76", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Batcher.Failed", "id": "00000000000000000000000000000d77", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Batcher.Before", "id": "00000000000000000000000000000d78", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Batcher.Middle", "id": "00000000000000000000000000000d79", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Batcher.After", "id": "00000000000000000000000000000d7a", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Batcher.Pending", "id": "00000000000000000000000000000d7b", "aliases": [], "retired": false }
] })json";

constexpr StringView FloodManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Flooder", "id": "00000000000000000000000000000d08", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Flooder.Want", "id": "00000000000000000000000000000d81", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Flooder.Mode", "id": "00000000000000000000000000000d82", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Flooder.Done", "id": "00000000000000000000000000000d83", "aliases": [], "retired": false }
] })json";

// Finder는 Start에서 Path로 `Assets.Find<ScriptPack>`을 부르고, 찾으면 Found를 켜고 그 값을 로드해
// Loaded에 센다(25장 29.14절 a3c1). 장면 패키지의 경로 힌트는 `/Game/P<id>`다.
constexpr StringView FindProgram = R"(class Finder : ScriptableComponent {
    var Path: string = "";
    var Found = false;
    var Loaded: int = 0;

    on Start() {
        if (let soft = Assets.Find<ScriptPack>(Path)) {
            Found = true;
            let result = await soft.Load();
            if (result.Value != null) {
                Loaded = Loaded + 1;
            }
        }
    }
}
)";

constexpr StringView FindManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Finder", "id": "00000000000000000000000000000d09", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Finder.Path", "id": "00000000000000000000000000000d91", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Finder.Found", "id": "00000000000000000000000000000d92", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Finder.Loaded", "id": "00000000000000000000000000000d93", "aliases": [], "retired": false }
] })json";

// Pointer는 필드 기본값과 지역의 `Asset(...)` Soft 리터럴을 로드해 Loaded에 센다(25장 29.16절
// a3c2).
constexpr StringView LiteralProgram = R"(class Pointer : ScriptableComponent {
    var Fixed: Soft<ScriptPack>? = Asset("/Game/P1");
    var Loaded: int = 0;

    on Start() {
        let spare: Soft<ScriptPack> = Asset("/game/p3");
        if (let target = Fixed) {
            let first = await target.Load();
            if (first.Value != null) {
                Loaded = Loaded + 1;
            }
        }

        let second = await spare.Load();
        if (second.Value != null) {
            Loaded = Loaded + 1;
        }
    }
}
)";

// 링크가 거부하는 리터럴이다(같은 Pointer 선언 — 경로·자리만 다르다).
constexpr StringView MissingLiteralProgram = R"(class Pointer : ScriptableComponent {
    var Fixed: Soft<ScriptPack>? = Asset("/Game/Nowhere");
    var Loaded: int = 0;
}
)";

constexpr StringView MismatchedLiteralProgram = R"(class Pointer : ScriptableComponent {
    var Fixed: Soft<ScriptPack>? = Asset("/Game/P2");
    var Loaded: int = 0;
}
)";

constexpr StringView BadPathLiteralProgram = R"(class Pointer : ScriptableComponent {
    var Fixed: Soft<ScriptPack>? = Asset("Game/P1");
    var Loaded: int = 0;
}
)";

constexpr StringView HardLiteralProgram = R"(class Pointer : ScriptableComponent {
    var Fixed: ScriptPack? = Asset("/Game/P1");
    var Loaded: int = 0;
}
)";

constexpr StringView HardMissingLiteralProgram = R"(class Pointer : ScriptableComponent {
    var Fixed: ScriptPack? = Asset("/Game/Nowhere");
    var Loaded: int = 0;
}
)";

constexpr StringView HardMismatchedLiteralProgram = R"(class Pointer : ScriptableComponent {
    var Fixed: ScriptPack? = Asset("/Game/P2");
    var Loaded: int = 0;
}
)";

// 하드 리터럴 칸이다(25장 29.32절 c4-D3·D6): 필드 초기값과 본문의 같은 리터럴은 같은 칸이다(에셋
// 값에는 `==`가 없다 — 칸 수로 본다). Start는 본문 리터럴을 Fixed에 두고 Same을 1로 둔다.
constexpr StringView HardSlotProgram = R"(class Hard : ScriptableComponent {
    var Fixed: ScriptPack? = Asset("/Game/P1");
    var Same: int = 0;

    on Start() {
        let again: ScriptPack = Asset("/Game/P1");
        Fixed = again;
        Same = 1;
    }
}
)";

constexpr StringView HardSlotManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Hard", "id": "00000000000000000000000000000e05", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Hard.Fixed", "id": "00000000000000000000000000000e51", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Hard.Same", "id": "00000000000000000000000000000e52", "aliases": [], "retired": false }
] })json";

constexpr TypeId HardType{0, 0xe05};
constexpr Guid HardFixedId{0, 0xe51};
constexpr Guid HardSameId{0, 0xe52};

// 언어별 판의 같은 값이다(25장 29.38절 c6-D1): hard 리터럴(원본 id 칸)과 같은 에셋의 Load 결과(판
// lease)가 한 칸이다. Start가 Load 결과를 Fixed에 두고 Loaded를 1로 둔다.
constexpr StringView VariantProgram = R"(class Swap : ScriptableComponent {
    var Fixed: ScriptPack? = Asset("/Game/P1");
    var Loaded: int = 0;

    on Start() {
        let soft: Soft<ScriptPack> = Asset("/Game/P1");
        let result = await soft.Load();
        if (let pack = result.Value) {
            Fixed = pack;
            Loaded = 1;
        }
    }
}
)";

constexpr StringView VariantManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Swap", "id": "00000000000000000000000000000e06", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Swap.Fixed", "id": "00000000000000000000000000000e61", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Swap.Loaded", "id": "00000000000000000000000000000e62", "aliases": [], "retired": false }
] })json";

constexpr TypeId SwapType{0, 0xe06};
constexpr Guid SwapFixedId{0, 0xe61};
constexpr Guid SwapLoadedId{0, 0xe62};
// PackPackage의 ko 판이다(SparePackage — 같은 ScriptPack).
constexpr StringView VariantCulture = "ko";
// 원문 언어다(판이 없어 원본 — Localization 6.5절 LZ5d3b).
constexpr StringView SourceCulture = "en";
// Fixture의 localized 인자다(PackPackage에 ko 판 짝을 더한다).
constexpr bool WithVariant = true;

constexpr StringView LiteralManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Pointer", "id": "00000000000000000000000000000d0a", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Pointer.Fixed", "id": "00000000000000000000000000000da1", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Pointer.Loaded", "id": "00000000000000000000000000000da2", "aliases": [], "retired": false }
] })json";

constexpr StringView PlainPackage = R"({ name: "Game", sparks: 1, profile: "full" })";

// 지연 표지 자리다(25장 29.27절 c-D2): `Soft<…>`만 담는 필드·멤버는 LazyLoad, 에셋 `T`와 섞인
// 필드·하드 필드는 아니다.
constexpr StringView LazyProgram = R"(struct Pick {
    var Hard: ScriptPack?;
    var Lazy: Soft<ScriptPack>?;
}

class Marks : ScriptableComponent {
    var One: Soft<ScriptPack>? = null;
    var Many: Array<Soft<ScriptPack>> = [];
    var Keys: Set<Soft<ScriptPack>> = [];
    var ByName: Map<string, Soft<ScriptPack>> = [];
    var Mixed: Map<Soft<ScriptPack>, ScriptPack> = [];
    var Held: ScriptPack? = null;
    var Box = Pick(Hard: null, Lazy: null);
}
)";

constexpr StringView LazyManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Pick", "id": "00000000000000000000000000000e01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Pick.Hard", "id": "00000000000000000000000000000e11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Pick.Lazy", "id": "00000000000000000000000000000e12", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Marks", "id": "00000000000000000000000000000e02", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marks.One", "id": "00000000000000000000000000000e21", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marks.Many", "id": "00000000000000000000000000000e22", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marks.Keys", "id": "00000000000000000000000000000e23", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marks.ByName", "id": "00000000000000000000000000000e24", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marks.Mixed", "id": "00000000000000000000000000000e25", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marks.Held", "id": "00000000000000000000000000000e26", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marks.Box", "id": "00000000000000000000000000000e27", "aliases": [], "retired": false }
] })json";

// 비 Optional `Soft<T>` 자리다(25장 29.30절 c3-D3·D4): `Asset(...)` 초기값 필드, 초기값 없는
// `@edit` 필드, struct의 `Soft<T>` 멤버(레코드에 들도록 모두 `@edit` — 그 밖은 Transient). Start는
// Pick과 Entry.Item이 같으면 Seen을 1로 둔다.
constexpr StringView RequiredSoftProgram = R"(struct Slot {
    var Item: Soft<ScriptPack>;
    var Count: int = 0;
}

class Holder : ScriptableComponent {
    @edit var Fixed: Soft<ScriptPack> = Asset("/Game/P1");
    @edit var Pick: Soft<ScriptPack>;
    @edit var Entry = Slot(Item: Asset("/Game/P1"));
    var Seen: int = 0;

    on Start() {
        if (Pick == Entry.Item) {
            Seen = 1;
        } else {
            Seen = 2;
        }
    }
}
)";

constexpr StringView RequiredSoftManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Slot", "id": "00000000000000000000000000000e04", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Slot.Item", "id": "00000000000000000000000000000e41", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Slot.Count", "id": "00000000000000000000000000000e42", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Holder", "id": "00000000000000000000000000000e03", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Holder.Fixed", "id": "00000000000000000000000000000e31", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Holder.Pick", "id": "00000000000000000000000000000e32", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Holder.Entry", "id": "00000000000000000000000000000e33", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Holder.Seen", "id": "00000000000000000000000000000e34", "aliases": [], "retired": false }
] })json";

constexpr TypeId HolderType{0, 0xe03};
constexpr TypeId SlotType{0, 0xe04};
constexpr Guid HolderFixedId{0, 0xe31};
constexpr Guid HolderPickId{0, 0xe32};
constexpr Guid HolderEntryId{0, 0xe33};
constexpr Guid HolderSeenId{0, 0xe34};
constexpr Guid SlotItemId{0, 0xe41};

constexpr TypeId PickType{0, 0xe01};
constexpr TypeId MarksType{0, 0xe02};
constexpr Guid MarksOneId{0, 0xe21};
constexpr Guid MarksManyId{0, 0xe22};
constexpr Guid MarksKeysId{0, 0xe23};
constexpr Guid MarksByNameId{0, 0xe24};
constexpr Guid MarksMixedId{0, 0xe25};
constexpr Guid MarksHeldId{0, 0xe26};
constexpr Guid MarksBoxId{0, 0xe27};

constexpr TypeId LoaderType{0, 0xd01};
constexpr Guid WantId{0, 0xd11};
constexpr Guid ModeId{0, 0xd14};
constexpr Guid HoldId{0, 0xd15};
constexpr Guid LoadedId{0, 0xd16};
constexpr Guid MissingId{0, 0xd17};
constexpr Guid FailedId{0, 0xd18};
constexpr Guid PendingId{0, 0xd19};
constexpr Guid OtherId{0, 0xd1b};
constexpr TypeId KeeperType{0, 0xd03};
constexpr TypeId BagType{0, 0xd04};
constexpr Guid GotId{0, 0xd31};
constexpr Guid KeeperWantId{0, 0xd32};
constexpr Guid ListId{0, 0xd33};
constexpr Guid ByNameId{0, 0xd34};
constexpr Guid BoxId{0, 0xd35};
constexpr Guid DropId{0, 0xd36};
constexpr Guid SeenId{0, 0xd37};
constexpr Guid ItemId{0, 0xd41};
constexpr Guid PoolId{0, 0xd42};
constexpr TypeId BatcherType{0, 0xd07};
constexpr Guid LeadId{0, 0xd71};
constexpr Guid TailId{0, 0xd72};
constexpr Guid BatchModeId{0, 0xd73};
constexpr Guid BatchGotId{0, 0xd74};
constexpr Guid CountId{0, 0xd75};
constexpr Guid BatchMissingId{0, 0xd76};
constexpr Guid BatchFailedId{0, 0xd77};
constexpr Guid BeforeId{0, 0xd78};
constexpr Guid MiddleId{0, 0xd79};
constexpr Guid AfterId{0, 0xd7a};
constexpr Guid BatchPendingId{0, 0xd7b};
constexpr TypeId FlooderType{0, 0xd08};
constexpr Guid FloodWantId{0, 0xd81};
constexpr Guid FloodModeId{0, 0xd82};
constexpr Guid FloodDoneId{0, 0xd83};
constexpr TypeId FinderType{0, 0xd09};
constexpr Guid FindPathId{0, 0xd91};
constexpr Guid FoundId{0, 0xd92};
constexpr Guid FindLoadedId{0, 0xd93};
constexpr TypeId PointerType{0, 0xd0a};
constexpr Guid FixedId{0, 0xda1};
constexpr Guid PointerLoadedId{0, 0xda2};
// Flooder Mode 값이다(FloodProgram 주석).
constexpr int64 FloodAll = 0;
constexpr int64 FloodSingle = 1;
constexpr int64 FloodBreak = 3;
constexpr int64 FloodReturn = 4;
// Flooder 프로그램 글의 byte 상한이다.
constexpr usize FloodBytes = 16384;
// Batcher Mode 값이다(BatchProgram 주석).
constexpr int64 BatchAwait = 0;
constexpr int64 BatchProgress = 2;
constexpr int64 BatchAbandon = 3;
// Keeper가 Want를 모두 둔 뒤의 Seen이다(Got 1·List 2·ByName 1·Box.Item 1·Box.Pool 1).
constexpr int64 KeeperHoldsAll = 6;

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

// Flooder 프로그램이다(25장 29.11절 a3b — 요청은 지역에만 둘 수 있어 상한만큼의 지역을 글로
// 만든다). Start는 Want로 ScriptAssetMaxLoadsPerInstance개 요청(진행 중)을 낸 뒤 extra
// 요청(대기열)을 하나 더 낸다. Mode 0은 모두 기다려 Done에 성공을 세고, 1은 요청 하나만 기다리고,
// 3은 진행 중 요청(`var` 지역)을 null로 놓은 뒤 extra만 기다리고(놓은 자리는 프레임 끝에 찬다), 4는
// 아무것도 기다리지 않고 끝난다(대기열 요청도 놓인다).
class FloodProgram {
public:
    FloodProgram() noexcept {
        Add(R"(class Flooder : ScriptableComponent {
    var Want: Soft<ScriptPack>? = null;
    var Mode: int = 0;
    var Done: int = 0;

    on Start() {
        if (let target = Want) {
            if (Mode == 1) {
                let single = target.Load();
                let alone = await single;
                if (alone.Value != null) {
                    Done = Done + 1;
                }

                return;
            }

            if (Mode == 3) {
)");
        for (uint32 index = 0; index < ScriptAssetMaxLoadsPerInstance; ++index) {
            Add("                var held");
            Number(index);
            Add(": LoadRequest<ScriptPack>? = target.Load();\n");
        }

        Add("                let queued = target.Load();\n");
        for (uint32 index = 0; index < ScriptAssetMaxLoadsPerInstance; ++index) {
            Add("                held");
            Number(index);
            Add(" = null;\n                _ = held");
            Number(index);
            Add(" == null;\n");
        }

        Add(R"(                let last = await queued;
                if (last.Value != null) {
                    Done = Done + 1;
                }

                return;
            }

)");
        for (uint32 index = 0; index < ScriptAssetMaxLoadsPerInstance; ++index) {
            Add("            let load");
            Number(index);
            Add(" = target.Load();\n");
        }

        Add(R"(            let extra = target.Load();
            if (Mode == 4) {
                return;
            }

)");
        for (uint32 index = 0; index < ScriptAssetMaxLoadsPerInstance; ++index) {
            Add("            let result");
            Number(index);
            Add(" = await load");
            Number(index);
            Add(";\n            if (result");
            Number(index);
            Add(".Value != null) {\n                Done = Done + 1;\n            }\n\n");
        }

        Add(R"(            let last = await extra;
            if (last.Value != null) {
                Done = Done + 1;
            }
        }
    }
}
)");
    }

    StringView View() const noexcept {
        return StringView(text_, size_);
    }

private:
    void Add(StringView part) noexcept {
        if (size_ + part.ByteCount() > FloodBytes) {
            platform::Fatal("test Flooder program exceeds FloodBytes");
        }

        memcpy(text_ + size_, part.Data(), part.ByteCount());
        size_ += part.ByteCount();
    }

    void Number(uint32 value) noexcept {
        char digits[16];
        const int written = snprintf(digits, sizeof(digits), "%u", value);
        Add(StringView(digits, static_cast<usize>(written)));
    }

    char text_[FloodBytes];
    usize size_ = 0;
};

// 편집 모드 에셋 조회다(51장 ea-D2): 정해 둔 항목만 답한다. '/'로 시작하지 않는 경로는
// InvalidArgument, typeError가 None이 아니면 AssetType이 그 오류다.
struct EditLookup final : public ScriptAssetLookup {
    struct Entry {
        StringView path;
        uint64 id = 0;
        TypeId type{};
    };

    explicit EditLookup(Span<const Entry> known) noexcept : entries(known) {
    }

    Result<AssetId> FindByPath(StringView path) const noexcept override {
        if (!path.StartsWith("/")) {
            return Result<AssetId>::Failure(ErrorCode::InvalidArgument);
        }

        for (const Entry& entry : entries) {
            if (EqualsIgnoringAsciiCase(entry.path, path)) {
                return Result<AssetId>::Success(asset_test::FixedId(entry.id));
            }
        }

        return Result<AssetId>::Failure(ErrorCode::NotFound);
    }

    Result<TypeId> AssetType(AssetId asset) const noexcept override {
        if (typeError != ErrorCode::None) {
            return Result<TypeId>::Failure(typeError);
        }

        for (const Entry& entry : entries) {
            if (asset_test::FixedId(entry.id) == asset) {
                return Result<TypeId>::Success(entry.type);
            }
        }

        return Result<TypeId>::Failure(ErrorCode::NotFound);
    }

    Span<const Entry> entries;
    ErrorCode typeError = ErrorCode::None;
};

// 원천 모드 AssetManager의 준비자다(51장 ea-D1): lookup 항목을 색인처럼 답하고 아무것도 준비하지
// 않는다(이 시험은 로드하지 않는다).
struct IndexOnlyPreparer final : public AssetPackagePreparer {
    explicit IndexOnlyPreparer(const EditLookup& known) noexcept : lookup(known) {
    }

    Result<AssetPrepareHandle> Begin(AssetId, LoadPriority) noexcept override {
        return Result<AssetPrepareHandle>::Failure(ErrorCode::NotFound);
    }

    Result<void> SetPriority(AssetPrepareHandle, LoadPriority) noexcept override {
        return Result<void>::Success();
    }

    AssetPrepareStatus Status(AssetPrepareHandle) const noexcept override {
        return AssetPrepareStatus{};
    }

    void Release(AssetPrepareHandle) noexcept override {
    }

    Result<void> Pump(AssetEntrySink&, AssetPrepareWork) noexcept override {
        return Result<void>::Success();
    }

    Result<AssetId> FindByPath(StringView path) const noexcept override {
        return lookup.FindByPath(path);
    }

    Result<TypeId> AssetType(AssetId asset) const noexcept override {
        return lookup.AssetType(asset);
    }

    Result<void> PrimaryInfo(AssetId, AssetPrimaryInfo&) const noexcept override {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Result<void> ListPrimaryAssets(TypeId, Array<AssetId>&) const noexcept override {
        return Result<void>::Success();
    }

    const EditLookup& lookup;
};

// 저작 색인 쪽 재료다: bridge의 편집 조회와 AssetManager의 준비자(둘 다 없으면 게임 모양).
struct AuthoringSupply {
    const ScriptAssetLookup* editing = nullptr;
    AssetPackagePreparer* preparer = nullptr;
};

// 에셋 장면·컴파일·session·bridge와 World 한 벌이다. withManager가 거짓이면 bridge에
// AssetManager를 주지 않는다. 소멸은 Shutdown → EndWorld → World 소멸 → session 닫기 → bridge →
// AssetManager → 타입 순이다.
struct Fixture {
    explicit Fixture(StringView program = Program, StringView manifest = Manifest,
                     bool withManager = true, StringView schemaText = SchemaText,
                     bool localized = false, AuthoringSupply supply = {}) noexcept
        : scene(env), schema(env.allocator), compiled(env.allocator), session(env.allocator),
          reason(env.allocator) {
        // localized면 PackPackage에 ko 판 SparePackage를 둔다(29.38절 c6-D1 시험).
        prepared = (!localized || scene.AddVariant(PackPackage, VariantCulture, SparePackage)) &&
                   Prepare(program, manifest, withManager, schemaText, supply);
    }

    ~Fixture() {
        Retire();
        CHECK(session.Close().IsOk());
        bridge.Reset();
    }

    bool Prepare(StringView program, StringView manifest, bool withManager, StringView schemaText,
                 const AuthoringSupply& supply) noexcept {
        if (!env.Ready() || !RegisterScriptWorldTypes(env.modules)) {
            return FailWith("register", "asset and ScriptWorld types");
        }

        scene.config.preparer = supply.preparer;
        if (!scene.AddAsset<asset_fixture::ScriptPack>(PackPackage) ||
            !scene.AddAsset<asset_fixture::EditableAsset>(EditablePackage) ||
            !scene.AddAsset<asset_fixture::ScriptPack>(SparePackage) || !scene.Start()) {
            return FailWith("scene", "cooked packages");
        }

        auto made = UniquePtr<ScriptAssetBridge>::TryMake(
            env.allocator, withManager ? scene.manager.Get() : nullptr, supply.editing);
        if (!made) {
            return FailWith("bridge", "allocation");
        }

        bridge = Move(made.Value());
        if (!ExpandSchema(env.types, Span<const NamedTypeId>(), schemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        module = compiled.Build(schema.View(), program, "Main.spark", manifest, PlainPackage);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        if (!session.AddExtension(bridge->Extension())) {
            return FailWith("extension", "ScriptAssets");
        }

        return session.AddModule(*module, reason) ? true : FailWith("module", reason.View());
    }

    UniquePtr<World> Make(uint64 context) noexcept {
        WorldDesc desc;
        desc.name = "Assets";
        desc.context = {0x53415353ull, context};
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = ScriptOnly;
        desc.kind = WorldKind::Game;
        desc.outerSubsystems = {&FindSession, &session};
        auto created = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
        return created ? Move(created.Value()) : UniquePtr<World>();
    }

    bool Start() noexcept {
        world = Make(1);
        if (!world || !world->Initialize()) {
            return FailWith("world", "Initialize");
        }

        return world->BeginPlay() ? true : FailWith("world", "BeginPlay");
    }

    void Retire() noexcept {
        if (!world) {
            return;
        }

        CHECK(world->Shutdown().IsOk());
        if (session.BoundWorld() == world.Get()) {
            CHECK(session.EndWorld(*world).IsOk());
        }

        world.Reset();
    }

    bool Tick() noexcept {
        return world->Tick(Frame).IsOk() ? true : FailWith("tick", "failed");
    }

    bool Ticks(uint32 count) noexcept {
        for (uint32 index = 0; index < count; ++index) {
            if (!Tick()) {
                return false;
            }
        }

        return true;
    }

    bool Pump() noexcept {
        return scene.manager->Pump() ? true : FailWith("pump", "failed");
    }

    bool Write(ObjectHandle object, Guid id, const FieldValue& value) noexcept {
        const PathStep step{id};
        auto written = PathWrite(world->Objects(), world->Access(), object,
                                 PropertyPath{Span<const PathStep>(&step, 1)}, value);
        return written ? true : FailWith("write", ErrorCodeName(written.Error()));
    }

    bool WriteInt(ObjectHandle object, Guid id, int64 number) noexcept {
        FieldValue value(env.allocator);
        value.kind = ValueKind::Int64;
        value.signedInteger = number;
        return Write(object, id, value);
    }

    bool WriteSoft(ObjectHandle object, Guid id, uint64 package) noexcept {
        FieldValue value(env.allocator);
        value.kind = ValueKind::SoftObjectReference;
        value.guid = asset_test::FixedId(package).value;
        return Write(object, id, value);
    }

    bool WriteBool(ObjectHandle object, Guid id, bool flag) noexcept {
        FieldValue value(env.allocator);
        value.kind = ValueKind::Bool;
        value.boolean = flag;
        return Write(object, id, value);
    }

    // Loader component를 붙이고 Start 전에(다음 Tick 전) package 에셋·mode·hold를 쓴다. 실패하면
    // null handle이다.
    ObjectHandle AddLoader(uint64 package, int64 mode, bool hold) noexcept {
        auto actor = world->SpawnActor<Actor>();
        if (!actor) {
            return ObjectHandle{};
        }

        auto loader = world->AddComponent(actor.Value(), LoaderType);
        if (!loader) {
            return ObjectHandle{};
        }

        return WriteSoft(loader.Value(), WantId, package) &&
                       WriteInt(loader.Value(), ModeId, mode) &&
                       WriteBool(loader.Value(), HoldId, hold)
                   ? loader.Value()
                   : ObjectHandle{};
    }

    // Keeper component를 붙인다(package가 0이 아니면 Start 전에 Want를 쓴다). 실패하면 null이다.
    ObjectHandle AddKeeper(uint64 package) noexcept {
        auto actor = world->SpawnActor<Actor>();
        if (!actor) {
            return ObjectHandle{};
        }

        auto keeper = world->AddComponent(actor.Value(), KeeperType);
        if (!keeper) {
            return ObjectHandle{};
        }

        return package == 0 || WriteSoft(keeper.Value(), KeeperWantId, package) ? keeper.Value()
                                                                                : ObjectHandle{};
    }

    // Batcher component를 붙이고 Start 전에 Lead·Tail(0이면 비움)·mode를 쓴다. 실패하면 null이다.
    ObjectHandle AddBatcher(uint64 lead, uint64 tail, int64 mode) noexcept {
        auto actor = world->SpawnActor<Actor>();
        if (!actor) {
            return ObjectHandle{};
        }

        auto batcher = world->AddComponent(actor.Value(), BatcherType);
        if (!batcher) {
            return ObjectHandle{};
        }

        return (lead == 0 || WriteSoft(batcher.Value(), LeadId, lead)) &&
                       (tail == 0 || WriteSoft(batcher.Value(), TailId, tail)) &&
                       WriteInt(batcher.Value(), BatchModeId, mode)
                   ? batcher.Value()
                   : ObjectHandle{};
    }

    // Finder component를 붙이고 Start 전에 Path를 쓴다. 실패하면 null이다.
    ObjectHandle AddFinder(StringView path) noexcept {
        auto actor = world->SpawnActor<Actor>();
        if (!actor) {
            return ObjectHandle{};
        }

        auto finder = world->AddComponent(actor.Value(), FinderType);
        if (!finder) {
            return ObjectHandle{};
        }

        FieldValue value(env.allocator);
        value.kind = ValueKind::Utf8String;
        if (!value.string.TryAssign(path)) {
            return ObjectHandle{};
        }

        return Write(finder.Value(), FindPathId, value) ? finder.Value() : ObjectHandle{};
    }

    // Flooder component를 붙이고 Start 전에 Want·mode를 쓴다. 실패하면 null이다.
    ObjectHandle AddFlooder(uint64 package, int64 mode) noexcept {
        auto actor = world->SpawnActor<Actor>();
        if (!actor) {
            return ObjectHandle{};
        }

        auto flooder = world->AddComponent(actor.Value(), FlooderType);
        if (!flooder) {
            return ObjectHandle{};
        }

        return WriteSoft(flooder.Value(), FloodWantId, package) &&
                       WriteInt(flooder.Value(), FloodModeId, mode)
                   ? flooder.Value()
                   : ObjectHandle{};
    }

    // 경로 값이 package 에셋의 경로 없는 소프트 참조인지다(0이면 빈 참조).
    bool PathHolds(ObjectHandle object, const PropertyPath& path, uint64 package) noexcept {
        FieldValue value(env.allocator);
        if (auto read = PathRead(world->Objects(), world->Access(), object, path, value); !read) {
            return FailWith("read", ErrorCodeName(read.Error()));
        }

        const Guid expected = package == 0 ? Guid{} : asset_test::FixedId(package).value;
        if (value.kind != ValueKind::SoftObjectReference || value.guid != expected ||
            value.string.ByteCount() != 0) {
            return FailWith("asset", "differs");
        }

        return true;
    }

    bool StepsHold(ObjectHandle object, Span<const PathStep> steps, uint64 package) noexcept {
        return PathHolds(object, PropertyPath{steps}, package);
    }

    // 경로에 package 에셋(0이면 빈 참조, path가 있으면 그 하위 경로)의 소프트 참조를 쓴다.
    Result<void> PathWriteSoft(ObjectHandle object, const PropertyPath& path, uint64 package,
                               StringView objectPath = StringView()) noexcept {
        FieldValue value(env.allocator);
        value.kind = ValueKind::SoftObjectReference;
        value.guid = package == 0 ? Guid{} : asset_test::FixedId(package).value;
        if (auto assigned = value.string.TryAssign(objectPath); !assigned) {
            return assigned;
        }

        return PathWrite(world->Objects(), world->Access(), object, path, value);
    }

    Result<void> StepsWriteSoft(ObjectHandle object, Span<const PathStep> steps, uint64 package,
                                StringView objectPath = StringView()) noexcept {
        return PathWriteSoft(object, PropertyPath{steps}, package, objectPath);
    }

    // field 배열의 index 자리에 package 에셋을 끼운다(Details의 원소 더하기).
    Result<void> InsertSoft(ObjectHandle object, Guid field, uint32 index,
                            uint64 package) noexcept {
        FieldValue value(env.allocator);
        value.kind = ValueKind::SoftObjectReference;
        value.guid = asset_test::FixedId(package).value;
        const PathStep step{field, index, PathSelector::Index};
        return PathInsertElement(world->Objects(), world->Access(), object,
                                 PropertyPath{Span<const PathStep>(&step, 1)}, &value);
    }

    // type component를 새 Actor에 붙인다(Tick 없이 — Start는 돌지 않는다). 실패하면 null이다.
    ObjectHandle AddOnly(TypeId type) noexcept {
        auto actor = world->SpawnActor<Actor>();
        if (!actor) {
            return ObjectHandle{};
        }

        auto component = world->AddComponent(actor.Value(), type);
        return component ? component.Value() : ObjectHandle{};
    }

    // id 에셋을 엔진 티켓으로 로드해 상주시킨다(Sparks 밖 — 엔진 쓰기 시험의 준비).
    Result<LoadTicket> Preload(uint64 package) noexcept {
        AssetRequest request;
        request.id = asset_test::FixedId(package);
        auto ticket = scene.manager->RequestAsset(request);
        if (!ticket) {
            return ticket;
        }

        for (uint32 round = 0; round < MaxSettleRounds; ++round) {
            if (scene.manager->AcquireResidentLease(request.id)) {
                return ticket;
            }

            if (!Pump()) {
                return Result<LoadTicket>::Failure(ErrorCode::InvalidArgument);
            }
        }

        return Result<LoadTicket>::Failure(ErrorCode::NotReady);
    }

    // 요청 handle이 모두 놓일 때까지(Start가 끝남) Pump·Tick 쌍을 되풀이한다.
    bool SettleRequests() noexcept {
        for (uint32 round = 0; round < MaxSettleRounds; ++round) {
            if (bridge->RequestCount() == 0) {
                return true;
            }

            if (!Pump() || !Tick()) {
                return false;
            }
        }

        return bridge->RequestCount() == 0 ? true : FailWith("settle", "requests stay");
    }

    Result<FieldValue> Read(ObjectHandle object, Guid id) noexcept {
        FieldValue value(env.allocator);
        const PathStep step{id};
        if (auto read = PathRead(world->Objects(), world->Access(), object,
                                 PropertyPath{Span<const PathStep>(&step, 1)}, value);
            !read) {
            return Result<FieldValue>::Failure(read.Error());
        }

        return Result<FieldValue>::Success(Move(value));
    }

    int64 ReadInt(ObjectHandle object, Guid id) noexcept {
        auto read = Read(object, id);
        return read ? read.Value().signedInteger : -1;
    }

    bool IntIs(ObjectHandle object, Guid id, int64 expected) noexcept {
        const int64 actual = ReadInt(object, id);
        if (actual != expected) {
            char text[64];
            snprintf(text, sizeof(text), "actual %lld", static_cast<long long>(actual));
            return FailWith("int", StringView(text));
        }

        return true;
    }

    bool BoolIs(ObjectHandle object, Guid id, bool expected) noexcept {
        auto read = Read(object, id);
        if (!read) {
            return FailWith("read", ErrorCodeName(read.Error()));
        }

        return read.Value().boolean == expected ? true : FailWith("bool", "differs");
    }

    // 실수 필드 값이다(Sparks float는 f64 — 읽기 실패·다른 종류는 NaN 대신 -2.0으로 단언이
    // 어긋난다).
    double ReadFloat(ObjectHandle object, Guid id) noexcept {
        auto read = Read(object, id);
        return read && read.Value().kind == ValueKind::Float64 ? read.Value().float64 : -2.0;
    }

    bool FloatIs(ObjectHandle object, Guid id, double expected) noexcept {
        const double actual = ReadFloat(object, id);
        if (actual != expected) {
            char text[64];
            snprintf(text, sizeof(text), "actual %g", actual);
            return FailWith("float", StringView(text));
        }

        return true;
    }

    // Pump·Tick 쌍을 실수 필드가 expected가 될 때까지 되풀이한다(MaxSettleRounds 안).
    bool SettleFloat(ObjectHandle object, Guid id, double expected) noexcept {
        for (uint32 round = 0; round < MaxSettleRounds; ++round) {
            if (ReadFloat(object, id) == expected) {
                return true;
            }

            if (!Pump() || !Tick()) {
                return false;
            }
        }

        return FloatIs(object, id, expected);
    }

    // Pump·Tick 쌍을 counter가 expected가 될 때까지 되풀이한다(rounds 안 — 기다림 하나는 Tick
    // 하나에 재개되므로 차례로 기다리는 수만큼 더 준다).
    bool Settle(ObjectHandle loader, Guid counter, int64 expected,
                uint32 rounds = MaxSettleRounds) noexcept {
        for (uint32 round = 0; round < rounds; ++round) {
            if (ReadInt(loader, counter) == expected) {
                return true;
            }

            if (!Pump() || !Tick()) {
                return false;
            }
        }

        return IntIs(loader, counter, expected);
    }

    asset_test::AssetEnv env;
    test::script_assets::AssetScene scene;
    StringBuilder<SchemaBytes> schema;
    Compiled compiled;
    const sparks::BytecodeModule* module = nullptr;
    UniquePtr<ScriptAssetBridge> bridge;
    ScriptSession session;
    StringBuilder<256> reason;
    UniquePtr<World> world;
    bool prepared = false;
};

// string 키 하나의 Map 경로다(ScriptHostValueKindTests KeyPath와 같은 모양).
struct NameKeyPath {
    explicit NameKeyPath(Allocator& allocator) noexcept : wire(allocator) {
    }

    PropertyPath Of(Guid field, StringView name) noexcept {
        PathKeyValue key;
        key.kind = ValueKind::Utf8String;
        key.text = name;
        wire.Clear();
        if (!AppendPathKey(key, wire)) {
            platform::Fatal("test path key encoding failed");
        }

        step = PathStep{field, 0, PathSelector::Key};
        keyStep = PathKey{key.kind, wire.View()};
        return PropertyPath{Span<const PathStep>(&step, 1), Span<const PathKey>(&keyStep, 1)};
    }

    Array<uint8> wire;
    PathStep step{};
    PathKey keyStep{};
};

// fragment가 잡은 Warning 이상 기록에 있는지다. 없으면 잡은 기록을 찍는다(거부 사유가 바뀌었을 때
// 원인을 보이게).
bool LogHas(Logs& logs, StringView fragment) noexcept {
    if (logs.Contains(fragment)) {
        return true;
    }

    for (uint32 index = 0; index < CapturedWarnings.count; ++index) {
        printf("  captured: %s\n", CapturedWarnings.messages[index]);
    }

    return false;
}

} // namespace

// 로드 성공: 정지한 Start가 Pump 뒤 에셋 값을 받고, 에셋 표 칸 하나가 lease를 쥔다. 값을 쥔 정지
// frame이 있는 동안 회수가 칸을 남기고, 놓은 뒤 회수가 칸과 lease를 놓는다.
TEST(ScriptAssets_LoadKeepsAssetWhileHeld) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    const ObjectHandle loader = fixture.AddLoader(PackPackage, 0, true);
    REQUIRE(!loader.IsNull());

    REQUIRE(fixture.Tick());
    CHECK(fixture.bridge->RequestCount() == 1);
    REQUIRE(fixture.Settle(loader, LoadedId, 1));
    CHECK(fixture.bridge->AssetCount() == 1);
    REQUIRE(fixture.Pump());
    CHECK(fixture.scene.Leases(PackPackage) >=
          1); // 표 칸 lease(되풀이 로드의 티켓도 붙잡을 수 있다)

    // 정지 frame의 지역이 값을 쥔다 — 회수가 남긴다.
    REQUIRE(fixture.bridge->Collect());
    CHECK(fixture.bridge->AssetCount() == 1);

    REQUIRE(fixture.WriteBool(loader, HoldId, false));
    REQUIRE(fixture.SettleRequests());
    REQUIRE(fixture.bridge->Collect());
    CHECK(fixture.bridge->AssetCount() == 0);
    REQUIRE(fixture.Pump());
    CHECK(fixture.scene.Leases(PackPackage) == 0);
    CHECK(fixture.scene.Tickets() == 0);
    CHECK(fixture.IntIs(loader, FailedId, 0));
    CHECK(logs.Warnings() == 0);
}

// 같은 에셋을 두 번 로드하면 같은 값이다(에셋 표 칸 하나 — 같은 bit).
TEST(ScriptAssets_SameAssetIsSameValue) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    const ObjectHandle loader = fixture.AddLoader(PackPackage, 2, false);
    REQUIRE(!loader.IsNull());

    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Settle(loader, LoadedId, 2));
    CHECK(fixture.bridge->AssetCount() == 1);
    CHECK(logs.Warnings() == 0);
}

// 없는 에셋은 `Error.NotFound`이고 타입이 다른 에셋은 `Error.LoadFailed`다(둘 다 Warning — 조용한
// 대체 금지). 칸은 남지 않는다.
TEST(ScriptAssets_FailedLoadsReportErrors) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    const ObjectHandle missing = fixture.AddLoader(MissingPackage, 0, false);
    const ObjectHandle mismatched = fixture.AddLoader(EditablePackage, 0, false);
    REQUIRE(!missing.IsNull());
    REQUIRE(!mismatched.IsNull());

    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Settle(missing, MissingId, 1));
    REQUIRE(fixture.Settle(mismatched, FailedId, 1));
    CHECK(fixture.IntIs(missing, LoadedId, 0));
    CHECK(fixture.IntIs(mismatched, LoadedId, 0));
    CHECK(fixture.IntIs(mismatched, MissingId, 0));
    CHECK(fixture.bridge->AssetCount() == 0);
    REQUIRE(fixture.SettleRequests());
    REQUIRE(fixture.Pump());
    CHECK(fixture.scene.Leases(EditablePackage) == 0);
    CHECK(fixture.scene.Tickets() == 0);
    CHECK(logs.Contains("Sparks load of asset"));
    CHECK(logs.Warnings() == 2);
}

// 결과를 꺼내기 전에 요청 handle이 놓이면(Start 끝 — 진행 중) 관심을 놓는다: 요청 칸·티켓이 남지
// 않고, 늦게 온 취소 통지는 아무것도 하지 않는다. 기다린 Other 로드는 없는 에셋이다(Warning 하나).
TEST(ScriptAssets_ReleasedRequestDropsInterest) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    const ObjectHandle loader = fixture.AddLoader(PackPackage, 3, false);
    REQUIRE(!loader.IsNull());
    REQUIRE(fixture.WriteSoft(loader, OtherId, MissingPackage));

    REQUIRE(fixture.Tick());
    CHECK(fixture.BoolIs(loader, PendingId, true));
    CHECK(fixture.IntIs(loader, MissingId, 1));
    CHECK(fixture.bridge->RequestCount() == 0);
    for (uint32 round = 0; round < MaxSettleRounds; ++round) {
        REQUIRE(fixture.Pump());
    }

    CHECK(fixture.scene.Tickets() == 0);
    CHECK(fixture.scene.Leases(PackPackage) == 0);
    CHECK(fixture.bridge->AssetCount() == 0);
    CHECK(logs.Warnings() == 1);
}

// 프레임 끝 통지가 ScriptAssetCollectInterval 프레임마다 회수한다(공개 Collect를 부르지 않는다).
TEST(ScriptAssets_FrameEndCollects) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    const ObjectHandle loader = fixture.AddLoader(PackPackage, 0, false);
    REQUIRE(!loader.IsNull());

    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Settle(loader, LoadedId, 1));
    CHECK(fixture.bridge->AssetCount() == 1);
    REQUIRE(fixture.Ticks(ScriptAssetCollectInterval));
    CHECK(fixture.bridge->AssetCount() == 0);
    REQUIRE(fixture.Pump());
    CHECK(fixture.scene.Leases(PackPackage) == 0);
}

// runtime이 닫히면(World 끝 — session 닫기) 쥔 칸과 요청을 모두 놓는다.
TEST(ScriptAssets_ClosingReleasesEverything) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    const ObjectHandle loader = fixture.AddLoader(PackPackage, 0, true);
    REQUIRE(!loader.IsNull());

    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Settle(loader, LoadedId, 1));
    CHECK(fixture.bridge->AssetCount() == 1);
    CHECK(fixture.bridge->RequestCount() == 1);

    fixture.Retire();
    REQUIRE(fixture.session.Close());
    CHECK(fixture.bridge->AssetCount() == 0);
    CHECK(fixture.bridge->RequestCount() == 0);
    REQUIRE(fixture.Pump());
    CHECK(fixture.scene.Leases(PackPackage) == 0);
    CHECK(fixture.scene.Tickets() == 0);
}

// AssetManager가 없으면 `Soft.Load`를 쓰는 모듈의 링크가 실패한다(원인 사유).
TEST(ScriptAssets_LoadNeedsAssetManager) {
    Logs logs;
    Fixture fixture(Program, Manifest, false);
    REQUIRE(fixture.prepared);
    fixture.world = fixture.Make(1);
    REQUIRE(fixture.world);
    CHECK(!fixture.world->Initialize());
    CHECK(fixture.session.BoundWorld() == nullptr);
    CHECK(LogHas(logs, "no asset manager is given to the script asset bridge"));
}

// 타입 인자가 등록된 에셋 클래스가 아니면 bind가 거부한다.
TEST(ScriptAssets_LoadRejectsNonAssetType) {
    Logs logs;
    Fixture fixture(FakeProgram, FakeManifest);
    REQUIRE(fixture.prepared);
    fixture.world = fixture.Make(1);
    REQUIRE(fixture.world);
    CHECK(!fixture.world->Initialize());
    CHECK(LogHas(logs, "not a registered asset class"));
}

// EI4a2a 등록: 에셋 필드·배열 원소·Map 값·struct 멤버의 엔진 칸은 대상 ScriptPack의 소프트 참조다.
// VM이 둔 값의 엔진 읽기는 그 에셋 id이고, 필드가 쥔 동안 회수가 칸을 남기며 비우면 놓는다.
TEST(ScriptAssets_AssetFieldsReadAsAssetIds) {
    Logs logs;
    Fixture fixture(FieldProgram, FieldManifest);
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    {
        auto lease = fixture.env.types.Acquire(KeeperType);
        REQUIRE(lease);
        const auto field = [&](Guid id) noexcept -> const FieldSchema* {
            const usize index = lease.Value().FieldIndex(id);
            return index == TypeLease::NoField ? nullptr : &lease.Value().Schema().fields[index];
        };
        const TypeId pack = TypeIdOf<asset_fixture::ScriptPack>();
        REQUIRE(field(GotId) && field(ListId) && field(ByNameId));
        CHECK(field(GotId)->value.kind == ValueKind::SoftObjectReference);
        CHECK(field(GotId)->value.type == pack);
        CHECK(field(ListId)->element.kind == ValueKind::SoftObjectReference);
        CHECK(field(ListId)->element.type == pack);
        CHECK(field(ByNameId)->element.kind == ValueKind::SoftObjectReference);
        auto bag = fixture.env.types.AcquireValueType(BagType, TypeKind::Struct);
        REQUIRE(bag);
        const Span<const FieldSchema> members = bag.Value().Schema().fields;
        REQUIRE(members.Size() == 2);
        CHECK(members[0].value.kind == ValueKind::SoftObjectReference);
        CHECK(members[0].value.type == pack);
        CHECK(members[1].element.kind == ValueKind::SoftObjectReference);
    }

    const ObjectHandle keeper = fixture.AddKeeper(PackPackage);
    REQUIRE(!keeper.IsNull());
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Settle(keeper, SeenId, KeeperHoldsAll));
    CHECK(fixture.bridge->AssetCount() == 1);

    const PathStep got[] = {PathStep{GotId}};
    const PathStep list1[] = {PathStep{ListId, 1, PathSelector::Index}};
    const PathStep item[] = {PathStep{BoxId}, PathStep{ItemId}};
    const PathStep pool0[] = {PathStep{BoxId}, PathStep{PoolId, 0, PathSelector::Index}};
    NameKeyPath named(fixture.env.allocator);
    CHECK(fixture.StepsHold(keeper, got, PackPackage));
    CHECK(fixture.StepsHold(keeper, list1, PackPackage));
    CHECK(fixture.PathHolds(keeper, named.Of(ByNameId, "a"), PackPackage));
    CHECK(fixture.StepsHold(keeper, item, PackPackage));
    CHECK(fixture.StepsHold(keeper, pool0, PackPackage));

    // 필드가 쥔다 — 회수가 남긴다. 비우면 다음 회수가 칸과 lease를 놓는다.
    REQUIRE(fixture.SettleRequests());
    REQUIRE(fixture.bridge->Collect());
    CHECK(fixture.bridge->AssetCount() == 1);
    REQUIRE(fixture.WriteBool(keeper, DropId, true));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(keeper, SeenId, 0));
    CHECK(fixture.StepsHold(keeper, got, 0));
    CHECK(fixture.StepsHold(keeper, item, 0));
    REQUIRE(fixture.bridge->Collect());
    CHECK(fixture.bridge->AssetCount() == 0);
    REQUIRE(fixture.Pump());
    CHECK(fixture.scene.Leases(PackPackage) == 0);
    CHECK(logs.Warnings() == 0);
}

// 지연 표지(c-D2): `Soft<…>`만 담는 필드(단일·Optional·배열·Set·Map 값)와 struct 멤버는
// LazyLoad라 본문의 값이 Soft 의존이 된다. 에셋 `T` 필드, `T`와 섞인 Map, struct 필드 자체는
// Hard다.
TEST(ScriptAssets_SoftFieldsAreLazy) {
    Logs logs;
    Fixture fixture(LazyProgram, LazyManifest);
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    auto lease = fixture.env.types.Acquire(MarksType);
    REQUIRE(lease);
    const auto lazy = [&](Guid id) noexcept {
        const usize index = lease.Value().FieldIndex(id);
        return index != TypeLease::NoField &&
               HasFlag(lease.Value().Schema().fields[index].flags, FieldFlags::LazyLoad);
    };
    CHECK(lazy(MarksOneId));
    CHECK(lazy(MarksManyId));
    CHECK(lazy(MarksKeysId));
    CHECK(lazy(MarksByNameId));
    CHECK(!lazy(MarksMixedId));
    CHECK(!lazy(MarksHeldId));
    CHECK(!lazy(MarksBoxId));
    CHECK(lease.Value().FieldIndex(MarksMixedId) != TypeLease::NoField);
    CHECK(lease.Value().FieldIndex(MarksHeldId) != TypeLease::NoField);
    CHECK(lease.Value().FieldIndex(MarksBoxId) != TypeLease::NoField);

    auto pick = fixture.env.types.AcquireValueType(PickType, TypeKind::Struct);
    REQUIRE(pick);
    const Span<const FieldSchema> members = pick.Value().Schema().fields;
    REQUIRE(members.Size() == 2);
    CHECK(!HasFlag(members[0].flags, FieldFlags::LazyLoad));
    CHECK(HasFlag(members[1].flags, FieldFlags::LazyLoad));
    CHECK(logs.Warnings() == 0);
}

// 비 Optional `Soft<T>`(29.30절 c3-D3·D4): 필드와 struct 멤버는 Required·LazyLoad, `Asset(...)`
// 초기값은 레코드의 non-null Soft다. 초기값 없는 `@edit` 필드는 빈 참조로 읽힌다(c3-D1). 엔진의 빈
// 값 쓰기는 거부하고 값을 그대로 두며, 다른 에셋 쓰기는 VM이 본다.
TEST(ScriptAssets_RequiredSoftFields) {
    Logs logs;
    Fixture fixture(RequiredSoftProgram, RequiredSoftManifest);
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    auto lease = fixture.env.types.Acquire(HolderType);
    REQUIRE(lease);
    const auto flags = [&](Guid id) noexcept -> uint32 {
        const usize index = lease.Value().FieldIndex(id);
        return index == TypeLease::NoField ? 0u : lease.Value().Schema().fields[index].flags;
    };
    CHECK(HasFlag(flags(HolderFixedId), FieldFlags::Required));
    CHECK(HasFlag(flags(HolderFixedId), FieldFlags::LazyLoad));
    CHECK(HasFlag(flags(HolderPickId), FieldFlags::Required));
    CHECK(lease.Value().FieldIndex(HolderSeenId) != TypeLease::NoField);
    CHECK(!HasFlag(flags(HolderSeenId), FieldFlags::Required));

    auto slot = fixture.env.types.AcquireValueType(SlotType, TypeKind::Struct);
    REQUIRE(slot);
    const Span<const FieldSchema> members = slot.Value().Schema().fields;
    REQUIRE(members.Size() == 2);
    CHECK(HasFlag(members[0].flags, FieldFlags::Required));
    CHECK(HasFlag(members[0].flags, FieldFlags::LazyLoad));
    CHECK(!HasFlag(members[1].flags, FieldFlags::Required));

    // 레코드: `Asset(...)` 초기값 둘(필드, struct 멤버)이 non-null Soft다(Pick은 null).
    auto defaults = AcquireClassDefaults(lease.Value(), fixture.env.allocator);
    REQUIRE(defaults);
    const Span<const ClassDefaultsSoftReference> soft =
        defaults.Value()->SoftReferences(ClassDefaultsConfiguration::Editor);
    REQUIRE(soft.Size() == 2);
    CHECK(soft[0].asset.value == asset_test::FixedId(PackPackage).value);
    REQUIRE(soft[0].FieldIds().Size() == 1);
    CHECK(soft[0].FieldIds()[0] == HolderFixedId);
    CHECK(soft[1].asset.value == asset_test::FixedId(PackPackage).value);
    REQUIRE(soft[1].FieldIds().Size() == 2);
    CHECK(soft[1].FieldIds()[0] == HolderEntryId);
    CHECK(soft[1].FieldIds()[1] == SlotItemId);

    auto actor = fixture.world->SpawnActor<Actor>();
    REQUIRE(actor);
    auto holder = fixture.world->AddComponent(actor.Value(), HolderType);
    REQUIRE(holder);
    const PathStep fixed[] = {PathStep{HolderFixedId}};
    const PathStep pick[] = {PathStep{HolderPickId}};
    const PathStep item[] = {PathStep{HolderEntryId}, PathStep{SlotItemId}};
    CHECK(fixture.StepsHold(holder.Value(), fixed, PackPackage));
    CHECK(fixture.StepsHold(holder.Value(), pick, 0));
    CHECK(fixture.StepsHold(holder.Value(), item, PackPackage));

    // 빈 값 쓰기는 거부하고 값을 그대로 둔다(필드·struct 멤버).
    auto refused = fixture.StepsWriteSoft(holder.Value(), fixed, 0);
    REQUIRE(!refused);
    CHECK(refused.Error() == ErrorCode::InvalidArgument);
    CHECK(LogHas(logs, "is a required Soft field; an empty soft reference cannot be written"));
    CHECK(fixture.StepsHold(holder.Value(), fixed, PackPackage));
    auto memberRefused = fixture.StepsWriteSoft(holder.Value(), item, 0);
    REQUIRE(!memberRefused);
    CHECK(memberRefused.Error() == ErrorCode::InvalidArgument);
    CHECK(fixture.StepsHold(holder.Value(), item, PackPackage));

    // 다른 에셋 쓰기는 VM이 본다(Start가 Pick과 Entry.Item을 비교한다).
    REQUIRE(fixture.StepsWriteSoft(holder.Value(), pick, SparePackage));
    REQUIRE(fixture.StepsWriteSoft(holder.Value(), item, SparePackage));
    CHECK(fixture.StepsHold(holder.Value(), pick, SparePackage));
    CHECK(fixture.StepsHold(holder.Value(), item, SparePackage));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(holder.Value(), HolderSeenId, 1));
}

// 엔진 쓰기는 상주 에셋을 받는다(a2-D4): 이미 에셋 표에 있으면 그 칸(같은 값), 없으면 상주 lease로
// 새 칸이다. 엔진이 쓴 값은 필드에 있는 동안 회수가 남긴다. `T?` 자리의 빈 참조는 없음이다.
TEST(ScriptAssets_EngineWritesResidentAssets) {
    Logs logs;
    Fixture fixture(FieldProgram, FieldManifest);
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    const ObjectHandle loader = fixture.AddKeeper(PackPackage);
    const ObjectHandle other = fixture.AddKeeper(0);
    REQUIRE(!loader.IsNull());
    REQUIRE(!other.IsNull());
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Settle(loader, SeenId, KeeperHoldsAll));
    REQUIRE(fixture.SettleRequests());
    CHECK(fixture.bridge->AssetCount() == 1);

    // 이미 있는 칸: 같은 에셋은 같은 칸이다(칸 수 그대로).
    const PathStep got[] = {PathStep{GotId}};
    const PathStep item[] = {PathStep{BoxId}, PathStep{ItemId}};
    const PathStep list0[] = {PathStep{ListId, 0, PathSelector::Index}};
    REQUIRE(fixture.StepsWriteSoft(other, got, PackPackage));
    REQUIRE(fixture.StepsWriteSoft(other, item, PackPackage));
    REQUIRE(fixture.StepsWriteSoft(loader, list0, PackPackage));
    CHECK(fixture.bridge->AssetCount() == 1);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(other, SeenId, 2));
    CHECK(fixture.StepsHold(other, got, PackPackage));

    // loader가 모두 비워도 other가 쥔다 — 회수가 남긴다.
    REQUIRE(fixture.WriteBool(loader, DropId, true));
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.bridge->Collect());
    CHECK(fixture.bridge->AssetCount() == 1);
    REQUIRE(fixture.Pump());
    CHECK(fixture.scene.Leases(PackPackage) >= 1);

    // `T?` 자리의 빈 참조는 없음이다. 모두 비우면 회수가 놓는다.
    REQUIRE(fixture.StepsWriteSoft(other, got, 0));
    REQUIRE(fixture.StepsWriteSoft(other, item, 0));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(other, SeenId, 0));
    REQUIRE(fixture.bridge->Collect());
    CHECK(fixture.bridge->AssetCount() == 0);
    REQUIRE(fixture.Pump());
    CHECK(fixture.scene.Leases(PackPackage) == 0);

    // 새 칸: Sparks 밖에서 상주시킨 에셋은 엔진 쓰기가 lease로 받는다(티켓을 놓아도 칸이 쥔다).
    {
        auto ticket = fixture.Preload(PackPackage);
        REQUIRE(ticket);
        REQUIRE(fixture.StepsWriteSoft(other, got, PackPackage));
        CHECK(fixture.bridge->AssetCount() == 1);
    }

    REQUIRE(fixture.Pump());
    CHECK(fixture.scene.Leases(PackPackage) >= 1);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(other, SeenId, 1));
    CHECK(logs.Warnings() == 0);
}

// 엔진 쓰기 거부(a2-D4·D5): 상주가 아닌 에셋, 매니페스트에 없는 에셋, 타입이 다른 상주 에셋, 하위
// 경로가 있는 참조, 필수 자리(배열 원소)의 빈 참조. 거부된 쓰기는 값을 바꾸지 않고 원인을 남긴다.
TEST(ScriptAssets_EngineWriteRefusals) {
    Logs logs;
    Fixture fixture(FieldProgram, FieldManifest);
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    const ObjectHandle keeper = fixture.AddKeeper(0);
    REQUIRE(!keeper.IsNull());
    REQUIRE(fixture.Tick());

    const PathStep got[] = {PathStep{GotId}};
    const PathStep item[] = {PathStep{BoxId}, PathStep{ItemId}};
    auto resident = fixture.StepsWriteSoft(keeper, got, PackPackage);
    CHECK(!resident);
    CHECK(LogHas(logs, "the asset is not resident; load it first"));
    auto missing = fixture.StepsWriteSoft(keeper, item, MissingPackage);
    CHECK(!missing);
    CHECK(LogHas(logs, "the asset is not in the cooked manifest"));

    {
        auto ticket = fixture.Preload(EditablePackage);
        REQUIRE(ticket);
        auto mismatched = fixture.StepsWriteSoft(keeper, got, EditablePackage);
        CHECK(!mismatched);
        CHECK(LogHas(logs, "the asset is not of the value's type"));
    }

    auto pathed = fixture.StepsWriteSoft(keeper, got, PackPackage, "Inner");
    CHECK(!pathed);
    CHECK(fixture.bridge->AssetCount() == 0);
    CHECK(fixture.StepsHold(keeper, got, 0));
    CHECK(fixture.StepsHold(keeper, item, 0));

    // 필수 자리: List를 채운 뒤 원소에 빈 참조를 쓰면 거부한다.
    const ObjectHandle loader = fixture.AddKeeper(PackPackage);
    REQUIRE(!loader.IsNull());
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Settle(loader, SeenId, KeeperHoldsAll));
    const PathStep list0[] = {PathStep{ListId, 0, PathSelector::Index}};
    auto empty = fixture.StepsWriteSoft(loader, list0, 0);
    CHECK(!empty);
    CHECK(LogHas(logs, "is empty, but the Sparks value is not optional"));
    CHECK(fixture.StepsHold(loader, list0, PackPackage));
}

// 에셋 클래스를 객체 참조로 받는 엔진 함수·필드를 쓰는 모듈은 링크가 거부한다(a2b-D1 — 사유에
// Soft를 안내). 같은 에셋을 Soft로 받는 함수는 링크된다.
TEST(ScriptAssets_AssetObjectReferenceMembersAreRejected) {
    const StringView refused[] = {TakesProgram, HeldProgram};
    for (const StringView program : refused) {
        Logs logs;
        Fixture fixture(program, UserManifest, true, UserSchemaText);
        REQUIRE(fixture.prepared);
        fixture.world = fixture.Make(1);
        REQUIRE(fixture.world);
        CHECK(!fixture.world->Initialize());
        CHECK(LogHas(logs, "refers to an asset class by object reference"));
    }

    Logs logs;
    Fixture fixture(SoftProgram, UserManifest, true, UserSchemaText);
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    CHECK(logs.Warnings() == 0);
}

// 에셋 값 Set 원소는 컴파일러가 거부한다(a2-D6 — 같음 비교가 없다. runtime 등록 거부는 같은 규칙의
// 방어다).
TEST(ScriptAssets_AssetKeysAreRejected) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterScriptWorldTypes(env.modules));
    StringBuilder<SchemaBytes> schema(env.allocator);
    REQUIRE(ExpandSchema(env.types, Span<const NamedTypeId>(), SchemaText, schema));
    Compiled compiled(env.allocator);
    CHECK(compiled.Build(schema.View(), KeyProgram, "Main.spark", KeyManifest, PlainPackage) ==
          nullptr);
    CHECK(compiled.FirstDiagnostic().Contains("cannot be a set element"));
}

// EI4a3a LoadAll: 결과 배열은 목록 순서의 에셋 값이다. Progress는 요청 직후 0, 끝난 뒤 1이다.
// 필드가 배열을 쥔 동안 회수가 두 칸을 남기고, 요청이 놓이면 티켓이 남지 않는다.
TEST(ScriptAssets_LoadAllKeepsListOrder) {
    Logs logs;
    Fixture fixture(BatchProgram, BatchManifest);
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    const ObjectHandle batcher = fixture.AddBatcher(SparePackage, PackPackage, BatchAwait);
    REQUIRE(!batcher.IsNull());

    REQUIRE(fixture.Tick());
    CHECK(fixture.FloatIs(batcher, BeforeId, 0.0));
    REQUIRE(fixture.Settle(batcher, CountId, 2));
    CHECK(fixture.FloatIs(batcher, AfterId, 1.0));
    const PathStep got0[] = {PathStep{BatchGotId, 0, PathSelector::Index}};
    const PathStep got1[] = {PathStep{BatchGotId, 1, PathSelector::Index}};
    CHECK(fixture.StepsHold(batcher, got0, SparePackage));
    CHECK(fixture.StepsHold(batcher, got1, PackPackage));
    CHECK(fixture.bridge->AssetCount() == 2);

    REQUIRE(fixture.SettleRequests());
    REQUIRE(fixture.bridge->Collect());
    CHECK(fixture.bridge->AssetCount() == 2);
    REQUIRE(fixture.Pump());
    CHECK(fixture.scene.Tickets() == 0);
    CHECK(fixture.scene.Leases(PackPackage) >= 1);
    CHECK(fixture.scene.Leases(SparePackage) >= 1);
    CHECK(logs.Warnings() == 0);
}

// 같은 에셋이 두 번 있으면 두 원소가 같은 값이다(에셋 표 칸 하나 — a3a-D2).
TEST(ScriptAssets_LoadAllSameAssetSharesValue) {
    Logs logs;
    Fixture fixture(BatchProgram, BatchManifest);
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    const ObjectHandle batcher = fixture.AddBatcher(PackPackage, PackPackage, BatchAwait);
    REQUIRE(!batcher.IsNull());

    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Settle(batcher, CountId, 2));
    CHECK(fixture.bridge->AssetCount() == 1);
    CHECK(logs.Warnings() == 0);
}

// 첫 실패가 요청 전체의 결과다: 없는 에셋은 `Error.NotFound`, 타입이 다른 에셋은
// `Error.LoadFailed`. 실패는 원소 위치를 담은 Warning을 남기고 나머지 로드를 놓는다(티켓이 남지
// 않는다). 먼저 끝난 원소의 칸은 쥔 값이 없어 회수가 놓는다.
TEST(ScriptAssets_LoadAllFailsAtFirstError) {
    Logs logs;
    Fixture fixture(BatchProgram, BatchManifest);
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    const ObjectHandle missing = fixture.AddBatcher(MissingPackage, PackPackage, BatchAwait);
    const ObjectHandle mismatched = fixture.AddBatcher(PackPackage, EditablePackage, BatchAwait);
    REQUIRE(!missing.IsNull());
    REQUIRE(!mismatched.IsNull());

    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Settle(missing, BatchMissingId, 1));
    REQUIRE(fixture.Settle(mismatched, BatchFailedId, 1));
    CHECK(fixture.IntIs(missing, CountId, -1));
    CHECK(fixture.IntIs(mismatched, CountId, -1));
    CHECK(fixture.IntIs(mismatched, BatchMissingId, 0));
    REQUIRE(fixture.SettleRequests());
    REQUIRE(fixture.bridge->Collect());
    CHECK(fixture.bridge->AssetCount() == 0);
    REQUIRE(fixture.Pump());
    CHECK(fixture.scene.Tickets() == 0);
    CHECK(fixture.scene.Leases(PackPackage) == 0);
    CHECK(fixture.scene.Leases(EditablePackage) == 0);
    CHECK(LogHas(logs, "Sparks LoadAll failed at element 0 of 2"));
    CHECK(LogHas(logs, "Sparks LoadAll failed at element 1 of 2"));
    CHECK(logs.Warnings() == 2);
}

// 빈 목록은 곧바로 빈 배열로 성공한다(Progress는 처음부터 1 — a3a-D3).
TEST(ScriptAssets_LoadAllEmptyListSucceeds) {
    Logs logs;
    Fixture fixture(BatchProgram, BatchManifest);
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    const ObjectHandle batcher = fixture.AddBatcher(0, 0, BatchAwait);
    REQUIRE(!batcher.IsNull());

    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Settle(batcher, CountId, 0));
    CHECK(fixture.FloatIs(batcher, BeforeId, 1.0));
    CHECK(fixture.FloatIs(batcher, AfterId, 1.0));
    CHECK(fixture.bridge->AssetCount() == 0);
    CHECK(logs.Warnings() == 0);
}

// 진행 중 Progress는 끝난 원소의 비율이다: Lead는 상주(엔진 티켓)라 곧 끝나고 Tail은 worker가
// 붙잡은 동안 남는다 — 0.5. worker를 풀면 요청이 끝난다.
TEST(ScriptAssets_LoadAllReportsProgress) {
    Logs logs;
    Fixture fixture(BatchProgram, BatchManifest);
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    auto ticket = fixture.Preload(PackPackage);
    REQUIRE(ticket);
    fixture.scene.worker.hold = true;
    const ObjectHandle batcher = fixture.AddBatcher(PackPackage, SparePackage, BatchProgress);
    REQUIRE(!batcher.IsNull());

    REQUIRE(fixture.Tick());
    CHECK(fixture.FloatIs(batcher, BeforeId, 0.0));
    REQUIRE(fixture.SettleFloat(batcher, MiddleId, 0.5));
    CHECK(fixture.IntIs(batcher, CountId, -1));

    fixture.scene.worker.hold = false;
    fixture.scene.worker.RunAll();
    REQUIRE(fixture.Settle(batcher, CountId, 2));
    CHECK(fixture.FloatIs(batcher, AfterId, 1.0));
    CHECK(logs.Warnings() == 0);
}

// 결과를 기다리지 않고 요청 handle이 놓이면 모든 원소의 관심을 놓는다(요청 칸·티켓·칸이 남지
// 않는다).
TEST(ScriptAssets_LoadAllAbandonDropsTickets) {
    Logs logs;
    Fixture fixture(BatchProgram, BatchManifest);
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    fixture.scene.worker.hold = true;
    const ObjectHandle batcher = fixture.AddBatcher(PackPackage, SparePackage, BatchAbandon);
    REQUIRE(!batcher.IsNull());

    REQUIRE(fixture.Tick());
    CHECK(fixture.BoolIs(batcher, BatchPendingId, true));
    CHECK(fixture.bridge->RequestCount() == 0);
    fixture.scene.worker.hold = false;
    fixture.scene.worker.RunAll();
    for (uint32 round = 0; round < MaxSettleRounds; ++round) {
        REQUIRE(fixture.Pump());
    }

    CHECK(fixture.scene.Tickets() == 0);
    CHECK(fixture.scene.Leases(PackPackage) == 0);
    CHECK(fixture.scene.Leases(SparePackage) == 0);
    CHECK(fixture.bridge->AssetCount() == 0);
    CHECK(logs.Warnings() == 0);
}

// AssetManager가 없으면 `Assets.LoadAll`을 쓰는 모듈의 링크가 실패한다(`LoadRequest.Progress`는
// ScriptHost 내장이라 AssetManager와 관계없이 링크된다).
TEST(ScriptAssets_LoadAllNeedsAssetManager) {
    Logs logs;
    Fixture fixture(BatchProgram, BatchManifest, false);
    REQUIRE(fixture.prepared);
    fixture.world = fixture.Make(1);
    REQUIRE(fixture.world);
    CHECK(!fixture.world->Initialize());
    CHECK(fixture.session.BoundWorld() == nullptr);
    CHECK(LogHas(logs, "no asset manager is given to the script asset bridge"));
}

// EI4a3b admission: instance의 진행 중 요청이 상한이면 다음 요청은 대기열에서 기다리고 엔진에
// 나가지 않는다(티켓 수). 다른 instance는 막히지 않는다. 진행 중 요청이 끝나면(Pump 안 완료) 대기
// 요청이 나가 모두 끝난다.
TEST(ScriptAssets_LoadAdmissionQueuesPastLimit) {
    Logs logs;
    const FloodProgram program;
    Fixture fixture(program.View(), FloodManifest);
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    fixture.scene.worker.hold = true;
    const ObjectHandle flooder = fixture.AddFlooder(PackPackage, FloodAll);
    const ObjectHandle other = fixture.AddFlooder(SparePackage, FloodSingle);
    REQUIRE(!flooder.IsNull());
    REQUIRE(!other.IsNull());

    REQUIRE(fixture.Tick());
    CHECK(fixture.bridge->QueuedCount() == 1);
    CHECK(fixture.bridge->RequestCount() == ScriptAssetMaxLoadsPerInstance + 2);
    CHECK(fixture.scene.Tickets() == ScriptAssetMaxLoadsPerInstance + 1);

    fixture.scene.worker.hold = false;
    fixture.scene.worker.RunAll();
    REQUIRE(fixture.Settle(flooder, FloodDoneId, int64(ScriptAssetMaxLoadsPerInstance) + 1,
                           ScriptAssetMaxLoadsPerInstance + MaxSettleRounds));
    REQUIRE(fixture.Settle(other, FloodDoneId, 1));
    CHECK(fixture.bridge->QueuedCount() == 0);
    REQUIRE(fixture.SettleRequests());
    REQUIRE(fixture.Pump());
    CHECK(fixture.scene.Tickets() == 0);
    CHECK(logs.Warnings() == 0);
}

// 진행 중 요청을 놓아 빈 자리는 놓을 때가 아니라 프레임 끝 통지가 채운다(같은 Tick 안): 대기 요청이
// 나가고 끝난다.
TEST(ScriptAssets_LoadAdmissionFillsReleasedSlotsAtFrameEnd) {
    Logs logs;
    const FloodProgram program;
    Fixture fixture(program.View(), FloodManifest);
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    fixture.scene.worker.hold = true;
    const ObjectHandle flooder = fixture.AddFlooder(PackPackage, FloodBreak);
    REQUIRE(!flooder.IsNull());

    REQUIRE(fixture.Tick());
    CHECK(fixture.bridge->QueuedCount() == 0);
    CHECK(fixture.bridge->RequestCount() == 1);
    REQUIRE(fixture.Pump());
    CHECK(fixture.scene.Tickets() == 1);

    fixture.scene.worker.hold = false;
    fixture.scene.worker.RunAll();
    REQUIRE(fixture.Settle(flooder, FloodDoneId, 1));
    REQUIRE(fixture.SettleRequests());
    CHECK(logs.Warnings() == 0);
}

// 대기열에서 놓인 요청은 엔진에 나가지 않는다(대기열·진행 수가 비고 티켓이 남지 않는다).
TEST(ScriptAssets_LoadAdmissionDropsReleasedQueuedLoads) {
    Logs logs;
    const FloodProgram program;
    Fixture fixture(program.View(), FloodManifest);
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    fixture.scene.worker.hold = true;
    const ObjectHandle flooder = fixture.AddFlooder(PackPackage, FloodReturn);
    REQUIRE(!flooder.IsNull());

    REQUIRE(fixture.Tick());
    CHECK(fixture.bridge->QueuedCount() == 0);
    CHECK(fixture.bridge->RequestCount() == 0);
    fixture.scene.worker.hold = false;
    fixture.scene.worker.RunAll();
    for (uint32 round = 0; round < MaxSettleRounds; ++round) {
        REQUIRE(fixture.Pump());
    }

    CHECK(fixture.scene.Tickets() == 0);
    CHECK(fixture.scene.Leases(PackPackage) == 0);
    CHECK(fixture.IntIs(flooder, FloodDoneId, 0));
    CHECK(logs.Warnings() == 0);
}

// EI4a3c1 `Assets.Find<T>`: 매니페스트 경로 힌트(caseless)로 찾은 T 파생 에셋의 Soft 값이다(로드는
// `.Load()`로). 없는 경로·타입이 다른 에셋은 null이다(조회의 정상 결과 — Warning 없음).
TEST(ScriptAssets_FindLooksUpCookedPaths) {
    Logs logs;
    Fixture fixture(FindProgram, FindManifest);
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    const ObjectHandle exact = fixture.AddFinder("/Game/P1");
    const ObjectHandle caseless = fixture.AddFinder("/game/p3");
    const ObjectHandle mismatched = fixture.AddFinder("/Game/P2");
    const ObjectHandle missing = fixture.AddFinder("/Game/Nowhere");
    REQUIRE(!exact.IsNull());
    REQUIRE(!caseless.IsNull());
    REQUIRE(!mismatched.IsNull());
    REQUIRE(!missing.IsNull());

    REQUIRE(fixture.Tick());
    CHECK(fixture.BoolIs(exact, FoundId, true));
    CHECK(fixture.BoolIs(caseless, FoundId, true));
    CHECK(fixture.BoolIs(mismatched, FoundId, false));
    CHECK(fixture.BoolIs(missing, FoundId, false));
    REQUIRE(fixture.Settle(exact, FindLoadedId, 1));
    REQUIRE(fixture.Settle(caseless, FindLoadedId, 1));
    CHECK(fixture.bridge->AssetCount() == 2);
    CHECK(logs.Warnings() == 0);
}

// 경로 규칙을 어긴 경로는 null과 Warning이다(조용한 대체 금지).
TEST(ScriptAssets_FindWarnsOnBadPaths) {
    Logs logs;
    Fixture fixture(FindProgram, FindManifest);
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    const ObjectHandle finder = fixture.AddFinder("Game/P1");
    REQUIRE(!finder.IsNull());

    REQUIRE(fixture.Tick());
    CHECK(fixture.BoolIs(finder, FoundId, false));
    CHECK(LogHas(logs, "which breaks the asset path rules"));
    CHECK(logs.Warnings() == 1);
}

// AssetManager가 없으면 `Assets.Find`를 쓰는 모듈의 링크가 실패한다.
TEST(ScriptAssets_FindNeedsAssetManager) {
    Logs logs;
    Fixture fixture(FindProgram, FindManifest, false);
    REQUIRE(fixture.prepared);
    fixture.world = fixture.Make(1);
    REQUIRE(fixture.world);
    CHECK(!fixture.world->Initialize());
    CHECK(LogHas(logs, "no asset manager is given to the script asset bridge"));
}

// EI4a3c2 Soft 리터럴: 필드 기본값과 지역의 `Asset(...)`은 링크 때 경로로 묶은 Soft 값이다(엔진
// 읽기는 그 에셋 id, caseless 경로). 두 값 모두 로드된다.
TEST(ScriptAssets_SoftLiteralBindsCookedPaths) {
    Logs logs;
    Fixture fixture(LiteralProgram, LiteralManifest);
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    auto actor = fixture.world->SpawnActor<Actor>();
    REQUIRE(actor);
    auto pointer = fixture.world->AddComponent(actor.Value(), PointerType);
    REQUIRE(pointer);

    const PathStep fixed[] = {PathStep{FixedId}};
    CHECK(fixture.StepsHold(pointer.Value(), fixed, PackPackage));
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Settle(pointer.Value(), PointerLoadedId, 2));
    CHECK(fixture.bridge->AssetCount() == 2);
    CHECK(logs.Warnings() == 0);
}

// 링크가 거부하는 리터럴과 사유: 없는 경로, 타입이 다른 에셋, 경로 규칙 위반(Soft·하드 자리 —
// 29.32절 c4-D2). AssetManager가 없으면 Soft·하드 리터럴 모두 거부한다.
TEST(ScriptAssets_AssetLiteralRefusals) {
    struct Case {
        StringView program;
        StringView reason;
    };
    const Case cases[] = {
        {MissingLiteralProgram, "no asset has the path '/Game/Nowhere'"},
        {MismatchedLiteralProgram, "the asset at path '/Game/P2' is not of the literal's type"},
        {BadPathLiteralProgram, "the path 'Game/P1' breaks the asset path rules"},
        {HardMissingLiteralProgram, "no asset has the path '/Game/Nowhere'"},
        {HardMismatchedLiteralProgram, "the asset at path '/Game/P2' is not of the literal's type"},
    };
    for (const Case& refused : cases) {
        Logs logs;
        Fixture fixture(refused.program, LiteralManifest);
        REQUIRE(fixture.prepared);
        fixture.world = fixture.Make(1);
        REQUIRE(fixture.world);
        CHECK(!fixture.world->Initialize());
        CHECK(LogHas(logs, refused.reason));
    }

    const StringView withoutManager[] = {LiteralProgram, HardLiteralProgram};
    for (const StringView program : withoutManager) {
        Logs logs;
        Fixture fixture(program, LiteralManifest, false);
        REQUIRE(fixture.prepared);
        fixture.world = fixture.Make(1);
        REQUIRE(fixture.world);
        CHECK(!fixture.world->Initialize());
        CHECK(LogHas(logs, "no asset manager is given to the script asset bridge"));
    }
}

// 하드 리터럴 칸(29.32절 c4-D3·D4·D6): 캡처가 만든 칸은 미해석(lease 없음)이고 instance가 없어도
// 회수 뒤 남는다. 필드 초기값과 본문의 같은 리터럴은 같은 칸이고 엔진 읽기는 그 id다. 엔진 쓰기는
// 상주를 요구하고 상주면 그 칸을 해석한다. instance가 값을 놓으면 회수가 lease만 놓는다.
TEST(ScriptAssets_HardLiteralSlots) {
    Logs logs;
    Fixture fixture(HardSlotProgram, HardSlotManifest);
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    CHECK(fixture.bridge->AssetCount() == 1);
    CHECK(fixture.scene.Leases(PackPackage) == 0);
    REQUIRE(fixture.bridge->Collect());
    CHECK(fixture.bridge->AssetCount() == 1);

    auto actor = fixture.world->SpawnActor<Actor>();
    REQUIRE(actor);
    auto hard = fixture.world->AddComponent(actor.Value(), HardType);
    REQUIRE(hard);
    const PathStep fixed[] = {PathStep{HardFixedId}};
    CHECK(fixture.StepsHold(hard.Value(), fixed, PackPackage));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(hard.Value(), HardSameId, 1));
    CHECK(fixture.StepsHold(hard.Value(), fixed, PackPackage));
    CHECK(fixture.bridge->AssetCount() == 1);
    CHECK(fixture.scene.Leases(PackPackage) == 0);

    // 상주가 아닌 에셋의 엔진 쓰기는 거부한다(값 유지).
    CHECK(!fixture.StepsWriteSoft(hard.Value(), fixed, PackPackage));
    CHECK(fixture.StepsHold(hard.Value(), fixed, PackPackage));

    // 상주면 같은 칸을 해석한다(칸 수 그대로, lease 하나 더).
    auto ticket = fixture.Preload(PackPackage);
    REQUIRE(ticket);
    REQUIRE(fixture.Pump()); // Preload의 확인 lease를 놓는다
    const uint32 base = fixture.scene.Leases(PackPackage);
    REQUIRE(fixture.StepsWriteSoft(hard.Value(), fixed, PackPackage));
    CHECK(fixture.bridge->AssetCount() == 1);
    CHECK(fixture.scene.Leases(PackPackage) == base + 1);

    // instance가 값을 놓으면 캡처만 가리킨다 — 칸은 남고 lease는 놓인다.
    REQUIRE(fixture.StepsWriteSoft(hard.Value(), fixed, 0));
    CHECK(fixture.StepsHold(hard.Value(), fixed, 0));
    REQUIRE(fixture.bridge->Collect());
    CHECK(fixture.bridge->AssetCount() == 1);
    REQUIRE(fixture.Pump());
    CHECK(fixture.scene.Leases(PackPackage) == base);
}

// 언어별 판(29.38절 c6-D1): SetAssetCulture(ko) 뒤 P1의 Load 결과 lease는 판(P3)이지만 칸 키는
// 원본이라, hard 리터럴 칸(원본 P1)과 한 칸이다. 판 단위만 상주하고 원본은 로드되지 않는다.
TEST(ScriptAssets_LocalizedVariantKeepsSourceSlot) {
    Logs logs;
    Fixture fixture(VariantProgram, VariantManifest, true, SchemaText, WithVariant);
    REQUIRE(fixture.prepared);
    auto culture = CultureTag::Parse(VariantCulture);
    REQUIRE(culture);
    REQUIRE(fixture.scene.manager->SetAssetCulture(culture.Value()));
    REQUIRE(fixture.Start());
    CHECK(fixture.bridge->AssetCount() == 1);

    auto actor = fixture.world->SpawnActor<Actor>();
    REQUIRE(actor);
    auto swap = fixture.world->AddComponent(actor.Value(), SwapType);
    REQUIRE(swap);
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Settle(swap.Value(), SwapLoadedId, 1));
    CHECK(fixture.bridge->AssetCount() == 1);
    CHECK(fixture.scene.Leases(SparePackage) >= 1);
    CHECK(fixture.scene.Leases(PackPackage) == 0);
    // 엔진이 읽는 값은 원본 id다(저장 값이 언어와 무관하다).
    const PathStep fixed[] = {PathStep{SwapFixedId}};
    CHECK(fixture.StepsHold(swap.Value(), fixed, PackPackage));
    // 엔진이 판 id를 써도 같은 칸이다.
    REQUIRE(fixture.StepsWriteSoft(swap.Value(), fixed, SparePackage));
    CHECK(fixture.bridge->AssetCount() == 1);
    CHECK(fixture.StepsHold(swap.Value(), fixed, PackPackage));
    CHECK(logs.Warnings() == 0);
}

// 언어를 바꾼 뒤의 Load(29.38절 c6-D2): ko 판을 쥔 칸이 있어도 원문 언어로 바꾼 뒤의 Load는 원본을
// 받고 칸의 lease가 원본으로 바뀐다(옛 판 lease는 놓인다 — 칸은 하나 그대로).
TEST(ScriptAssets_LocalizedVariantFollowsCultureChange) {
    Logs logs;
    Fixture fixture(VariantProgram, VariantManifest, true, SchemaText, WithVariant);
    REQUIRE(fixture.prepared);
    auto culture = CultureTag::Parse(VariantCulture);
    REQUIRE(culture);
    REQUIRE(fixture.scene.manager->SetAssetCulture(culture.Value()));
    REQUIRE(fixture.Start());

    auto actor = fixture.world->SpawnActor<Actor>();
    REQUIRE(actor);
    auto first = fixture.world->AddComponent(actor.Value(), SwapType);
    REQUIRE(first);
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Settle(first.Value(), SwapLoadedId, 1));
    REQUIRE(fixture.scene.Leases(PackPackage) == 0);

    auto source = CultureTag::Parse(SourceCulture);
    REQUIRE(source);
    REQUIRE(fixture.scene.manager->SetAssetCulture(source.Value()));
    auto second = fixture.world->AddComponent(actor.Value(), SwapType);
    REQUIRE(second);
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Settle(second.Value(), SwapLoadedId, 1));
    CHECK(fixture.bridge->AssetCount() == 1);
    CHECK(fixture.scene.Leases(PackPackage) >= 1);
    const PathStep fixed[] = {PathStep{SwapFixedId}};
    CHECK(fixture.StepsHold(first.Value(), fixed, PackPackage));
    CHECK(fixture.StepsHold(second.Value(), fixed, PackPackage));
    CHECK(logs.Warnings() == 0);
}

// 편집 모드의 엔진 쓰기(51장 ea-D3): AssetManager 없이 상주하지 않은 에셋을 필드·struct 멤버·배열
// 원소가 받고 엔진 읽기가 그 id다. 타입이 다르거나 조회가 실패하면 거부하고 값이 그대로다. 색인에
// 없는 에셋은 Warning 뒤 유지한다. 빈 참조는 `T?`에서 없음, 배열 원소에서 거부다.
TEST(ScriptAssets_EditWritesKeepUnloadedAssets) {
    Logs logs;
    const EditLookup::Entry known[] = {
        {"/Game/P1", PackPackage, GeneratedType<asset_fixture::ScriptPack>::Id()},
        {"/Game/P2", EditablePackage, GeneratedType<asset_fixture::EditableAsset>::Id()},
        {"/Game/P3", SparePackage, GeneratedType<asset_fixture::ScriptPack>::Id()},
    };
    EditLookup lookup{Span<const EditLookup::Entry>(known)};
    Fixture fixture(FieldProgram, FieldManifest, false, SchemaText, false, {.editing = &lookup});
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    const ObjectHandle keeper = fixture.AddKeeper(0);
    REQUIRE(!keeper.IsNull());

    const PathStep got[] = {PathStep{GotId}};
    const PathStep item[] = {PathStep{BoxId}, PathStep{ItemId}};
    const PathStep list0[] = {PathStep{ListId, 0, PathSelector::Index}};
    REQUIRE(fixture.StepsWriteSoft(keeper, got, PackPackage));
    REQUIRE(fixture.StepsWriteSoft(keeper, item, SparePackage));
    REQUIRE(fixture.InsertSoft(keeper, ListId, 0, PackPackage));
    CHECK(fixture.StepsHold(keeper, got, PackPackage));
    CHECK(fixture.StepsHold(keeper, item, SparePackage));
    CHECK(fixture.StepsHold(keeper, list0, PackPackage));
    CHECK(fixture.bridge->AssetCount() == 2);
    CHECK(fixture.scene.Leases(PackPackage) == 0);
    CHECK(logs.Warnings() == 0);

    CHECK(!fixture.StepsWriteSoft(keeper, got, EditablePackage));
    CHECK(LogHas(logs, "the asset is not of the value's type"));
    CHECK(fixture.StepsHold(keeper, got, PackPackage));

    lookup.typeError = ErrorCode::OutOfMemory;
    CHECK(!fixture.StepsWriteSoft(keeper, got, SparePackage));
    CHECK(LogHas(logs, "its type could not be looked up"));
    CHECK(fixture.StepsHold(keeper, got, PackPackage));
    lookup.typeError = ErrorCode::None;

    CHECK(!fixture.StepsWriteSoft(keeper, list0, 0));
    CHECK(fixture.StepsHold(keeper, list0, PackPackage));

    // 지워진 에셋의 참조는 유지한다(비우면 저장할 때 잃는다).
    REQUIRE(fixture.StepsWriteSoft(keeper, got, MissingPackage));
    CHECK(LogHas(logs, "the reference is kept"));
    CHECK(fixture.StepsHold(keeper, got, MissingPackage));

    // 스크립트에는 없음이 아닌 값이다. 쥔 자리가 없어진 칸은 회수가 놓는다.
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(keeper, SeenId, 3));
    REQUIRE(fixture.StepsWriteSoft(keeper, got, 0));
    CHECK(fixture.StepsHold(keeper, got, 0));
    REQUIRE(fixture.WriteBool(keeper, DropId, true));
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.bridge->Collect());
    CHECK(fixture.bridge->AssetCount() == 0);
}

// 편집 모드의 리터럴(51장 ea-D3): AssetManager 없이 Soft·하드 리터럴이 편집 조회로 링크되고, 없는
// 경로·타입 다름·경로 규칙 위반은 사유와 함께 거부한다. AssetManager가 있어도 편집 조회가 답한다.
TEST(ScriptAssets_EditLiteralsUseLookup) {
    const TypeId pack = GeneratedType<asset_fixture::ScriptPack>::Id();
    // AssetManager의 `/Game/P1`은 PackPackage다 — 편집 조회는 다른 id로 답한다.
    constexpr uint64 AuthoredPackage = 41;
    const EditLookup::Entry known[] = {
        {"/Game/P1", AuthoredPackage, pack},
        {"/Game/P2", EditablePackage, GeneratedType<asset_fixture::EditableAsset>::Id()},
        {"/Game/P3", SparePackage, pack},
    };
    const EditLookup lookup{Span<const EditLookup::Entry>(known)};
    struct Linked {
        StringView program;
        StringView manifest;
        TypeId type;
        Guid field;
        bool withManager;
    };
    const Linked links[] = {
        {LiteralProgram, LiteralManifest, PointerType, FixedId, false},
        {HardSlotProgram, HardSlotManifest, HardType, HardFixedId, false},
        {LiteralProgram, LiteralManifest, PointerType, FixedId, true},
        {HardSlotProgram, HardSlotManifest, HardType, HardFixedId, true},
    };
    for (const Linked& linked : links) {
        Logs logs;
        Fixture fixture(linked.program, linked.manifest, linked.withManager, SchemaText, false,
                        {.editing = &lookup});
        REQUIRE(fixture.prepared);
        REQUIRE(fixture.Start());
        const ObjectHandle object = fixture.AddOnly(linked.type);
        REQUIRE(!object.IsNull());
        const PathStep field[] = {PathStep{linked.field}};
        CHECK(fixture.StepsHold(object, field, AuthoredPackage));
        CHECK(logs.Warnings() == 0);
    }

    struct Refused {
        StringView program;
        StringView reason;
    };
    const Refused refusals[] = {
        {MissingLiteralProgram, "no asset has the path '/Game/Nowhere'"},
        {MismatchedLiteralProgram, "the asset at path '/Game/P2' is not of the literal's type"},
        {BadPathLiteralProgram, "the path 'Game/P1' breaks the asset path rules"},
        {HardMissingLiteralProgram, "no asset has the path '/Game/Nowhere'"},
    };
    for (const Refused& refused : refusals) {
        Logs logs;
        Fixture fixture(refused.program, LiteralManifest, false, SchemaText, false,
                        {.editing = &lookup});
        REQUIRE(fixture.prepared);
        fixture.world = fixture.Make(1);
        REQUIRE(fixture.world);
        CHECK(!fixture.world->Initialize());
        CHECK(LogHas(logs, refused.reason));
    }
}

// 편집 모드의 로드(51장 ea-D3): AssetManager 없이도 `Soft.Load`·`Assets.LoadAll`이 링크되고, 부르면
// fault 없이 LoadFailed로 끝난다(원인은 Warning).
TEST(ScriptAssets_EditLoadsFailWithoutManager) {
    const EditLookup::Entry known[] = {
        {"/Game/P1", PackPackage, GeneratedType<asset_fixture::ScriptPack>::Id()},
    };
    const EditLookup lookup{Span<const EditLookup::Entry>(known)};
    {
        Logs logs;
        Fixture fixture(Program, Manifest, false, SchemaText, false, {.editing = &lookup});
        REQUIRE(fixture.prepared);
        REQUIRE(fixture.Start());
        const ObjectHandle loader = fixture.AddLoader(PackPackage, 0, false);
        REQUIRE(!loader.IsNull());
        REQUIRE(fixture.Settle(loader, FailedId, 1));
        CHECK(fixture.IntIs(loader, LoadedId, 0));
        CHECK(LogHas(logs, "Sparks load of asset"));
        REQUIRE(fixture.SettleRequests());
        CHECK(logs.Errors() == 0);
    }

    Logs logs;
    Fixture fixture(BatchProgram, BatchManifest, false, SchemaText, false, {.editing = &lookup});
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    const ObjectHandle batcher = fixture.AddBatcher(PackPackage, SparePackage, BatchAwait);
    REQUIRE(!batcher.IsNull());
    REQUIRE(fixture.Settle(batcher, BatchFailedId, 1));
    CHECK(fixture.IntIs(batcher, CountId, -1));
    REQUIRE(fixture.SettleRequests());
    CHECK(logs.Errors() == 0);
}

// 원천 모드 AssetManager(51장 ea-D1 — Tryout): 로더 표에 아직 없는 에셋의 리터럴도 준비자(색인)의
// 답으로 링크된다.
TEST(ScriptAssets_SourceModeFindsUnpreparedAssets) {
    Logs logs;
    constexpr uint64 UnpreparedPackage = 42;
    const TypeId pack = GeneratedType<asset_fixture::ScriptPack>::Id();
    const EditLookup::Entry known[] = {
        {"/Game/P1", UnpreparedPackage, pack},
        {"/Game/P3", SparePackage, pack},
    };
    const EditLookup index{Span<const EditLookup::Entry>(known)};
    IndexOnlyPreparer preparer{index};
    Fixture fixture(LiteralProgram, LiteralManifest, true, SchemaText, false,
                    {.preparer = &preparer});
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    const ObjectHandle pointer = fixture.AddOnly(PointerType);
    REQUIRE(!pointer.IsNull());
    const PathStep fixed[] = {PathStep{FixedId}};
    CHECK(fixture.StepsHold(pointer, fixed, UnpreparedPackage));
    CHECK(logs.Warnings() == 0);
}

} // namespace script_asset_bridge_tests_file
