#include <ReflectionTestFixtures/MathFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/FunctionBinding.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/ScriptTypeShare.h>
#include <SparksVm/Vm.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// ScriptRuntime reload(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.4절 EI6a1·32.7절 EI6b1)의
// 시험이다. R1: 본문을 바꾼 revision으로 reload 뒤 함수 결과가 바뀌고 필드 값은 그대로, 묶음에
// import 폐포가 들어감, 바뀐 것 없는 요청은 0, 모듈 목록 변경 InvalidArgument, 정지 실행의 Keep·
// Cancel과 옛 revision 놓기, 공유 runtime의 등록 서명 합류, 할당 실패 전수. R2: 필드 추가·삭제·
// 기본값 변경의 TypeSchema revision과 객체 교체, Sparks 파생 사슬, 클래스 추가·instance 없는 삭제,
// Borrow 중 객체의 교체 대기, 범위 밖 변경의 단계 이름 거부, 할당 실패 전수와 되돌리기. 선언
// enum·struct 교체(32.17절 EI6b4b2): revision·쓰는 클래스 R2·삭제·교체 대기·되돌리기·할당 실패.
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::MathTarget;
namespace script_reload_tests_file {

namespace {

constexpr usize SchemaBytes = 1024;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{MathTarget}, "kind": "object", "scriptExtensible": true, "fields": [
  { "name": "Offset", "id": @{MathTarget.offset}, "type": "vec3", "access": "readWrite" } ] }
] })";

// Lib는 Main이 import하는 함수 모듈이다(본문만 바꾼 revision이 v2).
constexpr StringView LibV1 = R"(fn Step(): int {
    return 1;
}
)";

constexpr StringView LibV2 = R"(fn Step(): int {
    return 10;
}
)";

// Tick마다 Score에 Step()(Lib)과 Local()(자기 모듈)을 더한다. Later는 한 번 정지한 뒤 Step의
// 1000배를 더한다(정지 실행 — Keep·Cancel).
constexpr StringView MainV1 = R"(import Lib;

class Counter : Actor {
    var Score: int = 0;

    on Tick() {
        Score = Score + Step() + Local();
    }

    fn Local(): int {
        return 0;
    }

    async fn Later() {
        await NextTick();
        Score = Score + Step() * 1000;
    }
}
)";

// 자기 본문만 바꾼 revision이다.
constexpr StringView MainV2 = R"(import Lib;

class Counter : Actor {
    var Score: int = 0;

    on Tick() {
        Score = Score + Step() + Local();
    }

    fn Local(): int {
        return 100;
    }

    async fn Later() {
        await NextTick();
        Score = Score + Step() * 1000;
    }
}
)";

// 필드를 더한 revision이다(R2).
constexpr StringView MainField = R"(import Lib;

class Counter : Actor {
    var Score: int = 0;
    var Extra: int = 0;

    on Tick() {
        Score = Score + Step() + Local();
    }

    fn Local(): int {
        return 0;
    }

    async fn Later() {
        await NextTick();
        Score = Score + Step() * 1000;
    }
}
)";

// 기본값을 바꾼 revision이다(R2 — `$init`).
constexpr StringView MainDefault = R"(import Lib;

class Counter : Actor {
    var Score: int = 5;

    on Tick() {
        Score = Score + Step() + Local();
    }

    fn Local(): int {
        return 0;
    }

    async fn Later() {
        await NextTick();
        Score = Score + Step() * 1000;
    }
}
)";

// Score 앞에 필드를 끼운 revision이다(필드 번호가 밀린다 — 옛 revision 함수표의 FieldId 대체
// 조회, b-D3).
constexpr StringView MainLead = R"(import Lib;

class Counter : Actor {
    var Lead: int = 6;
    var Score: int = 0;

    on Tick() {
        Score = Score + Step() + Local();
    }

    fn Local(): int {
        return 0;
    }

    async fn Later() {
        await NextTick();
        Score = Score + Step() * 1000;
    }
}
)";

// `on Start`를 더한 revision이다(수명 hook 변경 — EI6b2). Hold는 정지하는 Start 모사로 Start
// hook 자리에 바꿔 끼울 수 있다(SL Start는 준비 대기만 기다릴 수 있다).
constexpr StringView MainStart = R"(import Lib;

class Counter : Actor {
    var Score: int = 0;

    on Start() {
        Score = 7;
    }

    async fn Hold() {
        await NextTick();
        Score = Score + 1;
    }

    on Tick() {
        Score = Score + Step() + Local();
    }

    fn Local(): int {
        return 0;
    }

    async fn Later() {
        await NextTick();
        Score = Score + Step() * 1000;
    }
}
)";

// `@tick` Interval을 준 revision이다(EI6b2).
constexpr StringView MainTick = R"(import Lib;

class Counter : Actor {
    var Score: int = 0;

    @tick(Interval: 0.5)
    on Tick() {
        Score = Score + Step() + Local();
    }

    fn Local(): int {
        return 0;
    }

    async fn Later() {
        await NextTick();
        Score = Score + Step() * 1000;
    }
}
)";

// `on Tick`을 지운 revision이다(EI6b2).
constexpr StringView MainNoTick = R"(import Lib;

class Counter : Actor {
    var Score: int = 0;

    fn Local(): int {
        return 0;
    }

    async fn Later() {
        await NextTick();
        Score = Score + Step() * 1000;
    }
}
)";

// Counter의 기반을 새 Sparks 클래스 Base로 바꾼 revision이다(기반 변경 — R3, EI6c).
constexpr StringView MainRebase = R"(import Lib;

open class Base : Actor {
    var Level: int = 0;
}

class Counter : Base {
    var Score: int = 0;

    on Tick() {
        Score = Score + Step() + Local();
    }

    fn Local(): int {
        return 0;
    }

    async fn Later() {
        await NextTick();
        Score = Score + Step() * 1000;
    }
}
)";

// Sparks struct Pair를 필드로 쓰는 프로그램이다(EI6b4b2): v1(Tick이 P.A를 쓴다 — reload 값
// 변환 EI6b4c1이 쓴 값을 옮긴다), Pair에 B를 더한 v2, Pair를 지운 gone, Pair 변경과 기반
// 변경(거부)을 함께 한 rebased.
constexpr StringView MainPairV1 = R"(import Lib;

struct Pair {
    var A: int = 1;
}

class Counter : Actor {
    var Score: int = 0;
    var P = Pair();

    on Tick() {
        P.A = P.A + 1;
        Score = Score + Step() + P.A;
    }
}
)";

constexpr StringView MainPairV2 = R"(import Lib;

struct Pair {
    var A: int = 1;
    var B: int = 20;
}

class Counter : Actor {
    var Score: int = 0;
    var P = Pair();

    on Tick() {
        Score = Score + Step() + P.A + P.B;
    }
}
)";

constexpr StringView MainPairGone = R"(import Lib;

class Counter : Actor {
    var Score: int = 0;

    on Tick() {
        Score = Score + Step();
    }
}
)";

constexpr StringView MainPairRebased = R"(import Lib;

struct Pair {
    var A: int = 1;
    var B: int = 20;
}

open class Base : Actor {
    var Level: int = 0;
}

class Counter : Base {
    var Score: int = 0;
    var P = Pair();

    on Tick() {
        Score = Score + Step() + P.A + P.B;
    }
}
)";

// Sparks enum Mode를 필드로 쓰는 프로그램이다(EI6b4b2): v1 Tick은 M을 Calm으로 쓴다(EI6b4c1 —
// reload가 case 이름으로 옮긴다). v2는 case Odd를 앞에 더해 Calm의 번호가 바뀐다.
constexpr StringView MainModeV1 = R"(import Lib;

enum Mode {
    Calm,
    Wild
}

class Counter : Actor {
    var Score: int = 0;
    var M: Mode = Mode.Wild;

    on Tick() {
        if (M == Mode.Wild) {
            Score = Score + Step();
        }

        M = Mode.Calm;
    }
}
)";

constexpr StringView MainModeV2 = R"(import Lib;

enum Mode {
    Odd,
    Calm,
    Wild
}

class Counter : Actor {
    var Score: int = 0;
    var M: Mode = Mode.Wild;

    on Tick() {
        if (M == Mode.Calm) {
            Score = Score + 10;
        }

        if (M == Mode.Wild) {
            Score = Score + Step() * 2;
        }
    }
}
)";

// 노출 이벤트를 더한 revision이다(EI6b3).
constexpr StringView MainEvent = R"(import Lib;

class Counter : Actor {
    var Score: int = 0;

    event Rang(count: int32);

    on Tick() {
        Score = Score + Step() + Local();
    }

    fn Local(): int {
        return 0;
    }

    async fn Later() {
        await NextTick();
        Score = Score + Step() * 1000;
    }
}
)";

// 이벤트 Tolled를 Rang 앞에 더한 revision이다(EI6b3 — Rang의 번호가 바뀐다).
constexpr StringView MainEventTwo = R"(import Lib;

class Counter : Actor {
    var Score: int = 0;

    event Tolled(times: int32);

    event Rang(count: int32);

    on Tick() {
        Score = Score + Step() + Local();
    }

    fn Local(): int {
        return 0;
    }

    async fn Later() {
        await NextTick();
        Score = Score + Step() * 1000;
    }
}
)";

// Rang의 매개변수 형식만 바꾼 revision이다(EI6b3 — 바인딩을 옮길 수 없다).
constexpr StringView MainEventWide = R"(import Lib;

class Counter : Actor {
    var Score: int = 0;

    event Tolled(times: int32);

    event Rang(count: float);

    on Tick() {
        Score = Score + Step() + Local();
    }

    fn Local(): int {
        return 0;
    }

    async fn Later() {
        await NextTick();
        Score = Score + Step() * 1000;
    }
}
)";

// 클래스를 더한 revision이다(Counter는 그대로 — R1로 남는다).
constexpr StringView MainAdd = R"(import Lib;

class Counter : Actor {
    var Score: int = 0;

    on Tick() {
        Score = Score + Step() + Local();
    }

    fn Local(): int {
        return 0;
    }

    async fn Later() {
        await NextTick();
        Score = Score + Step() * 1000;
    }
}

class Marker : Actor {
    var Mark: int = 3;
}
)";

// Sparks 파생 사슬이다: v2는 기반 Counter에 필드를 더한다(Special도 revision이 된다).
constexpr StringView ChainV1 = R"(import Lib;

open class Counter : Actor {
    var Score: int = 0;

    on Tick() {
        Score = Score + Step();
    }
}

class Special : Counter {
    var Bonus: int = 2;
}
)";

constexpr StringView ChainV2 = R"(import Lib;

open class Counter : Actor {
    var Score: int = 0;
    var Extra: int = 7;

    on Tick() {
        Score = Score + Step();
    }
}

class Special : Counter {
    var Bonus: int = 2;
}
)";

// 모듈 목록 변경(32.26절 EI6b6)에서 더하고 지우는 모듈이다(Lib을 import한다): 클래스 Gem과 그
// 필드 struct Glint를 선언한다.
constexpr StringView ExtraV1 = R"(import Lib;

struct Glint {
    var A: int = 1;
}

class Gem : Actor {
    var Shine: int = 5;
    var G = Glint();

    on Tick() {
        Shine = Shine + Step() + G.A;
    }
}
)";

// 선언 enum이 있는 Lib다(v2는 case를 더해 등록이 바뀐다 — R2).
constexpr StringView LibToneV1 = R"(enum Tone {
    Low,
    High
}

fn Step(): int {
    return 1;
}
)";

constexpr StringView LibToneV2 = R"(enum Tone {
    Low,
    Mid,
    High
}

fn Step(): int {
    return 1;
}
)";

// 가상 호출 reload(41장 33.8.14 — 구현 리뷰 should 1·4)다: Lib의 Root가 Tick에서 `open fn Step`을
// CALLV로 부르고, Main의 Leaf가 재정의(base 호출 포함), Plain은 물려받는다. v2는 Root.Step 본문만,
// MainV2는 Leaf.Step 본문만, MainV3는 Leaf에 필드를 더하고(R2 revision) Step 본문을 바꾼다.
constexpr StringView VirtualLibV1 = R"(open class Root : Actor {
    var Score: int = 0;

    on Tick() {
        Score = Step();
    }

    open fn Step(): int {
        return 1;
    }
}
)";

constexpr StringView VirtualLibV2 = R"(open class Root : Actor {
    var Score: int = 0;

    on Tick() {
        Score = Step();
    }

    open fn Step(): int {
        return 2;
    }
}
)";

constexpr StringView VirtualMainV1 = R"(import Lib;

class Leaf : Root {
    override fn Step(): int {
        return base.Step() + 10;
    }
}

class Plain : Root {
}
)";

constexpr StringView VirtualMainV2 = R"(import Lib;

class Leaf : Root {
    override fn Step(): int {
        return base.Step() + 30;
    }
}

class Plain : Root {
}
)";

constexpr StringView VirtualMainV3 = R"(import Lib;

class Leaf : Root {
    var Extra: int = 5;

    override fn Step(): int {
        return base.Step() + 40;
    }
}

class Plain : Root {
}
)";

constexpr TypeId CounterType{0, 0x701};
constexpr TypeId SpecialType{0, 0x702};
constexpr TypeId MarkerType{0, 0x703};
constexpr Guid ScoreId{0, 0x711};
constexpr Guid ExtraId{0, 0x712};
constexpr Guid BonusId{0, 0x713};
constexpr Guid MarkId{0, 0x714};
constexpr Guid LeadId{0, 0x717};
constexpr Guid RangId{0, 0x716};
constexpr Guid TolledId{0, 0x718};
constexpr TypeId PairType{0, 0x704};
constexpr TypeId ModeType{0, 0x706};
constexpr Guid PairAId{0, 0x715};
constexpr Guid PairBId{0, 0x71a};
constexpr Guid PairFieldId{0, 0x71b};
constexpr Guid LevelId{0, 0x719};
constexpr TypeId GemType{0, 0x707};
constexpr TypeId GlintType{0, 0x708};
constexpr TypeId ToneType{0, 0x709};
constexpr Guid ShineId{0, 0x720};
constexpr Guid GemGlintId{0, 0x721};
constexpr Guid GlintAId{0, 0x722};

constexpr TypeId VirtualLeafType{0, 0x70b};
constexpr TypeId VirtualPlainType{0, 0x70c};
constexpr Guid VirtualScoreId{0, 0x730};

constexpr StringView VirtualManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Lib.Root", "id": "0000000000000000000000000000070a", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Lib.Root.Score", "id": "00000000000000000000000000000730", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Leaf", "id": "0000000000000000000000000000070b", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Plain", "id": "0000000000000000000000000000070c", "aliases": [], "retired": false }
] })json";

constexpr StringView VirtualExtraManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Lib.Root", "id": "0000000000000000000000000000070a", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Lib.Root.Score", "id": "00000000000000000000000000000730", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Leaf", "id": "0000000000000000000000000000070b", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Leaf.Extra", "id": "00000000000000000000000000000731", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Plain", "id": "0000000000000000000000000000070c", "aliases": [], "retired": false }
] })json";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Counter", "id": "00000000000000000000000000000701", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Counter.Score", "id": "00000000000000000000000000000711", "aliases": [], "retired": false }
] })json";

// MainField의 manifest다(Extra 필드 ID가 더해졌다).
constexpr StringView FieldManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Counter", "id": "00000000000000000000000000000701", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Counter.Score", "id": "00000000000000000000000000000711", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Counter.Extra", "id": "00000000000000000000000000000712", "aliases": [], "retired": false }
] })json";

// MainLead·MainRebase·MainEvent·MainAdd·Chain의 manifest다.
constexpr StringView LeadManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Counter", "id": "00000000000000000000000000000701", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Counter.Lead", "id": "00000000000000000000000000000717", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Counter.Score", "id": "00000000000000000000000000000711", "aliases": [], "retired": false }
] })json";

constexpr StringView RebaseManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Counter", "id": "00000000000000000000000000000701", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Counter.Score", "id": "00000000000000000000000000000711", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Base", "id": "00000000000000000000000000000705", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Base.Level", "id": "00000000000000000000000000000719", "aliases": [], "retired": false }
] })json";

// Pair·Mode 프로그램의 manifest다(v1·v2·gone·rebased, Mode v1·v2).
constexpr StringView PairManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Counter", "id": "00000000000000000000000000000701", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Counter.Score", "id": "00000000000000000000000000000711", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Counter.P", "id": "0000000000000000000000000000071b", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Pair", "id": "00000000000000000000000000000704", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Pair.A", "id": "00000000000000000000000000000715", "aliases": [], "retired": false }
] })json";

constexpr StringView PairTwoManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Counter", "id": "00000000000000000000000000000701", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Counter.Score", "id": "00000000000000000000000000000711", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Counter.P", "id": "0000000000000000000000000000071b", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Pair", "id": "00000000000000000000000000000704", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Pair.A", "id": "00000000000000000000000000000715", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Pair.B", "id": "0000000000000000000000000000071a", "aliases": [], "retired": false }
] })json";

constexpr StringView RebasedPairManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Counter", "id": "00000000000000000000000000000701", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Counter.Score", "id": "00000000000000000000000000000711", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Counter.P", "id": "0000000000000000000000000000071b", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Pair", "id": "00000000000000000000000000000704", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Pair.A", "id": "00000000000000000000000000000715", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Pair.B", "id": "0000000000000000000000000000071a", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Base", "id": "00000000000000000000000000000705", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Base.Level", "id": "00000000000000000000000000000719", "aliases": [], "retired": false }
] })json";

constexpr StringView ModeManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Counter", "id": "00000000000000000000000000000701", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Counter.Score", "id": "00000000000000000000000000000711", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Counter.M", "id": "0000000000000000000000000000071f", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Mode", "id": "00000000000000000000000000000706", "aliases": [], "retired": false },
{ "kind": "enumCase", "name": "Game/Main.Mode.Calm", "id": "0000000000000000000000000000071c", "aliases": [], "retired": false },
{ "kind": "enumCase", "name": "Game/Main.Mode.Wild", "id": "0000000000000000000000000000071d", "aliases": [], "retired": false }
] })json";

constexpr StringView ModeTwoManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Counter", "id": "00000000000000000000000000000701", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Counter.Score", "id": "00000000000000000000000000000711", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Counter.M", "id": "0000000000000000000000000000071f", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Mode", "id": "00000000000000000000000000000706", "aliases": [], "retired": false },
{ "kind": "enumCase", "name": "Game/Main.Mode.Calm", "id": "0000000000000000000000000000071c", "aliases": [], "retired": false },
{ "kind": "enumCase", "name": "Game/Main.Mode.Wild", "id": "0000000000000000000000000000071d", "aliases": [], "retired": false },
{ "kind": "enumCase", "name": "Game/Main.Mode.Odd", "id": "0000000000000000000000000000071e", "aliases": [], "retired": false }
] })json";

constexpr StringView EventManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Counter", "id": "00000000000000000000000000000701", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Counter.Score", "id": "00000000000000000000000000000711", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Counter.Rang", "id": "00000000000000000000000000000716", "aliases": [], "retired": false }
] })json";

constexpr StringView EventTwoManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Counter", "id": "00000000000000000000000000000701", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Counter.Score", "id": "00000000000000000000000000000711", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Counter.Rang", "id": "00000000000000000000000000000716", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Counter.Tolled", "id": "00000000000000000000000000000718", "aliases": [], "retired": false }
] })json";

constexpr StringView AddManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Counter", "id": "00000000000000000000000000000701", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Counter.Score", "id": "00000000000000000000000000000711", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Marker", "id": "00000000000000000000000000000703", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marker.Mark", "id": "00000000000000000000000000000714", "aliases": [], "retired": false }
] })json";

constexpr StringView ChainManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Counter", "id": "00000000000000000000000000000701", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Counter.Score", "id": "00000000000000000000000000000711", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Special", "id": "00000000000000000000000000000702", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Special.Bonus", "id": "00000000000000000000000000000713", "aliases": [], "retired": false }
] })json";

constexpr StringView ChainExtraManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Counter", "id": "00000000000000000000000000000701", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Counter.Score", "id": "00000000000000000000000000000711", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Counter.Extra", "id": "00000000000000000000000000000712", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Special", "id": "00000000000000000000000000000702", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Special.Bonus", "id": "00000000000000000000000000000713", "aliases": [], "retired": false }
] })json";

constexpr StringView GemManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Extra.Gem", "id": "00000000000000000000000000000707", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Extra.Gem.Shine", "id": "00000000000000000000000000000720", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Extra.Gem.G", "id": "00000000000000000000000000000721", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Extra.Glint", "id": "00000000000000000000000000000708", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Extra.Glint.A", "id": "00000000000000000000000000000722", "aliases": [], "retired": false }
] })json";

constexpr StringView ToneManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Counter", "id": "00000000000000000000000000000701", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Counter.Score", "id": "00000000000000000000000000000711", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Lib.Tone", "id": "00000000000000000000000000000709", "aliases": [], "retired": false },
{ "kind": "enumCase", "name": "Game/Lib.Tone.Low", "id": "00000000000000000000000000000723", "aliases": [], "retired": false },
{ "kind": "enumCase", "name": "Game/Lib.Tone.High", "id": "00000000000000000000000000000724", "aliases": [], "retired": false }
] })json";

constexpr StringView ToneGemManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Lib.Tone", "id": "00000000000000000000000000000709", "aliases": [], "retired": false },
{ "kind": "enumCase", "name": "Game/Lib.Tone.Low", "id": "00000000000000000000000000000723", "aliases": [], "retired": false },
{ "kind": "enumCase", "name": "Game/Lib.Tone.Mid", "id": "00000000000000000000000000000725", "aliases": [], "retired": false },
{ "kind": "enumCase", "name": "Game/Lib.Tone.High", "id": "00000000000000000000000000000724", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Extra.Gem", "id": "00000000000000000000000000000707", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Extra.Gem.Shine", "id": "00000000000000000000000000000720", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Extra.Gem.G", "id": "00000000000000000000000000000721", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Extra.Glint", "id": "00000000000000000000000000000708", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Extra.Glint.A", "id": "00000000000000000000000000000722", "aliases": [], "retired": false }
] })json";

constexpr double Frame = 1.0 / 60.0;

// 할당 실패 전수의 시도 상한이다(reload 한 번의 할당 수보다 넉넉하다 — 넘으면 시험 실패).
constexpr uint64 MaxReloadAllocations = 2000;

// 등록한 fixture 타입과 schema다.
struct Scene {
    explicit Scene(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator), schema(allocator) {
    }

    TypeRegistry types;
    ModuleRegistration registration;
    StringBuilder<SchemaBytes> schema;

    bool Prepare() noexcept {
        return generated::ReflectionTestFixtures::RegisterModuleTypes(registration) &&
               ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema);
    }
};

// 한 프로그램(Lib·Main)의 컴파일이다(runtime보다 오래 산다).
struct Program {
    // second는 둘째 모듈의 파일 이름이다(모듈 추가 시험의 Extra — 32.26절).
    Program(Allocator& allocator, Scene& scene, StringView lib, StringView main,
            StringView manifest = Manifest, StringView second = "Main.spark") noexcept
        : compiled(allocator) {
        built = compiled.BuildPair(scene.schema.View(), "Lib.spark", lib, second, main, manifest) ||
                FailWith("compile", compiled.FirstDiagnostic());
        modules[0] = compiled.Module(0);
        modules[1] = compiled.Module(1);
    }

    Span<const sparks::BytecodeModule* const> All() const noexcept {
        return Span<const sparks::BytecodeModule* const>(modules, 2);
    }

    // Main의 Counter Start hook을 Hold로 바꾼다(정지하는 Start 모사).
    bool HoldStart() noexcept {
        auto* main = const_cast<sparks::BytecodeModule*>(modules[1]);
        const sparks::BytecodeClass& counter = main->classes[ClassNamed(*main, "Counter")];
        bool patched = false;
        for (uint32 hook = counter.firstHook; hook < counter.firstHook + counter.hookCount;
             ++hook) {
            if (main->hooks[hook].kind == sparks::BytecodeHookKind::Start) {
                main->hooks[hook].function = FunctionNamed(*main, "Counter.Hold");
                patched = true;
            }
        }

        return patched || FailWith("patch", "Counter has no Start hook");
    }

    Compiled compiled;
    const sparks::BytecodeModule* modules[2] = {};
    bool built = false;
};

// revision 관찰자가 받은 알림이다(32.9절 b2-D2).
struct Revised {
    uint32 count = 0;
    ObjectHandle last;
    ExternalTickDefaults previous;
};

void ObserveRevision(void* user, ObjectHandle handle,
                     const ExternalTickDefaults& previous) noexcept {
    auto* revised = static_cast<Revised*>(user);
    ++revised->count;
    revised->last = handle;
    revised->previous = previous;
}

// 엔진 이벤트 구독자다(전달·release 수와 마지막 int32 첫 칸).
struct EventProbe {
    uint32 delivered = 0;
    uint32 released = 0;
    int32 last = 0;

    static bool Alive(const void*, uint64) noexcept {
        return true;
    }

    static void Deliver(void* state, uint64, const void* frame, ErrorCode error) noexcept {
        EventProbe& probe = *static_cast<EventProbe*>(state);
        ++probe.delivered;
        if (frame != nullptr && error == ErrorCode::None) {
            probe.last = *static_cast<const int32*>(frame);
        }
    }

    static void Release(void* state, uint64) noexcept {
        ++static_cast<EventProbe*>(state)->released;
    }

    EventSubscriber Subscriber() noexcept {
        static constexpr EventSubscriberOps Ops{&Alive, &Deliver, &Release};
        return EventSubscriber{&Ops, this, 0};
    }
};

// 발행 frame 저장소다.
struct EventFrame {
    alignas(16) unsigned char bytes[64] = {};
};

// Start 완료 관찰자의 횟수다.
void ObserveStart(void* user, ObjectHandle) noexcept {
    ++*static_cast<uint32*>(user);
}

// Registry·runtime 한 벌이다(소멸 때 종료 순서 — 객체 회수, 타입 해제, runtime, Registry).
struct Bench {
    // runtimeAllocator는 runtime만 쓰는 allocator다(null이면 allocator — 할당 실패 시험).
    Bench(Allocator& allocator, Scene& owner, ScriptTypeShare* share = nullptr, uint32 serial = 1,
          Allocator* runtimeAllocator = nullptr) noexcept
        : memory(allocator), scene(owner), registry(allocator, owner.types, {0x5352, serial}),
          access(registry.OwnerAccess()),
          runtime(runtimeAllocator != nullptr ? *runtimeAllocator : allocator, registry, access,
                  share),
          reason(allocator) {
    }

    ~Bench() noexcept {
        static_cast<void>(registry.Shutdown(access));
        static_cast<void>(runtime.UnregisterClasses());
    }

    // 프로그램의 두 모듈을 더하고 Main의 클래스를 등록한다.
    Result<void> Start(const Program& program) noexcept {
        auto lib = runtime.AddModule(*program.modules[0], reason);
        if (!lib) {
            static_cast<void>(FailWith("link", reason.View()));
            return Result<void>::Failure(lib.Error());
        }

        auto linked = runtime.AddModule(*program.modules[1], reason);
        if (!linked) {
            static_cast<void>(FailWith("link", reason.View()));
            return Result<void>::Failure(linked.Error());
        }

        main = linked.Value();
        if (auto registered = runtime.RegisterClasses(*lib.Value(), reason); !registered) {
            return registered;
        }

        return runtime.RegisterClasses(*main, reason);
    }

    // type(기본 Counter) 객체를 만들고 Awake·Enable을 부른다(실패하면 null handle).
    ObjectHandle Spawn(TypeId type = CounterType) noexcept {
        auto made = registry.NewObject<MathTarget>(access, type, {}, {});
        if (!made) {
            return ObjectHandle{};
        }

        const ObjectHandle handle = made.Value().Handle();
        return Hook(handle, ExternalLifecycleHook::Awake, true) &&
                       Hook(handle, ExternalLifecycleHook::Enable, true)
                   ? handle
                   : ObjectHandle{};
    }

    bool Hook(ObjectHandle handle, ExternalLifecycleHook hook, bool spawning = false,
              ExternalLifecycleOutcome expected = ExternalLifecycleOutcome::Done) noexcept {
        auto lease = registry.AcquireType(access, handle);
        if (!lease || lease.Value().Ops().externalInstance.lifecycle == nullptr) {
            return FailWith("lifecycle", "the class has no lifecycle");
        }

        const RuntimeExternalInstanceOps& ops = lease.Value().Ops().externalInstance;
        ExternalLifecycleCall call;
        call.hook = hook;
        call.frameIndex = 1;
        call.spawning = spawning;
        call.fresh = spawning && hook == ExternalLifecycleHook::Awake;
        auto outcome = ops.lifecycle(ops, handle, call);
        if (!outcome) {
            return FailWith("lifecycle", ErrorCodeName(outcome.Error()));
        }

        return outcome.Value() == expected ||
               FailWith("lifecycle", "the hook outcome is not the expected one");
    }

    // 객체 지금 revision의 클래스 Tick 기본값과 수명 hook 비트다.
    ExternalTickDefaults TickDefaults(ObjectHandle handle) noexcept {
        auto lease = registry.AcquireType(access, handle);
        return lease ? lease.Value().Ops().externalInstance.tickDefaults : ExternalTickDefaults{};
    }

    // 객체 지금 revision(교체 대기면 옛 revision)의 이벤트 함수표다(없으면 null — lease는 객체가 쥔
    // revision이 산다).
    const RuntimeEventOps* EventOps(ObjectHandle handle, Guid id) noexcept {
        auto lease = registry.AcquireType(access, handle);
        if (!lease) {
            return nullptr;
        }

        for (const RuntimeEventOps& ops : lease.Value().Ops().events) {
            if (ops.fieldId == id) {
                return &ops;
            }
        }

        return nullptr;
    }

    bool Subscribe(ObjectHandle handle, Guid id, EventProbe& probe) noexcept {
        const RuntimeEventOps* ops = EventOps(handle, id);
        if (ops == nullptr) {
            return FailWith("event", "no event ops");
        }

        auto subscribed = ops->subscribe(*ops, registry, access, handle, probe.Subscriber());
        return subscribed || FailWith("subscribe", ErrorCodeName(subscribed.Error()));
    }

    // ops로 int32 첫 칸 frame을 엔진 쪽에서 발행한다.
    Result<void> Raise(const RuntimeEventOps& ops, ObjectHandle handle, int32 value) noexcept {
        EventFrame frame;
        if (auto made = ops.construct(ops, frame.bytes, memory); !made) {
            return made;
        }

        *reinterpret_cast<int32*>(frame.bytes + ops.frameLayout->slots[0].offset) = value;
        auto sent = ops.broadcastFromFrame(ops, registry, access, handle, frame.bytes);
        ops.destroy(ops, frame.bytes);
        return sent;
    }

    bool Raise(ObjectHandle handle, Guid id, int32 value) noexcept {
        const RuntimeEventOps* ops = EventOps(handle, id);
        if (ops == nullptr) {
            return FailWith("event", "no event ops");
        }

        auto sent = Raise(*ops, handle, value);
        return sent || FailWith("raise", ErrorCodeName(sent.Error()));
    }

    uint32 Hooks(ObjectHandle handle) noexcept {
        auto lease = registry.AcquireType(access, handle);
        return lease ? lease.Value().Ops().externalInstance.lifecycleHooks : 0u;
    }

    bool Tick(ObjectHandle handle) noexcept {
        return Hook(handle, ExternalLifecycleHook::Tick);
    }

    // 정수 필드 경로 읽기다(읽을 수 없으면 -1 — 지운 필드·옛 revision 객체).
    int64 Field(ObjectHandle handle, Guid field) noexcept {
        FieldValue value(memory);
        const PathStep step{field};
        auto read =
            PathRead(registry, access, handle, PropertyPath{Span<const PathStep>(&step, 1)}, value);
        return read ? value.signedInteger : -1;
    }

    int64 Score(ObjectHandle handle) noexcept {
        return Field(handle, ScoreId);
    }

    // struct 필드 outer의 정수 멤버 inner 경로 읽기다(읽을 수 없으면 -1).
    int64 Member(ObjectHandle handle, Guid outer, Guid inner) noexcept {
        FieldValue value(memory);
        const PathStep steps[] = {PathStep{outer}, PathStep{inner}};
        auto read =
            PathRead(registry, access, handle, PropertyPath{Span<const PathStep>(steps, 2)}, value);
        return read ? value.signedInteger : -1;
    }

    // 값 타입 id의 지금 revision 번호다(등록이 없으면 0).
    uint32 ValueRevision(TypeId id, TypeKind kind) noexcept {
        auto lease = scene.types.AcquireValueType(id, kind);
        return lease ? lease.Value().Revision() : 0;
    }

    bool SetField(ObjectHandle handle, Guid field, int64 number) noexcept {
        FieldValue value(memory);
        value.kind = ValueKind::Int64;
        value.signedInteger = number;
        const PathStep step{field};
        auto written = PathWrite(registry, access, handle,
                                 PropertyPath{Span<const PathStep>(&step, 1)}, value);
        return written || FailWith("write", ErrorCodeName(written.Error()));
    }

    // 객체 타입의 revision 번호다(현재 revision이 아니면 0).
    uint32 CurrentRevision(ObjectHandle handle) noexcept {
        auto lease = registry.AcquireType(access, handle);
        return lease && lease.Value().IsCurrent() ? lease.Value().Revision() : 0;
    }

    // handle의 Later를 부른다(이 Bench가 더한 첫 Main revision으로 — 정지해야 한다).
    bool Later(ObjectHandle handle) noexcept {
        auto vm = runtime.Host().ToVm(handle);
        if (!vm) {
            return FailWith("later", ErrorCodeName(vm.Error()));
        }

        const uint32 instance = runtime.Session().Find(vm.Value());
        auto called = runtime.Session().Call(
            instance, *main, FunctionNamed(main->Module(), "Counter.Later"), Span<const uint64>(),
            Span<const uint64>(), Span<sparks::VmBuffer* const>());
        return (called && called.Value().outcome == sparks::VmOutcome::Suspended) ||
               FailWith("later", "Counter.Later did not suspend");
    }

    Result<ScriptReloadReport>
    Reload(const Program& program,
           sparks::VmReloadExecutions executions = sparks::VmReloadExecutions::Cancel) noexcept {
        reason.Clear();
        return runtime.ReloadModules(program.All(), executions, reason);
    }

    bool ReasonHas(StringView fragment) const noexcept {
        return reason.View().Find(fragment, StringComparison::CaseSensitive) !=
                   StringView::NotFound ||
               FailWith("reason", reason.View());
    }

    Allocator& memory;
    Scene& scene;
    ObjectRegistry registry;
    ObjectAccessContext access;
    ScriptRuntime runtime;
    StringBuilder<256> reason;
    const sparks::VmLinkedModule* main = nullptr;
};

bool Applied(const Result<ScriptReloadReport>& report, Bench& bench) noexcept {
    return report || FailWith("reload", bench.reason.View());
}

// share의 모든 runtime을 program으로 한 요청에 reload한다(29장 32.22절 b5-D1 — 거부 사유는 bench의
// reason에 쓴다).
Result<ScriptReloadReport> ShareReload(ScriptTypeShare& share, Bench& bench,
                                       const Program& program) noexcept {
    bench.reason.Clear();
    return share.ReloadModules(program.All(), sparks::VmReloadExecutions::Cancel, bench.reason);
}

// bench의 runtime을 modules 목록으로 reload한다(모듈 목록 변경 — 32.26절).
Result<ScriptReloadReport> ReloadList(Bench& bench,
                                      Span<const sparks::BytecodeModule* const> modules) noexcept {
    bench.reason.Clear();
    return bench.runtime.ReloadModules(modules, sparks::VmReloadExecutions::Cancel, bench.reason);
}

// bench의 객체를 회수한다(지울 모듈의 instance가 없게).
bool Destroy(Bench& bench, ObjectHandle handle) noexcept {
    return (bench.registry.RequestDestroy(bench.access, handle) &&
            bench.registry.Collect(bench.access)) ||
           FailWith("destroy", "the object could not be collected");
}

// 동적 Bench다(떠나는 순서를 시험이 정한다).
UniquePtr<Bench> MakeBench(Allocator& allocator, Scene& scene, ScriptTypeShare& share,
                           uint32 serial) noexcept {
    auto made = UniquePtr<Bench>::TryMake(allocator, allocator, scene, &share, serial);
    return made ? Move(made.Value()) : UniquePtr<Bench>();
}

} // namespace

// 본문 교체: Lib 본문을 바꾸면 Main(import하는 모듈)도 묶음이고, 필드 값은 그대로 새 함수 결과가
// 더해진다. Main 본문만 바꾸면 Main만, 같은 객체·같은 원문의
// 다시 컴파일은 0이다. 참조 없는 옛 revision은 reload 끝에 놓는다.
TEST(ScriptReload_BodyChangeKeepsFields) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Program first(allocator, scene, LibV1, MainV1);
    Program again(allocator, scene, LibV1, MainV1);
    Program lib(allocator, scene, LibV2, MainV1);
    Program main(allocator, scene, LibV2, MainV2);
    REQUIRE(first.built && again.built && lib.built && main.built);
    Bench bench(allocator, scene);
    REQUIRE(bench.Start(first));
    const ObjectHandle counter = bench.Spawn();
    REQUIRE(!counter.IsNull());
    REQUIRE(bench.Tick(counter));
    CHECK(bench.Score(counter) == 1);

    auto same = bench.Reload(first);
    REQUIRE(Applied(same, bench));
    CHECK(same.Value().modules == 0);
    CHECK(same.Value().vm.instances == 0);
    auto recompiled = bench.Reload(again);
    REQUIRE(Applied(recompiled, bench));
    CHECK(recompiled.Value().modules == 0);

    auto changed = bench.Reload(lib);
    REQUIRE(Applied(changed, bench));
    CHECK(changed.Value().modules == 2);
    CHECK(changed.Value().vm.modules == 2);
    CHECK(changed.Value().vm.instances == 1);
    CHECK(changed.Value().released == 2);
    CHECK(bench.runtime.RetiredModules() == 0);
    CHECK(bench.Score(counter) == 1);
    REQUIRE(bench.Tick(counter));
    CHECK(bench.Score(counter) == 11);

    auto local = bench.Reload(main);
    REQUIRE(Applied(local, bench));
    CHECK(local.Value().modules == 1);
    CHECK(local.Value().released == 1);
    REQUIRE(bench.Tick(counter));
    CHECK(bench.Score(counter) == 121);

    // 새 revision의 클래스로 새 객체도 만든다(기록과 초기값 캡처가 옮겨졌다).
    const ObjectHandle fresh = bench.Spawn();
    REQUIRE(!fresh.IsNull());
    REQUIRE(bench.Tick(fresh));
    CHECK(bench.Score(fresh) == 110);
}

// 아직 받지 않는 변경(기반 클래스 변경 — R3, EI6c)은 Unsupported와 단계 이름, 모듈 목록 변경은
// InvalidArgument이고 이전 revision이 그대로 돈다(원인 로그). 남는 모듈이 import하는 모듈은 지울 수
// 없고(32.26절 b6-D3) 겹친 경로는 거부다. 거부 뒤에도 R1 reload는 된다.
TEST(ScriptReload_RefusesOtherChanges) {
    ManualScriptLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Program first(allocator, scene, LibV1, MainV1);
    Program rebased(allocator, scene, LibV1, MainRebase, RebaseManifest);
    Program lib(allocator, scene, LibV2, MainV1);
    REQUIRE(first.built && rebased.built && lib.built);
    Bench bench(allocator, scene);
    REQUIRE(bench.Start(first));
    const ObjectHandle counter = bench.Spawn();
    REQUIRE(!counter.IsNull());
    const usize types = scene.types.Stats().registeredTypes;

    CHECK(bench.Reload(rebased).Error() == ErrorCode::Unsupported);
    CHECK(bench.ReasonHas("Sparks class 'Counter' changes its base class; that needs an R3 reload "
                          "(EI6c) while it has 1 live objects; regenerating them needs a "
                          "regeneration handler (bind the script session to a World)"));
    CHECK(scene.types.Stats().registeredTypes == types);
    CHECK(bench.CurrentRevision(counter) == 1);

    const sparks::BytecodeModule* const fewer[] = {first.modules[1]};
    bench.reason.Clear();
    CHECK(bench.runtime.ReloadModules(fewer, sparks::VmReloadExecutions::Cancel, bench.reason)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(bench.ReasonHas("module Main imports removed module Lib"));
    const sparks::BytecodeModule* const twice[] = {first.modules[1], first.modules[1]};
    bench.reason.Clear();
    CHECK(bench.runtime.ReloadModules(twice, sparks::VmReloadExecutions::Cancel, bench.reason)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(bench.ReasonHas("module 'Main' is requested twice"));
    CHECK(bench.runtime.RetiredModules() == 0);
    CHECK(bench.runtime.ClassCount() == 1);

    REQUIRE(bench.Tick(counter));
    CHECK(bench.Score(counter) == 1);
    auto changed = bench.Reload(lib);
    REQUIRE(Applied(changed, bench));
    REQUIRE(bench.Tick(counter));
    CHECK(bench.Score(counter) == 11);

    logs.Pump();
    CHECK(CapturedScriptLogs.Contains("Sparks reload rejected (Unsupported)"));
    CHECK(CapturedScriptLogs.Contains("previous revision kept"));
    CHECK(CapturedScriptLogs.Contains("Sparks reload applied: 2 modules, 0 added and 0 removed "
                                      "modules, 1 instances"));
}

// 정지 실행: Keep은 옛 revision 코드로 끝까지 가고(옛 Step 1 — 끝날 때까지 옛 revision을 쥔다,
// 프레임 끝에 놓는다), Cancel은 바뀐 함수를 import로 부르는 실행을 취소한다.
TEST(ScriptReload_KeepAndCancelExecutions) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Program first(allocator, scene, LibV1, MainV1);
    Program lib(allocator, scene, LibV2, MainV1);
    REQUIRE(first.built && lib.built);
    {
        Bench bench(allocator, scene);
        REQUIRE(bench.Start(first));
        const ObjectHandle counter = bench.Spawn();
        REQUIRE(!counter.IsNull());
        REQUIRE(bench.Later(counter));
        auto kept = bench.Reload(lib, sparks::VmReloadExecutions::Keep);
        REQUIRE(Applied(kept, bench));
        CHECK(kept.Value().vm.previous == 1);
        CHECK(kept.Value().vm.cancelled == 0);
        CHECK(kept.Value().released == 0);
        CHECK(bench.runtime.RetiredModules() == 2);
        REQUIRE(bench.runtime.Advance(Frame, Frame));
        CHECK(bench.Score(counter) == 1000);
        bench.runtime.NotifyFrameEnd();
        CHECK(bench.runtime.RetiredModules() == 0);
        REQUIRE(bench.Tick(counter));
        CHECK(bench.Score(counter) == 1010);
    }

    Bench bench(allocator, scene);
    REQUIRE(bench.Start(first));
    const ObjectHandle counter = bench.Spawn();
    REQUIRE(!counter.IsNull());
    REQUIRE(bench.Later(counter));
    auto cancelled = bench.Reload(lib, sparks::VmReloadExecutions::Cancel);
    REQUIRE(Applied(cancelled, bench));
    CHECK(cancelled.Value().vm.cancelled == 1);
    CHECK(cancelled.Value().vm.previous == 0);
    CHECK(cancelled.Value().released == 2);
    REQUIRE(bench.runtime.Advance(Frame, Frame));
    CHECK(bench.Score(counter) == 0);
}

// 공유 runtime: 본문만 다른 빌드는 공유 등록에 합류하고(등록 서명이 같다), 필드가 다른 빌드는
// 거부된다. 합류한 쪽도 R1 reload를 한다.
TEST(ScriptReload_SharedRuntimesJoin) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Program first(allocator, scene, LibV1, MainV1);
    Program body(allocator, scene, LibV2, MainV2);
    Program field(allocator, scene, LibV1, MainField, FieldManifest);
    REQUIRE(first.built && body.built && field.built);
    ScriptTypeShare share(allocator, scene.types);
    Bench owner(allocator, scene, &share);
    REQUIRE(owner.Start(first));
    {
        Bench other(allocator, scene, &share, 2);
        CHECK(other.Start(field).Error() == ErrorCode::InvalidArgument);
        CHECK(other.ReasonHas("loaded a build of it with other declarations or defaults"));
    }

    Bench joined(allocator, scene, &share, 3);
    REQUIRE(joined.Start(body));
    const ObjectHandle a = owner.Spawn();
    const ObjectHandle b = joined.Spawn();
    REQUIRE(!a.IsNull() && !b.IsNull());
    REQUIRE(owner.Tick(a));
    REQUIRE(joined.Tick(b));
    CHECK(owner.Score(a) == 1);
    CHECK(joined.Score(b) == 110);

    auto reloaded = owner.Reload(body);
    REQUIRE(Applied(reloaded, owner));
    CHECK(reloaded.Value().modules == 2);
    REQUIRE(owner.Tick(a));
    CHECK(owner.Score(a) == 111);
    auto back = joined.Reload(first);
    REQUIRE(Applied(back, joined));
    REQUIRE(joined.Tick(b));
    CHECK(joined.Score(b) == 111);

    // 함께 쓰는 등록의 R2는 공유 요청만 한다(32.22절 b5-D1 — 이전 revision 유지).
    CHECK(owner.Reload(field).Error() == ErrorCode::Unsupported);
    CHECK(owner.ReasonHas("is loaded by another runtime on the shared type registry; reload every "
                          "runtime with ScriptTypeShare::ReloadModules"));
    REQUIRE(owner.Tick(a));
    CHECK(owner.Score(a) == 221);
}

// 가상 호출과 본문 reload(41장 33.8.14): 기반 모듈(Lib)만 바꾸면 기반 기록의 메서드 표가 새 모듈로
// 다시 만들어져 물려받은 Plain과 Leaf의 base 호출이 새 Root.Step을 쓰고, 파생 모듈(Main)만 바꾸면
// Leaf 재정의가 새 본문이다. 다른 모듈 파생의 기록은 그대로 둔 채 기반 기록의 모듈만 바뀐다.
TEST(ScriptReload_VirtualCallsFollowBodies) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Program first(allocator, scene, VirtualLibV1, VirtualMainV1, VirtualManifest);
    Program lib(allocator, scene, VirtualLibV2, VirtualMainV1, VirtualManifest);
    Program main(allocator, scene, VirtualLibV2, VirtualMainV2, VirtualManifest);
    REQUIRE(first.built && lib.built && main.built);
    Bench bench(allocator, scene);
    REQUIRE(bench.Start(first));
    const ObjectHandle leaf = bench.Spawn(VirtualLeafType);
    const ObjectHandle plain = bench.Spawn(VirtualPlainType);
    REQUIRE(!leaf.IsNull() && !plain.IsNull());
    REQUIRE(bench.Tick(leaf) && bench.Tick(plain));
    CHECK(bench.Field(leaf, VirtualScoreId) == 11);
    CHECK(bench.Field(plain, VirtualScoreId) == 1);

    REQUIRE(Applied(bench.Reload(lib), bench));
    REQUIRE(bench.Tick(leaf) && bench.Tick(plain));
    CHECK(bench.Field(leaf, VirtualScoreId) == 12);
    CHECK(bench.Field(plain, VirtualScoreId) == 2);

    auto local = bench.Reload(main);
    REQUIRE(Applied(local, bench));
    CHECK(local.Value().modules == 1);
    REQUIRE(bench.Tick(leaf) && bench.Tick(plain));
    CHECK(bench.Field(leaf, VirtualScoreId) == 32);
    CHECK(bench.Field(plain, VirtualScoreId) == 2);
}

// 가상 호출과 R2 revision: Leaf에 필드를 더한 reload 뒤 같은 객체의 가상 호출이 새 기록(새
// Leaf.Step) 으로 간다.
TEST(ScriptReload_VirtualCallsAfterRevision) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Program first(allocator, scene, VirtualLibV1, VirtualMainV1, VirtualManifest);
    Program field(allocator, scene, VirtualLibV1, VirtualMainV3, VirtualExtraManifest);
    REQUIRE(first.built && field.built);
    Bench bench(allocator, scene);
    REQUIRE(bench.Start(first));
    const ObjectHandle leaf = bench.Spawn(VirtualLeafType);
    REQUIRE(!leaf.IsNull());
    REQUIRE(bench.Tick(leaf));
    CHECK(bench.Field(leaf, VirtualScoreId) == 11);
    const uint32 revision = bench.CurrentRevision(leaf);
    REQUIRE(Applied(bench.Reload(field), bench));
    CHECK(bench.CurrentRevision(leaf) > revision);
    REQUIRE(bench.Tick(leaf));
    CHECK(bench.Field(leaf, VirtualScoreId) == 41);
}

// 함께 쓰는 등록(ScriptTypeShare): 등록 runtime과 합류 runtime이 같은 클래스의 가상 호출을 각자의
// 모듈로 푼다(합류는 본문만 다른 build — Root.Step 2).
TEST(ScriptReload_VirtualCallsSharedRuntimes) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Program first(allocator, scene, VirtualLibV1, VirtualMainV1, VirtualManifest);
    Program body(allocator, scene, VirtualLibV2, VirtualMainV1, VirtualManifest);
    REQUIRE(first.built && body.built);
    ScriptTypeShare share(allocator, scene.types);
    Bench owner(allocator, scene, &share);
    REQUIRE(owner.Start(first));
    Bench joined(allocator, scene, &share, 2);
    REQUIRE(joined.Start(body));
    const ObjectHandle a = owner.Spawn(VirtualLeafType);
    const ObjectHandle b = joined.Spawn(VirtualLeafType);
    REQUIRE(!a.IsNull() && !b.IsNull());
    REQUIRE(owner.Tick(a));
    REQUIRE(joined.Tick(b));
    CHECK(owner.Field(a, VirtualScoreId) == 11);
    CHECK(joined.Field(b, VirtualScoreId) == 12);
}

// 할당 실패 전수: reload의 n번째 할당이 실패하면 OutOfMemory와 이전 revision 그대로(옛 Step —
// 쥔 옛 revision 없음), 상한 안에서 성공한다.
TEST(ScriptReload_AllocationFailures) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Program first(allocator, scene, LibV1, MainV1);
    Program lib(allocator, scene, LibV2, MainV1);
    REQUIRE(first.built && lib.built);
    bool applied = false;
    uint64 failures = 0;
    for (uint64 attempt = 1; !applied && attempt < MaxReloadAllocations; ++attempt) {
        Bench bench(allocator, scene, nullptr, 1, &failing);
        REQUIRE(bench.Start(first));
        const ObjectHandle counter = bench.Spawn();
        REQUIRE(!counter.IsNull());
        failing.FailOnAttempt(attempt);
        auto report = bench.Reload(lib);
        failing.DisableFailure();
        REQUIRE(bench.Tick(counter));
        if (report) {
            applied = true;
            CHECK(report.Value().modules == 2);
            CHECK(bench.Score(counter) == 10);
            continue;
        }

        ++failures;
        CHECK(report.Error() == ErrorCode::OutOfMemory);
        CHECK(bench.Score(counter) == 1);
        CHECK(bench.runtime.RetiredModules() == 0);
    }

    CHECK(applied);
    CHECK(failures > 0);
}

// R2 필드 변경(32.7절 EI6b1): 필드를 더하면 새 TypeSchema revision이 보이고(경로 읽기·쓰기가 새
// 필드에 닿는다) 붙은 객체는 새 revision으로 바뀌며 옛 revision은 회수된다. 쓴 필드 값은 그대로,
// 쓰지 않은 필드는 새 기본값이다. 필드를 지우면 경로가 닿지 않고, 기본값을 바꾸면 쓰지 않은
// 객체와 새 객체가 새 기본값이다.
TEST(ScriptReload_FieldChangesRevision) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Program first(allocator, scene, LibV1, MainV1);
    Program field(allocator, scene, LibV1, MainField, FieldManifest);
    Program initial(allocator, scene, LibV1, MainDefault);
    REQUIRE(first.built && field.built && initial.built);
    Bench bench(allocator, scene);
    REQUIRE(bench.Start(first));
    const ObjectHandle counter = bench.Spawn();
    const ObjectHandle idle = bench.Spawn();
    REQUIRE(!counter.IsNull() && !idle.IsNull());
    REQUIRE(bench.Tick(counter));
    CHECK(bench.Score(counter) == 1);
    CHECK(bench.Field(counter, ExtraId) == -1);
    const uint32 registered = scene.types.Stats().registeredTypes;

    auto added = bench.Reload(field);
    REQUIRE(Applied(added, bench));
    CHECK(added.Value().modules == 1);
    CHECK(added.Value().typeRevisions == 1);
    CHECK(added.Value().replacedObjects == 2);
    CHECK(added.Value().pendingReplacements == 0);
    CHECK(added.Value().addedClasses == 0);
    CHECK(added.Value().removedClasses == 0);
    CHECK(bench.CurrentRevision(counter) == 2);
    CHECK(bench.CurrentRevision(idle) == 2);
    CHECK(scene.types.Stats().registeredTypes == registered);
    CHECK(scene.types.Stats().retiredTypes == 0);
    CHECK(bench.runtime.RetiredClassRecords() == 0);
    CHECK(bench.Score(counter) == 1);
    CHECK(bench.Field(counter, ExtraId) == 0);
    REQUIRE(bench.SetField(counter, ExtraId, 4));
    CHECK(bench.Field(counter, ExtraId) == 4);
    REQUIRE(bench.Tick(counter));
    CHECK(bench.Score(counter) == 2);
    const ObjectHandle fresh = bench.Spawn();
    REQUIRE(!fresh.IsNull());
    CHECK(bench.CurrentRevision(fresh) == 2);
    CHECK(bench.Field(fresh, ExtraId) == 0);

    auto removed = bench.Reload(first);
    REQUIRE(Applied(removed, bench));
    CHECK(removed.Value().typeRevisions == 1);
    CHECK(removed.Value().replacedObjects == 3);
    CHECK(bench.CurrentRevision(counter) == 3);
    CHECK(bench.Score(counter) == 2);
    CHECK(bench.Field(counter, ExtraId) == -1);
    CHECK(scene.types.Stats().retiredTypes == 0);

    auto defaulted = bench.Reload(initial);
    REQUIRE(Applied(defaulted, bench));
    CHECK(defaulted.Value().typeRevisions == 1);
    CHECK(bench.Score(counter) == 2);
    CHECK(bench.Score(idle) == 5);
    const ObjectHandle later = bench.Spawn();
    REQUIRE(!later.IsNull());
    CHECK(bench.Score(later) == 5);
    REQUIRE(bench.Tick(later));
    CHECK(bench.Score(later) == 6);
}

// Sparks 파생 사슬: 기반에 필드를 더하면 파생도 revision이 되고(상속 필드를 싣는다) 파생 객체가
// 새 기반 필드를 새 기본값으로 읽는다. 파생의 쓴 필드는 그대로다.
TEST(ScriptReload_DerivedChainRevision) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Program first(allocator, scene, LibV1, ChainV1, ChainManifest);
    Program extra(allocator, scene, LibV1, ChainV2, ChainExtraManifest);
    REQUIRE(first.built && extra.built);
    Bench bench(allocator, scene);
    REQUIRE(bench.Start(first));
    const ObjectHandle special = bench.Spawn(SpecialType);
    REQUIRE(!special.IsNull());
    REQUIRE(bench.SetField(special, BonusId, 9));
    REQUIRE(bench.Tick(special));
    CHECK(bench.Score(special) == 1);

    auto reloaded = bench.Reload(extra);
    REQUIRE(Applied(reloaded, bench));
    CHECK(reloaded.Value().typeRevisions == 2);
    CHECK(reloaded.Value().replacedObjects == 1);
    CHECK(bench.CurrentRevision(special) == 2);
    CHECK(bench.Field(special, BonusId) == 9);
    CHECK(bench.Field(special, ExtraId) == 7);
    CHECK(bench.Score(special) == 1);
    REQUIRE(bench.Tick(special));
    CHECK(bench.Score(special) == 2);
    CHECK(scene.types.Stats().retiredTypes == 0);
    const ObjectHandle counter = bench.Spawn();
    REQUIRE(!counter.IsNull());
    CHECK(bench.Field(counter, ExtraId) == 7);
}

// 클래스 추가와 instance 없는 삭제: 바뀌지 않은 Counter는 R1로 남고(revision 그대로), 더한 클래스는
// 등록되어 만들 수 있으며, 지우면 해제된다. instance가 있는 클래스의 삭제는 VM 계획이 거부한다.
TEST(ScriptReload_AddAndRemoveClasses) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Program first(allocator, scene, LibV1, MainV1);
    Program add(allocator, scene, LibV1, MainAdd, AddManifest);
    REQUIRE(first.built && add.built);
    Bench bench(allocator, scene);
    REQUIRE(bench.Start(first));
    const ObjectHandle counter = bench.Spawn();
    REQUIRE(!counter.IsNull());
    const uint32 registered = scene.types.Stats().registeredTypes;

    auto added = bench.Reload(add);
    REQUIRE(Applied(added, bench));
    CHECK(added.Value().addedClasses == 1);
    CHECK(added.Value().typeRevisions == 0);
    CHECK(added.Value().replacedObjects == 0);
    CHECK(scene.types.Stats().registeredTypes == registered + 1);
    CHECK(bench.CurrentRevision(counter) == 1);

    auto removed = bench.Reload(first);
    REQUIRE(Applied(removed, bench));
    CHECK(removed.Value().removedClasses == 1);
    CHECK(scene.types.Stats().registeredTypes == registered);
    CHECK(scene.types.Acquire(MarkerType).Error() == ErrorCode::NotFound);
    CHECK(bench.runtime.RetiredClassRecords() == 0);

    REQUIRE(Applied(bench.Reload(add), bench));
    const ObjectHandle marker = bench.Spawn(MarkerType);
    REQUIRE(!marker.IsNull());
    CHECK(bench.Field(marker, MarkId) == 3);
    CHECK(bench.Reload(first).Error() == ErrorCode::Unsupported);
    CHECK(bench.Field(marker, MarkId) == 3);
    REQUIRE(bench.Tick(counter));
    CHECK(bench.Score(counter) == 1);
}

// Borrow 중인 객체는 교체 대기가 되고, Borrow가 끝난 뒤 프레임 끝에 새 revision으로 바뀌며 옛
// 기록이 놓인다. 기다리는 동안 옛 revision 함수표의 필드 연산은 FieldId로 새 기록의 필드를 찾고
// (앞에 필드가 끼어 번호가 밀려도 맞다 — b-D3), 지운 필드는 원인 로그와 함께 읽지 못한다.
TEST(ScriptReload_BorrowedObjectWaits) {
    ManualScriptLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Program first(allocator, scene, LibV1, MainV1);
    Program lead(allocator, scene, LibV1, MainLead, LeadManifest);
    REQUIRE(first.built && lead.built);
    Bench bench(allocator, scene);
    REQUIRE(bench.Start(first));
    const ObjectHandle counter = bench.Spawn();
    REQUIRE(!counter.IsNull());
    REQUIRE(bench.Tick(counter));
    {
        auto held = bench.registry.Resolve<MathTarget>(bench.access, counter);
        REQUIRE(held);
        auto reloaded = bench.Reload(lead);
        REQUIRE(Applied(reloaded, bench));
        CHECK(reloaded.Value().replacedObjects == 0);
        CHECK(reloaded.Value().pendingReplacements == 1);
        CHECK(bench.runtime.PendingReplacements() == 1);
        CHECK(bench.runtime.RetiredClassRecords() == 1);
        bench.runtime.NotifyFrameEnd();
        CHECK(bench.runtime.PendingReplacements() == 1);
        // 재시도가 아직 바꾸지 못했다(36-EI6f4.ko.md 32.113절 rm-D2).
        CHECK(bench.runtime.RetriedTypes().IsEmpty());
    }

    REQUIRE(bench.Tick(counter));
    CHECK(bench.CurrentRevision(counter) == 0);
    CHECK(bench.Score(counter) == 2);
    REQUIRE(bench.SetField(counter, ScoreId, 40));
    CHECK(bench.Score(counter) == 40);
    bench.runtime.NotifyFrameEnd();
    CHECK(bench.runtime.PendingReplacements() == 0);
    // 프레임 끝 재시도가 바꾼 클래스가 남고, 가져간 쪽이 비운다(다음 reload는 비우지 않는다).
    REQUIRE(bench.runtime.RetriedTypes().Size() == 1);
    CHECK(bench.runtime.RetriedTypes()[0] == CounterType);
    CHECK(!bench.runtime.RetriedTypesIncomplete());
    bench.runtime.ClearRetriedTypes();
    CHECK(bench.runtime.RetriedTypes().IsEmpty());
    CHECK(bench.runtime.RetiredClassRecords() == 0);
    CHECK(bench.CurrentRevision(counter) == 2);
    CHECK(bench.Field(counter, LeadId) == 6);
    CHECK(bench.Score(counter) == 40);
    CHECK(scene.types.Stats().retiredTypes == 0);

    // 지운 필드: 옛 revision 객체가 Lead를 물으면 읽지 못하고 원인을 남긴다.
    {
        auto held = bench.registry.Resolve<MathTarget>(bench.access, counter);
        REQUIRE(held);
        REQUIRE(Applied(bench.Reload(first), bench));
        CHECK(bench.runtime.PendingReplacements() == 1);
    }

    CHECK(bench.CurrentRevision(counter) == 0);
    CHECK(bench.Field(counter, LeadId) == -1);
    CHECK(bench.Score(counter) == 40);
    bench.runtime.NotifyFrameEnd();
    CHECK(bench.CurrentRevision(counter) == 3);
    CHECK(bench.Field(counter, LeadId) == -1);
    logs.Pump();
    CHECK(CapturedScriptLogs.Contains("Sparks field Lead of class Counter is no longer declared"));
}

// 수명 hook·`@tick` 변경(32.9절 EI6b2): Tick에 Interval을 주고, Tick을 지우고, 되돌린다. 객체마다
// 교체 직후 revision 관찰자가 교체 직전 revision의 Tick 기본값과 함께 불린다. 교체 대기 객체는
// 프레임 끝 교체 때 불리고, 대기 중 reload가 또 와도 그 객체가 실제로 가졌던 revision의 값이다.
// 이미 시작한 객체에 새로 생긴 Start는 돌지 않는다.
TEST(ScriptReload_HookRevision) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Program first(allocator, scene, LibV1, MainV1);
    Program tick(allocator, scene, LibV1, MainTick);
    Program none(allocator, scene, LibV1, MainNoTick);
    Program start(allocator, scene, LibV1, MainStart);
    REQUIRE(first.built && tick.built && none.built && start.built);
    Bench bench(allocator, scene);
    REQUIRE(bench.Start(first));
    Revised revised;
    bench.runtime.SetRevisionObserver(&ObserveRevision, &revised);
    const ObjectHandle a = bench.Spawn();
    const ObjectHandle b = bench.Spawn();
    REQUIRE(!a.IsNull() && !b.IsNull());
    const uint32 tickBit = ExternalLifecycleHookBit(ExternalLifecycleHook::Tick);
    CHECK((bench.Hooks(a) & tickBit) != 0);
    CHECK(bench.TickDefaults(a).set == 0);

    // Interval 추가: 두 객체 모두 교체·알림(옛 기본값 없음).
    auto interval = bench.Reload(tick);
    REQUIRE(Applied(interval, bench));
    CHECK(interval.Value().typeRevisions == 1);
    CHECK(interval.Value().replacedObjects == 2);
    CHECK(revised.count == 2);
    CHECK(revised.previous.set == 0);
    CHECK(bench.CurrentRevision(a) == 2);
    CHECK(bench.TickDefaults(a).set == ExternalTickIntervalSet);
    CHECK(bench.TickDefaults(a).intervalSeconds == 0.5);
    REQUIRE(bench.Tick(a));
    CHECK(bench.Score(a) == 1);

    // Tick 삭제: b는 Borrow 중이라 대기, 프레임 끝 교체 때 알림(옛 Interval 0.5).
    {
        auto held = bench.registry.Resolve<MathTarget>(bench.access, b);
        REQUIRE(held);
        auto removed = bench.Reload(none);
        REQUIRE(Applied(removed, bench));
        CHECK(removed.Value().replacedObjects == 1);
        CHECK(removed.Value().pendingReplacements == 1);
        CHECK(revised.count == 3);
        CHECK(revised.last == a);
        CHECK(revised.previous.set == ExternalTickIntervalSet);
        CHECK(revised.previous.intervalSeconds == 0.5);
        CHECK((bench.Hooks(a) & tickBit) == 0);
        CHECK(bench.TickDefaults(a).set == 0);
    }

    bench.runtime.NotifyFrameEnd();
    CHECK(revised.count == 4);
    CHECK(revised.last == b);
    CHECK(revised.previous.set == ExternalTickIntervalSet);
    CHECK((bench.Hooks(b) & tickBit) == 0);
    CHECK(bench.runtime.PendingReplacements() == 0);

    // 대기 중 reload 두 번: b의 알림은 b가 가졌던 revision(Tick 없음 — 기본값 없음)의 값 하나다.
    {
        auto held = bench.registry.Resolve<MathTarget>(bench.access, b);
        REQUIRE(held);
        REQUIRE(Applied(bench.Reload(tick), bench));
        CHECK(revised.count == 5);
        CHECK(revised.previous.set == 0);
        REQUIRE(Applied(bench.Reload(first), bench));
        CHECK(revised.count == 6);
        CHECK(revised.last == a);
        CHECK(revised.previous.set == ExternalTickIntervalSet);
        CHECK(bench.runtime.PendingReplacements() == 1);
    }

    bench.runtime.NotifyFrameEnd();
    CHECK(revised.count == 7);
    CHECK(revised.last == b);
    CHECK(revised.previous.set == 0);
    CHECK(bench.runtime.PendingReplacements() == 0);
    CHECK(bench.runtime.RetiredClassRecords() == 0);
    CHECK((bench.Hooks(b) & tickBit) != 0);
    CHECK(bench.TickDefaults(b).set == 0);

    // Start 추가: 이미 시작한 객체에는 돌지 않는다(Score 그대로).
    REQUIRE(bench.Tick(b));
    const int64 score = bench.Score(b);
    REQUIRE(Applied(bench.Reload(start), bench));
    CHECK(revised.count == 9);
    CHECK((bench.Hooks(b) & ExternalLifecycleHookBit(ExternalLifecycleHook::Start)) != 0);
    CHECK(bench.Score(b) == score);
    CHECK(scene.types.Stats().retiredTypes == 0);
}

// 정지한 Start의 hook을 지우면(32.9절 b2-D4) 실행은 취소되고 다시 부를 Start가 없다. reload 끝의
// SettleStarts가 Start 완료 관찰자를 불러 엔진의 Start 보류를 푼다.
TEST(ScriptReload_StartRemovedWhilePending) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Program start(allocator, scene, LibV1, MainStart);
    Program first(allocator, scene, LibV1, MainV1);
    REQUIRE(start.built && first.built);
    REQUIRE(start.HoldStart());
    Bench bench(allocator, scene);
    REQUIRE(bench.Start(start));
    uint32 started = 0;
    bench.runtime.SetStartObserver(&ObserveStart, &started);
    const ObjectHandle counter = bench.Spawn();
    REQUIRE(!counter.IsNull());
    REQUIRE(bench.Hook(counter, ExternalLifecycleHook::Start, false,
                       ExternalLifecycleOutcome::Pending));
    CHECK(started == 0);

    auto removed = bench.Reload(first);
    REQUIRE(Applied(removed, bench));
    CHECK(removed.Value().vm.cancelled == 1);
    CHECK(removed.Value().vm.restarted == 0);
    CHECK(started == 1);
    REQUIRE(bench.runtime.Advance(Frame, Frame));
    bench.runtime.SettleStarts();
    CHECK(started == 1);
    CHECK(bench.Score(counter) == 0);
}

// 노출 이벤트 변경(32.11절 EI6b3): Rang 앞에 Tolled를 더하면 instance의 엔진 구독이 새 사슬의 같은
// FieldId 이벤트로 옮겨 가 발행이 닿고, 교체 대기 객체의 옛 함수표는 FieldId로 맞는 이벤트를
// 찾는다. 새 이벤트도 구독할 수 있다. 매개변수 형식만 바꾼 Rang은 R2로 판정되고 그 구독은
// Warning 뒤 버려진다. 이벤트를 지우면 남은 구독을 Warning 뒤 버린다.
TEST(ScriptReload_EventRevision) {
    ManualScriptLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Program first(allocator, scene, LibV1, MainEvent, EventManifest);
    Program two(allocator, scene, LibV1, MainEventTwo, EventTwoManifest);
    Program wide(allocator, scene, LibV1, MainEventWide, EventTwoManifest);
    Program none(allocator, scene, LibV1, MainV1);
    REQUIRE(first.built && two.built && wide.built && none.built);
    EventProbe rang;
    EventProbe waiting;
    EventProbe tolled;
    {
        Bench bench(allocator, scene);
        REQUIRE(bench.Start(first));
        const ObjectHandle a = bench.Spawn();
        const ObjectHandle b = bench.Spawn();
        REQUIRE(!a.IsNull() && !b.IsNull());
        REQUIRE(bench.Subscribe(a, RangId, rang));
        REQUIRE(bench.Subscribe(b, RangId, waiting));
        REQUIRE(bench.Raise(a, RangId, 5));
        CHECK(rang.delivered == 1 && rang.last == 5);

        // Tolled 추가: a는 바로, b는 Borrow 중이라 교체 대기다.
        {
            auto held = bench.registry.Resolve<MathTarget>(bench.access, b);
            REQUIRE(held);
            auto added = bench.Reload(two);
            REQUIRE(Applied(added, bench));
            CHECK(added.Value().typeRevisions == 1);
            CHECK(added.Value().replacedObjects == 1);
            CHECK(added.Value().pendingReplacements == 1);
        }

        REQUIRE(bench.Raise(a, RangId, 6));
        CHECK(rang.delivered == 2 && rang.last == 6);
        CHECK(bench.CurrentRevision(b) == 0);
        REQUIRE(bench.Raise(b, RangId, 7)); // 옛 함수표 — FieldId로 Rang을 찾는다
        CHECK(waiting.delivered == 1 && waiting.last == 7);
        REQUIRE(bench.Subscribe(a, TolledId, tolled));
        REQUIRE(bench.Raise(a, TolledId, 8));
        CHECK(tolled.delivered == 1 && tolled.last == 8);
        CHECK(rang.delivered == 2);
        bench.runtime.NotifyFrameEnd();
        CHECK(bench.CurrentRevision(b) == 2);
        REQUIRE(bench.Raise(b, RangId, 9));
        CHECK(waiting.delivered == 2 && waiting.last == 9);
        CHECK(rang.released == 0 && waiting.released == 0);

        // 매개변수 형식만 바꿈: R2이고 Rang 구독은 버려진다(Tolled는 남는다). 교체 대기 b의 옛
        // 함수표는 int32 frame이라 바뀐 Rang에 넘기지 않는다(WrongContext).
        {
            auto held = bench.registry.Resolve<MathTarget>(bench.access, b);
            REQUIRE(held);
            auto widened = bench.Reload(wide);
            REQUIRE(Applied(widened, bench));
            CHECK(widened.Value().typeRevisions == 1);
            CHECK(widened.Value().pendingReplacements == 1);
        }

        CHECK(rang.released == 1 && waiting.released == 1);
        const RuntimeEventOps* stale = bench.EventOps(b, RangId);
        REQUIRE(stale != nullptr);
        CHECK(bench.Raise(*stale, b, 11).Error() == ErrorCode::WrongContext);
        bench.runtime.NotifyFrameEnd();
        CHECK(bench.CurrentRevision(b) == 3);
        REQUIRE(bench.Raise(a, TolledId, 10));
        CHECK(tolled.delivered == 2 && tolled.last == 10);
        CHECK(tolled.released == 0);

        // 이벤트 삭제: Tolled 구독은 Warning 뒤 버려진다.
        REQUIRE(Applied(bench.Reload(none), bench));
        CHECK(tolled.released == 1);
        CHECK(bench.EventOps(a, RangId) == nullptr);
        CHECK(bench.runtime.RetiredClassRecords() == 0);
        CHECK(scene.types.Stats().retiredTypes == 0);
    }

    logs.Pump();
    CHECK(CapturedScriptLogs.Contains("Sparks event 'Counter.Rang' changed its parameters"));
    CHECK(CapturedScriptLogs.Contains("Sparks event 'Counter.Tolled' was removed by the reload"));
    CHECK(CapturedScriptLogs.Contains("Sparks event Rang of class Counter changed its parameters"));
}

// R2 할당 실패 전수: n번째 할당이 실패하면 OutOfMemory와 이전 revision 그대로(새 객체도 옛
// schema — Extra 없음, 옛 기록을 쥐지 않는다, 되돌리기가 revision 번호를 쓰지 않는다 — 32.15절
// b4b-D2), 상한 안에서 성공한다.
TEST(ScriptReload_RevisionAllocationFailures) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Program first(allocator, scene, LibV1, MainV1);
    Program field(allocator, scene, LibV1, MainField, FieldManifest);
    REQUIRE(first.built && field.built);
    bool applied = false;
    uint64 failures = 0;
    for (uint64 attempt = 1; !applied && attempt < MaxReloadAllocations; ++attempt) {
        Bench bench(allocator, scene, nullptr, 1, &failing);
        REQUIRE(bench.Start(first));
        const ObjectHandle counter = bench.Spawn();
        REQUIRE(!counter.IsNull());
        REQUIRE(bench.Tick(counter));
        failing.FailOnAttempt(attempt);
        auto report = bench.Reload(field);
        failing.DisableFailure();
        REQUIRE(bench.Tick(counter));
        CHECK(bench.Score(counter) == 2);
        const ObjectHandle fresh = bench.Spawn();
        REQUIRE(!fresh.IsNull());
        if (report) {
            applied = true;
            CHECK(report.Value().typeRevisions == 1);
            CHECK(bench.CurrentRevision(counter) == 2);
            CHECK(bench.Field(counter, ExtraId) == 0);
            CHECK(bench.Field(fresh, ExtraId) == 0);
            continue;
        }

        ++failures;
        CHECK(report.Error() == ErrorCode::OutOfMemory);
        CHECK(bench.Field(counter, ExtraId) == -1);
        CHECK(bench.Field(fresh, ExtraId) == -1);
        CHECK(bench.CurrentRevision(counter) == 1);
        CHECK(bench.CurrentRevision(fresh) == 1);
        CHECK(scene.types.Stats().retiredTypes == 0);
        CHECK(bench.runtime.RetiredClassRecords() == 0);
        CHECK(bench.runtime.RetiredModules() == 0);
    }

    CHECK(applied);
    CHECK(failures > 0);
}

// Sparks struct revision(32.15절 EI6b4b2): 멤버를 더하면 struct가 새 TypeRegistry revision이 되고
// 그것을 쓰는 클래스도 R2다(필드 schema가 같아도). 붙은 객체·새 객체가 새 멤버를 새 기본값으로
// 읽고, 옛 struct·클래스 기록은 회수된다(옛 revision에 묶인 것이 없다). struct를 지우면 등록이
// 풀린다.
TEST(ScriptReload_StructRevision) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Program first(allocator, scene, LibV1, MainPairV1, PairManifest);
    Program second(allocator, scene, LibV1, MainPairV2, PairTwoManifest);
    Program gone(allocator, scene, LibV1, MainPairGone);
    REQUIRE(first.built && second.built && gone.built);
    Bench bench(allocator, scene);
    REQUIRE(bench.Start(first));
    const ObjectHandle counter = bench.Spawn();
    REQUIRE(!counter.IsNull());
    REQUIRE(bench.Tick(counter));
    CHECK(bench.Score(counter) == 3);
    CHECK(bench.Member(counter, PairFieldId, PairAId) == 2);
    CHECK(bench.Member(counter, PairFieldId, PairBId) == -1);
    CHECK(bench.ValueRevision(PairType, TypeKind::Struct) == 1);
    const uint32 registered = scene.types.Stats().registeredTypes;

    auto revised = bench.Reload(second);
    REQUIRE(Applied(revised, bench));
    CHECK(revised.Value().modules == 1);
    CHECK(revised.Value().typeRevisions == 1);
    CHECK(revised.Value().replacedObjects == 1);
    CHECK(bench.ValueRevision(PairType, TypeKind::Struct) == 2);
    CHECK(bench.CurrentRevision(counter) == 2);
    CHECK(scene.types.Stats().registeredTypes == registered);
    CHECK(scene.types.Stats().retiredTypes == 0);
    CHECK(scene.types.Stats().boundToRetired == 0);
    CHECK(bench.runtime.RetiredClassRecords() == 0);
    CHECK(bench.runtime.RetiredValueRecords() == 0);
    CHECK(bench.Score(counter) == 3);
    CHECK(bench.Member(counter, PairFieldId, PairAId) == 2);
    CHECK(bench.Member(counter, PairFieldId, PairBId) == 20);
    REQUIRE(bench.Tick(counter));
    CHECK(bench.Score(counter) == 26);
    const ObjectHandle fresh = bench.Spawn();
    REQUIRE(!fresh.IsNull());
    CHECK(bench.Member(fresh, PairFieldId, PairAId) == 1);
    CHECK(bench.Member(fresh, PairFieldId, PairBId) == 20);

    auto removed = bench.Reload(gone);
    REQUIRE(Applied(removed, bench));
    CHECK(removed.Value().typeRevisions == 1);
    CHECK(bench.ValueRevision(PairType, TypeKind::Struct) == 0);
    CHECK(scene.types.Stats().registeredTypes == registered - 1);
    CHECK(scene.types.Stats().retiredTypes == 0);
    CHECK(bench.runtime.RetiredValueRecords() == 0);
    CHECK(bench.Member(counter, PairFieldId, PairAId) == -1);
    REQUIRE(bench.Tick(counter));
    CHECK(bench.Score(counter) == 27);
}

// 교체 대기 중 struct revision(b4b-D5·D7): Borrow 중 객체는 옛 클래스 revision이라 형식이 바뀐
// struct 필드를 읽지 못하고 원인을 남긴다(다른 필드는 읽는다). 옛 struct 기록은 옛 클래스 기록이
// 쥐는 동안 남고, 프레임 끝 교체 뒤 사슬로 회수된다.
TEST(ScriptReload_StructRevisionPending) {
    ManualScriptLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Program first(allocator, scene, LibV1, MainPairV1, PairManifest);
    Program second(allocator, scene, LibV1, MainPairV2, PairTwoManifest);
    REQUIRE(first.built && second.built);
    Bench bench(allocator, scene);
    REQUIRE(bench.Start(first));
    const ObjectHandle counter = bench.Spawn();
    REQUIRE(!counter.IsNull());
    REQUIRE(bench.Tick(counter));
    {
        auto held = bench.registry.Resolve<MathTarget>(bench.access, counter);
        REQUIRE(held);
        auto reloaded = bench.Reload(second);
        REQUIRE(Applied(reloaded, bench));
        CHECK(reloaded.Value().pendingReplacements == 1);
        CHECK(bench.runtime.RetiredClassRecords() == 1);
        CHECK(bench.runtime.RetiredValueRecords() == 1);
    }

    CHECK(bench.CurrentRevision(counter) == 0);
    CHECK(bench.Member(counter, PairFieldId, PairAId) == -1);
    CHECK(bench.Score(counter) == 3);
    bench.runtime.NotifyFrameEnd();
    CHECK(bench.runtime.PendingReplacements() == 0);
    CHECK(bench.runtime.RetiredClassRecords() == 0);
    CHECK(bench.runtime.RetiredValueRecords() == 0);
    CHECK(scene.types.Stats().retiredTypes == 0);
    CHECK(bench.CurrentRevision(counter) == 2);
    CHECK(bench.Member(counter, PairFieldId, PairAId) == 2);
    CHECK(bench.Member(counter, PairFieldId, PairBId) == 20);
    CHECK(bench.Score(counter) == 3);
    logs.Pump();
    CHECK(CapturedScriptLogs.Contains("Sparks field P of class Counter changed its type"));
}

// Sparks enum revision(EI6b4b2): case를 더하면 enum이 새 revision이 되고 그것을 쓰는 클래스도
// R2다. 옛 기록은 회수되고, 쓴 필드 값은 case 이름으로 옮겨진다(EI6b4c1 — Calm의 번호가 0에서
// 1로 바뀌어도 Calm이다).
TEST(ScriptReload_EnumRevision) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Program first(allocator, scene, LibV1, MainModeV1, ModeManifest);
    Program second(allocator, scene, LibV1, MainModeV2, ModeTwoManifest);
    REQUIRE(first.built && second.built);
    Bench bench(allocator, scene);
    REQUIRE(bench.Start(first));
    const ObjectHandle counter = bench.Spawn();
    REQUIRE(!counter.IsNull());
    REQUIRE(bench.Tick(counter));
    CHECK(bench.Score(counter) == 1);
    CHECK(bench.ValueRevision(ModeType, TypeKind::Enum) == 1);

    auto revised = bench.Reload(second);
    REQUIRE(Applied(revised, bench));
    CHECK(revised.Value().typeRevisions == 1);
    CHECK(bench.ValueRevision(ModeType, TypeKind::Enum) == 2);
    CHECK(bench.CurrentRevision(counter) == 2);
    CHECK(scene.types.Stats().retiredTypes == 0);
    CHECK(scene.types.Stats().boundToRetired == 0);
    CHECK(bench.runtime.RetiredValueRecords() == 0);
    REQUIRE(bench.Tick(counter));
    CHECK(bench.Score(counter) == 11);
}

// 값 타입 되돌리기(b4b-D6): struct 변경과 받지 않는 기반 변경을 함께 하면 거부되고 struct는 옛
// revision 그대로다(revision 번호를 쓰지 않는다 — 다음 reload가 2). 그 뒤 struct 변경만은 된다.
TEST(ScriptReload_StructRevisionRollback) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Program first(allocator, scene, LibV1, MainPairV1, PairManifest);
    Program rebased(allocator, scene, LibV1, MainPairRebased, RebasedPairManifest);
    Program second(allocator, scene, LibV1, MainPairV2, PairTwoManifest);
    REQUIRE(first.built && rebased.built && second.built);
    Bench bench(allocator, scene);
    REQUIRE(bench.Start(first));
    const ObjectHandle counter = bench.Spawn();
    REQUIRE(!counter.IsNull());
    const uint32 registered = scene.types.Stats().registeredTypes;

    CHECK(bench.Reload(rebased).Error() == ErrorCode::Unsupported);
    CHECK(bench.ReasonHas("Sparks class 'Counter' changes its base class"));
    CHECK(bench.ValueRevision(PairType, TypeKind::Struct) == 1);
    CHECK(bench.CurrentRevision(counter) == 1);
    CHECK(scene.types.Stats().registeredTypes == registered);
    CHECK(scene.types.Stats().retiredTypes == 0);
    CHECK(bench.runtime.RetiredValueRecords() == 0);
    CHECK(bench.Member(counter, PairFieldId, PairBId) == -1);
    REQUIRE(bench.Tick(counter));
    CHECK(bench.Score(counter) == 3);

    auto revised = bench.Reload(second);
    REQUIRE(Applied(revised, bench));
    CHECK(bench.ValueRevision(PairType, TypeKind::Struct) == 2);
    CHECK(bench.Member(counter, PairFieldId, PairBId) == 20);
}

// struct revision 할당 실패 전수: n번째 할당이 실패하면 OutOfMemory와 struct·클래스 모두 이전
// revision 그대로(되돌리기가 옛 배치를 다시 지금 배치로 둔다), 상한 안에서 성공한다.
TEST(ScriptReload_StructAllocationFailures) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Program first(allocator, scene, LibV1, MainPairV1, PairManifest);
    Program second(allocator, scene, LibV1, MainPairV2, PairTwoManifest);
    REQUIRE(first.built && second.built);
    bool applied = false;
    uint64 failures = 0;
    for (uint64 attempt = 1; !applied && attempt < MaxReloadAllocations; ++attempt) {
        Bench bench(allocator, scene, nullptr, 1, &failing);
        REQUIRE(bench.Start(first));
        const ObjectHandle counter = bench.Spawn();
        REQUIRE(!counter.IsNull());
        REQUIRE(bench.Tick(counter));
        failing.FailOnAttempt(attempt);
        auto report = bench.Reload(second);
        failing.DisableFailure();
        const ObjectHandle fresh = bench.Spawn();
        REQUIRE(!fresh.IsNull());
        if (report) {
            applied = true;
            CHECK(bench.ValueRevision(PairType, TypeKind::Struct) == 2);
            CHECK(bench.Member(counter, PairFieldId, PairAId) == 2);
            CHECK(bench.Member(counter, PairFieldId, PairBId) == 20);
            CHECK(bench.Member(fresh, PairFieldId, PairBId) == 20);
            continue;
        }

        ++failures;
        CHECK(report.Error() == ErrorCode::OutOfMemory);
        CHECK(bench.ValueRevision(PairType, TypeKind::Struct) == 1);
        CHECK(bench.CurrentRevision(counter) == 1);
        CHECK(bench.Member(fresh, PairFieldId, PairAId) == 1);
        CHECK(bench.Member(fresh, PairFieldId, PairBId) == -1);
        CHECK(scene.types.Stats().retiredTypes == 0);
        CHECK(bench.runtime.RetiredValueRecords() == 0);
        CHECK(bench.Member(counter, PairFieldId, PairAId) == 2);
        REQUIRE(bench.Tick(counter));
        CHECK(bench.Score(counter) == 7);
    }

    CHECK(applied);
    CHECK(failures > 0);
}

// 공유 등록 R2(32.22절 EI6b5c): 한 요청이 모든 runtime을 옮긴다 — 모듈을 넣은 첫 runtime이
// TypeRegistry revision을 등록하고 다른 runtime은 합류한다. 두 runtime의 객체가 새 필드를 새
// 기본값으로 읽고 옛 기록은 회수된다. runtime 하나만의 R2는 공유 요청으로 안내한다.
TEST(ScriptReload_SharedFieldRevision) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Program first(allocator, scene, LibV1, MainV1);
    Program field(allocator, scene, LibV1, MainField, FieldManifest);
    REQUIRE(first.built && field.built);
    ScriptTypeShare share(allocator, scene.types);
    Bench owner(allocator, scene, &share);
    Bench joined(allocator, scene, &share, 2);
    REQUIRE(owner.Start(first));
    REQUIRE(joined.Start(first));
    const ObjectHandle a = owner.Spawn();
    const ObjectHandle b = joined.Spawn();
    REQUIRE(!a.IsNull() && !b.IsNull());
    REQUIRE(owner.Tick(a));
    REQUIRE(joined.Tick(b));
    const uint32 registered = scene.types.Stats().registeredTypes;

    CHECK(owner.Reload(field).Error() == ErrorCode::Unsupported);
    CHECK(owner.ReasonHas("reload every runtime with ScriptTypeShare::ReloadModules"));
    CHECK(owner.CurrentRevision(a) == 1);

    auto revised = ShareReload(share, owner, field);
    REQUIRE(Applied(revised, owner));
    CHECK(revised.Value().modules == 2);
    CHECK(revised.Value().typeRevisions == 2);
    // 각 runtime의 revisedTypes는 자기 클래스 기록의 revision이다(35장 32.110절 — 사슬 합계·중복
    // 아님).
    REQUIRE(owner.runtime.LastRevisedTypes().Size() == 1);
    CHECK(owner.runtime.LastRevisedTypes()[0] == CounterType);
    REQUIRE(joined.runtime.LastRevisedTypes().Size() == 1);
    CHECK(joined.runtime.LastRevisedTypes()[0] == CounterType);
    CHECK(revised.Value().replacedObjects == 2);
    CHECK(revised.Value().pendingReplacements == 0);
    CHECK(owner.CurrentRevision(a) == 2);
    CHECK(joined.CurrentRevision(b) == 2);
    CHECK(scene.types.Stats().registeredTypes == registered);
    CHECK(scene.types.Stats().retiredTypes == 0);
    CHECK(owner.runtime.RetiredClassRecords() == 0);
    CHECK(joined.runtime.RetiredClassRecords() == 0);
    CHECK(owner.Field(a, ExtraId) == 0);
    CHECK(joined.Field(b, ExtraId) == 0);
    REQUIRE(owner.SetField(a, ExtraId, 4));
    CHECK(owner.Field(a, ExtraId) == 4);
    CHECK(joined.Field(b, ExtraId) == 0);
    REQUIRE(owner.Tick(a));
    REQUIRE(joined.Tick(b));
    CHECK(owner.Score(a) == 2);
    CHECK(joined.Score(b) == 2);
    const ObjectHandle fresh = joined.Spawn();
    REQUIRE(!fresh.IsNull());
    CHECK(joined.CurrentRevision(fresh) == 2);
    CHECK(joined.Field(fresh, ExtraId) == 0);

    auto back = ShareReload(share, joined, first);
    REQUIRE(Applied(back, joined));
    CHECK(back.Value().typeRevisions == 2);
    CHECK(back.Value().replacedObjects == 3);
    CHECK(owner.CurrentRevision(a) == 3);
    CHECK(joined.CurrentRevision(b) == 3);
    CHECK(owner.Field(a, ExtraId) == -1);
    CHECK(joined.Score(b) == 2);
    CHECK(scene.types.Stats().retiredTypes == 0);
    CHECK(owner.runtime.RetiredClassRecords() == 0);
    CHECK(joined.runtime.RetiredClassRecords() == 0);
}

// 등록 넘겨받기(32.22절 b5-D4): 등록 runtime이 사슬 뒤에 있으면 앞 runtime(lead)이 그 기록의
// token으로 revision을 등록하고 확정에서 등록을 넘겨받는다. 그 뒤 어느 순서로 떠나도 마지막
// runtime이 타입을 푼다.
TEST(ScriptReload_SharedRegistrationMoves) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Program first(allocator, scene, LibV1, MainV1);
    Program field(allocator, scene, LibV1, MainField, FieldManifest);
    REQUIRE(first.built && field.built);
    const uint32 baseline = scene.types.Stats().registeredTypes;
    for (uint32 order = 0; order < 2; ++order) {
        ScriptTypeShare share(allocator, scene.types);
        UniquePtr<Bench> lead = MakeBench(allocator, scene, share, 1);
        UniquePtr<Bench> registrant = MakeBench(allocator, scene, share, 2);
        REQUIRE(lead && registrant);
        REQUIRE(registrant->Start(first));
        REQUIRE(lead->Start(first));
        const ObjectHandle a = lead->Spawn();
        const ObjectHandle b = registrant->Spawn();
        REQUIRE(!a.IsNull() && !b.IsNull());

        auto revised = ShareReload(share, *lead, field);
        REQUIRE(Applied(revised, *lead));
        CHECK(lead->CurrentRevision(a) == 2);
        CHECK(registrant->CurrentRevision(b) == 2);
        CHECK(registrant->Field(b, ExtraId) == 0);
        CHECK(scene.types.Stats().retiredTypes == 0);
        CHECK(lead->runtime.RetiredClassRecords() == 0);
        CHECK(registrant->runtime.RetiredClassRecords() == 0);
        auto back = ShareReload(share, *registrant, first);
        REQUIRE(Applied(back, *registrant));
        CHECK(lead->CurrentRevision(a) == 3);
        CHECK(registrant->CurrentRevision(b) == 3);

        if (order == 0) {
            lead.Reset();
            REQUIRE(registrant->Tick(b));
            CHECK(registrant->Score(b) == 1);
            registrant.Reset();
        } else {
            registrant.Reset();
            REQUIRE(lead->Tick(a));
            CHECK(lead->Score(a) == 1);
            lead.Reset();
        }

        CHECK(share.ModuleCount() == 0);
        CHECK(share.ClassCount() == 0);
        CHECK(scene.types.Stats().registeredTypes == baseline);
        CHECK(scene.types.Stats().retiredTypes == 0);
    }
}

// 고아 등록(32.22절 b5-D4): 등록 runtime이 떠난 뒤 남은 runtime 둘을 한 요청으로 옮긴다 — lead가
// 공유 객체의 고아 기록 token으로 revision을 등록하고 그 기록을 넘겨받는다. 남은 runtime 하나와
// 고아만 있어도 runtime 하나만의 R2는 공유 요청으로 안내하고, 공유 요청은 그 하나를 옮긴다.
TEST(ScriptReload_SharedOrphanRevision) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Program first(allocator, scene, LibV1, MainV1);
    Program field(allocator, scene, LibV1, MainField, FieldManifest);
    REQUIRE(first.built && field.built);
    const uint32 baseline = scene.types.Stats().registeredTypes;
    ScriptTypeShare share(allocator, scene.types);
    UniquePtr<Bench> registrant = MakeBench(allocator, scene, share, 1);
    UniquePtr<Bench> left = MakeBench(allocator, scene, share, 2);
    UniquePtr<Bench> right = MakeBench(allocator, scene, share, 3);
    REQUIRE(registrant && left && right);
    REQUIRE(registrant->Start(first));
    REQUIRE(left->Start(first));
    REQUIRE(right->Start(first));
    const ObjectHandle a = left->Spawn();
    const ObjectHandle b = right->Spawn();
    REQUIRE(!a.IsNull() && !b.IsNull());
    REQUIRE(left->Tick(a));
    REQUIRE(right->Tick(b));
    registrant.Reset();
    CHECK(share.ModuleCount() == 2);

    auto revised = ShareReload(share, *left, field);
    REQUIRE(Applied(revised, *left));
    CHECK(revised.Value().typeRevisions == 2);
    CHECK(left->CurrentRevision(a) == 2);
    CHECK(right->CurrentRevision(b) == 2);
    CHECK(left->Field(a, ExtraId) == 0);
    CHECK(right->Field(b, ExtraId) == 0);
    CHECK(scene.types.Stats().retiredTypes == 0);
    CHECK(left->runtime.RetiredClassRecords() == 0);
    CHECK(right->runtime.RetiredClassRecords() == 0);

    left.Reset();
    CHECK(right->Reload(first).Error() == ErrorCode::Unsupported);
    CHECK(right->ReasonHas("reload every runtime with ScriptTypeShare::ReloadModules"));
    CHECK(right->CurrentRevision(b) == 2);
    auto alone = ShareReload(share, *right, first);
    REQUIRE(Applied(alone, *right));
    CHECK(alone.Value().typeRevisions == 1);
    CHECK(right->CurrentRevision(b) == 3);
    CHECK(right->Field(b, ExtraId) == -1);
    REQUIRE(right->Tick(b));
    CHECK(right->Score(b) == 2);
    CHECK(scene.types.Stats().retiredTypes == 0);
    CHECK(right->runtime.RetiredClassRecords() == 0);

    right.Reset();
    CHECK(share.ModuleCount() == 0);
    CHECK(share.ClassCount() == 0);
    CHECK(scene.types.Stats().registeredTypes == baseline);
}

// 한 runtime이 거부하면(지운 클래스의 instance — 그 runtime의 VM 계획) 모든 runtime이 이전
// revision 그대로다(32.22절 b5-D3): lead가 등록한 Counter revision을 되돌리고(번호를 쓰지 않는다)
// Marker 등록도 남는다. 공유 요청의 모듈 목록 검사도 본다.
TEST(ScriptReload_SharedRefusalKeepsAll) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Program add(allocator, scene, LibV1, MainAdd, AddManifest);
    Program field(allocator, scene, LibV1, MainField, FieldManifest);
    REQUIRE(add.built && field.built);
    ScriptTypeShare share(allocator, scene.types);
    Bench owner(allocator, scene, &share);
    Bench joined(allocator, scene, &share, 2);
    REQUIRE(owner.Start(add));
    REQUIRE(joined.Start(add));
    const ObjectHandle counter = owner.Spawn();
    const ObjectHandle marker = joined.Spawn(MarkerType);
    REQUIRE(!counter.IsNull() && !marker.IsNull());
    const uint32 registered = scene.types.Stats().registeredTypes;

    CHECK(ShareReload(share, owner, field).Error() == ErrorCode::Unsupported);
    CHECK(owner.CurrentRevision(counter) == 1);
    CHECK(joined.CurrentRevision(marker) == 1);
    CHECK(owner.Field(counter, ExtraId) == -1);
    CHECK(scene.types.Stats().registeredTypes == registered);
    CHECK(scene.types.Stats().retiredTypes == 0);
    CHECK(scene.types.Acquire(MarkerType));
    CHECK(joined.Field(marker, MarkId) == 3);
    CHECK(owner.runtime.RetiredClassRecords() == 0);
    CHECK(joined.runtime.RetiredClassRecords() == 0);
    CHECK(owner.runtime.RetiredModules() == 0);
    CHECK(joined.runtime.RetiredModules() == 0);
    REQUIRE(owner.Tick(counter));
    CHECK(owner.Score(counter) == 1);
    const ObjectHandle other = owner.Spawn(MarkerType);
    REQUIRE(!other.IsNull());
    CHECK(owner.Field(other, MarkId) == 3);

    const sparks::BytecodeModule* const fewer[] = {field.modules[1]};
    owner.reason.Clear();
    CHECK(share.ReloadModules(fewer, sparks::VmReloadExecutions::Cancel, owner.reason).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(owner.ReasonHas("module Main imports removed module Lib"));
    const sparks::BytecodeModule* const extra[] = {field.modules[0], field.modules[1],
                                                   add.modules[0]};
    owner.reason.Clear();
    CHECK(share.ReloadModules(extra, sparks::VmReloadExecutions::Cancel, owner.reason).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(owner.ReasonHas("module 'Lib' is requested twice"));
    CHECK(owner.CurrentRevision(counter) == 1);
}

// 공유 값 타입 revision(32.22절 b5-D3): Sparks struct·enum revision도 lead가 등록하고 합류
// runtime은 그 revision을 쓴다. 두 runtime의 객체가 새 멤버를 읽고 옛 기록은 회수된다. struct를
// 지우면 등록이 풀린다.
TEST(ScriptReload_SharedValueRevision) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Program first(allocator, scene, LibV1, MainPairV1, PairManifest);
    Program second(allocator, scene, LibV1, MainPairV2, PairTwoManifest);
    Program gone(allocator, scene, LibV1, MainPairGone);
    Program calm(allocator, scene, LibV1, MainModeV1, ModeManifest);
    Program wild(allocator, scene, LibV1, MainModeV2, ModeTwoManifest);
    REQUIRE(first.built && second.built && gone.built && calm.built && wild.built);
    {
        ScriptTypeShare share(allocator, scene.types);
        Bench owner(allocator, scene, &share);
        Bench joined(allocator, scene, &share, 2);
        REQUIRE(owner.Start(first));
        REQUIRE(joined.Start(first));
        const ObjectHandle a = owner.Spawn();
        const ObjectHandle b = joined.Spawn();
        REQUIRE(!a.IsNull() && !b.IsNull());
        REQUIRE(owner.Tick(a));
        REQUIRE(joined.Tick(b));
        const uint32 registered = scene.types.Stats().registeredTypes;

        auto revised = ShareReload(share, owner, second);
        REQUIRE(Applied(revised, owner));
        CHECK(revised.Value().typeRevisions == 2);
        CHECK(owner.ValueRevision(PairType, TypeKind::Struct) == 2);
        CHECK(owner.CurrentRevision(a) == 2);
        CHECK(joined.CurrentRevision(b) == 2);
        CHECK(scene.types.Stats().registeredTypes == registered);
        CHECK(scene.types.Stats().retiredTypes == 0);
        CHECK(scene.types.Stats().boundToRetired == 0);
        CHECK(owner.runtime.RetiredValueRecords() == 0);
        CHECK(joined.runtime.RetiredValueRecords() == 0);
        CHECK(owner.Member(a, PairFieldId, PairBId) == 20);
        CHECK(joined.Member(b, PairFieldId, PairAId) == 2);
        CHECK(joined.Member(b, PairFieldId, PairBId) == 20);
        REQUIRE(owner.Tick(a));
        REQUIRE(joined.Tick(b));
        CHECK(owner.Score(a) == 26);
        CHECK(joined.Score(b) == 26);

        auto removed = ShareReload(share, joined, gone);
        REQUIRE(Applied(removed, joined));
        CHECK(owner.ValueRevision(PairType, TypeKind::Struct) == 0);
        CHECK(scene.types.Stats().registeredTypes == registered - 1);
        CHECK(scene.types.Stats().retiredTypes == 0);
        CHECK(owner.runtime.RetiredValueRecords() == 0);
        CHECK(joined.runtime.RetiredValueRecords() == 0);
        CHECK(joined.Member(b, PairFieldId, PairAId) == -1);
        REQUIRE(joined.Tick(b));
        CHECK(joined.Score(b) == 27);
    }

    ScriptTypeShare share(allocator, scene.types);
    Bench owner(allocator, scene, &share);
    Bench joined(allocator, scene, &share, 2);
    REQUIRE(owner.Start(calm));
    REQUIRE(joined.Start(calm));
    const ObjectHandle a = owner.Spawn();
    const ObjectHandle b = joined.Spawn();
    REQUIRE(!a.IsNull() && !b.IsNull());
    REQUIRE(owner.Tick(a));
    REQUIRE(joined.Tick(b));
    auto revised = ShareReload(share, owner, wild);
    REQUIRE(Applied(revised, owner));
    CHECK(owner.ValueRevision(ModeType, TypeKind::Enum) == 2);
    CHECK(owner.CurrentRevision(a) == 2);
    CHECK(joined.CurrentRevision(b) == 2);
    CHECK(scene.types.Stats().retiredTypes == 0);
    CHECK(joined.runtime.RetiredValueRecords() == 0);
    REQUIRE(owner.Tick(a));
    REQUIRE(joined.Tick(b));
    CHECK(owner.Score(a) == 11);
    CHECK(joined.Score(b) == 11);
}

// 공유 요청 할당 실패 전수: n번째 할당이 실패하면(어느 runtime이든) OutOfMemory와 모든 runtime이
// 이전 revision 그대로이고(lead가 struct·클래스 revision을 되돌린다), 상한 안에서 성공한다.
TEST(ScriptReload_SharedAllocationFailures) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Program first(allocator, scene, LibV1, MainPairV1, PairManifest);
    Program second(allocator, scene, LibV1, MainPairV2, PairTwoManifest);
    REQUIRE(first.built && second.built);
    bool applied = false;
    uint64 failures = 0;
    for (uint64 attempt = 1; !applied && attempt < MaxReloadAllocations; ++attempt) {
        ScriptTypeShare share(failing, scene.types);
        Bench owner(allocator, scene, &share, 1, &failing);
        Bench joined(allocator, scene, &share, 2, &failing);
        REQUIRE(owner.Start(first));
        REQUIRE(joined.Start(first));
        const ObjectHandle a = owner.Spawn();
        const ObjectHandle b = joined.Spawn();
        REQUIRE(!a.IsNull() && !b.IsNull());
        REQUIRE(owner.Tick(a));
        REQUIRE(joined.Tick(b));
        failing.FailOnAttempt(attempt);
        auto report = ShareReload(share, owner, second);
        failing.DisableFailure();
        if (report) {
            applied = true;
            CHECK(owner.ValueRevision(PairType, TypeKind::Struct) == 2);
            CHECK(owner.CurrentRevision(a) == 2);
            CHECK(joined.CurrentRevision(b) == 2);
            CHECK(owner.Member(a, PairFieldId, PairBId) == 20);
            CHECK(joined.Member(b, PairFieldId, PairBId) == 20);
            continue;
        }

        ++failures;
        CHECK(report.Error() == ErrorCode::OutOfMemory);
        CHECK(owner.ValueRevision(PairType, TypeKind::Struct) == 1);
        CHECK(owner.CurrentRevision(a) == 1);
        CHECK(joined.CurrentRevision(b) == 1);
        CHECK(joined.Member(b, PairFieldId, PairBId) == -1);
        CHECK(scene.types.Stats().retiredTypes == 0);
        CHECK(owner.runtime.RetiredClassRecords() == 0);
        CHECK(joined.runtime.RetiredClassRecords() == 0);
        CHECK(owner.runtime.RetiredValueRecords() == 0);
        CHECK(joined.runtime.RetiredValueRecords() == 0);
        CHECK(owner.runtime.RetiredModules() == 0);
        CHECK(joined.runtime.RetiredModules() == 0);
        REQUIRE(owner.Tick(a));
        REQUIRE(joined.Tick(b));
        CHECK(owner.Score(a) == 7);
        CHECK(joined.Score(b) == 7);
    }

    CHECK(applied);
    CHECK(failures > 0);
}

// R3 모양 변경 — instance 없음(30장 32.30절 EI6c1): 기반 클래스를 바꾼 revision은 instance가
// 없으면 새 revision으로 등록되고(새 기반 클래스 추가), 새 객체는 새 기반 필드를 갖는다. instance가
// 생긴 뒤 기반을 되돌리면 Unsupported다(재생성 — EI6c4).
TEST(ScriptReload_R3WithoutInstances) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Program first(allocator, scene, LibV1, MainV1);
    Program rebased(allocator, scene, LibV1, MainRebase, RebaseManifest);
    REQUIRE(first.built && rebased.built);
    Bench bench(allocator, scene);
    REQUIRE(bench.Start(first));

    auto applied = bench.Reload(rebased);
    REQUIRE(Applied(applied, bench));
    CHECK(applied.Value().typeRevisions == 1);
    CHECK(applied.Value().addedClasses == 1);
    const ObjectHandle counter = bench.Spawn();
    REQUIRE(!counter.IsNull());
    CHECK(bench.CurrentRevision(counter) == 2);
    REQUIRE(bench.Tick(counter));
    CHECK(bench.Score(counter) == 1);
    CHECK(bench.Field(counter, LevelId) == 0);

    CHECK(bench.Reload(first).Error() == ErrorCode::Unsupported);
    CHECK(bench.ReasonHas("changes its base class; that needs an R3 reload (EI6c) while it has 1 "
                          "live objects"));
    CHECK(bench.CurrentRevision(counter) == 2);
}

// 모듈 추가(32.26절 b6-D2): 요청에 새 경로가 있으면 그 모듈을 링크하고 VM session에 넣고 클래스와
// 선언 struct를 등록한다. 같은 reload에서 바뀐 Lib의 새 revision을 부르고, 그 클래스 객체를 만들 수
// 있다. 같은 목록의 다음 reload는 바뀐 것이 없다.
TEST(ScriptReload_AddsModule) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Program first(allocator, scene, LibV1, MainV1);
    Program gem(allocator, scene, LibV2, ExtraV1, GemManifest, "Extra.spark");
    REQUIRE(first.built && gem.built);
    Bench bench(allocator, scene);
    REQUIRE(bench.Start(first));
    const ObjectHandle counter = bench.Spawn();
    REQUIRE(!counter.IsNull());
    const usize types = scene.types.Stats().registeredTypes;
    CHECK(!scene.types.Acquire(GemType));

    const sparks::BytecodeModule* const program[] = {gem.modules[0], first.modules[1],
                                                     gem.modules[1]};
    auto added = ReloadList(bench, program);
    REQUIRE(Applied(added, bench));
    CHECK(added.Value().addedModules == 1);
    CHECK(added.Value().removedModules == 0);
    CHECK(added.Value().addedClasses == 1);
    CHECK(added.Value().modules == 2);
    CHECK(scene.types.Stats().registeredTypes == types + 2);
    CHECK(bench.runtime.ClassCount() == 2);
    CHECK(bench.ValueRevision(GlintType, TypeKind::Struct) == 1);
    REQUIRE(bench.Tick(counter));
    CHECK(bench.Score(counter) == 10);
    const ObjectHandle shiny = bench.Spawn(GemType);
    REQUIRE(!shiny.IsNull());
    REQUIRE(bench.Tick(shiny));
    CHECK(bench.Field(shiny, ShineId) == 16);
    CHECK(bench.Member(shiny, GemGlintId, GlintAId) == 1);

    auto same = ReloadList(bench, program);
    REQUIRE(Applied(same, bench));
    CHECK(same.Value().modules == 0);
    CHECK(same.Value().addedModules == 0);
    CHECK(bench.runtime.ClassCount() == 2);
}

// 모듈 제거(32.26절 b6-D3): 요청에 없는 경로의 모듈은 지운다. 그 클래스 instance가 있으면 거부이고
// (이전 revision 유지), 객체를 회수하면 클래스·struct 등록이 풀리고 VM 모듈과 옛 revision 기록이
// 놓인다. 지운 경로는 다시 더할 수 있다.
TEST(ScriptReload_RemovesModule) {
    ManualScriptLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Program first(allocator, scene, LibV1, MainV1);
    Program gem(allocator, scene, LibV1, ExtraV1, GemManifest, "Extra.spark");
    REQUIRE(first.built && gem.built);
    Bench bench(allocator, scene);
    REQUIRE(bench.Start(first));
    const usize types = scene.types.Stats().registeredTypes;
    const sparks::BytecodeModule* const program[] = {first.modules[0], first.modules[1],
                                                     gem.modules[1]};
    REQUIRE(Applied(ReloadList(bench, program), bench));
    const ObjectHandle shiny = bench.Spawn(GemType);
    REQUIRE(!shiny.IsNull());
    REQUIRE(bench.Tick(shiny));
    CHECK(bench.Field(shiny, ShineId) == 7);

    CHECK(bench.Reload(first).Error() == ErrorCode::Unsupported);
    CHECK(bench.ReasonHas("class Gem of removed module Extra has instances (they need a "
                          "respawn)"));
    CHECK(scene.types.Stats().registeredTypes == types + 2);
    CHECK(bench.runtime.ClassCount() == 2);
    REQUIRE(bench.Tick(shiny));
    CHECK(bench.Field(shiny, ShineId) == 9);

    REQUIRE(Destroy(bench, shiny));
    auto removed = bench.Reload(first);
    REQUIRE(Applied(removed, bench));
    CHECK(removed.Value().removedModules == 1);
    CHECK(removed.Value().addedModules == 0);
    CHECK(removed.Value().removedClasses == 1);
    CHECK(removed.Value().modules == 0);
    CHECK(scene.types.Stats().registeredTypes == types);
    CHECK(scene.types.Stats().retiredTypes == 0);
    CHECK(!scene.types.Acquire(GemType));
    CHECK(bench.ValueRevision(GlintType, TypeKind::Struct) == 0);
    CHECK(bench.runtime.ClassCount() == 1);
    CHECK(bench.runtime.RetiredModules() == 0);
    CHECK(bench.runtime.RetiredClassRecords() == 0);
    CHECK(bench.runtime.RetiredValueRecords() == 0);
    // 회수는 쥔 것 없는 counter도 거뒀다 — 남은 Main 클래스로 새로 만든다.
    const ObjectHandle second = bench.Spawn();
    REQUIRE(!second.IsNull());
    REQUIRE(bench.Tick(second));
    CHECK(bench.Score(second) == 1);

    auto again = ReloadList(bench, program);
    REQUIRE(Applied(again, bench));
    CHECK(again.Value().addedModules == 1);
    const ObjectHandle fresh = bench.Spawn(GemType);
    REQUIRE(!fresh.IsNull());
    REQUIRE(bench.Tick(fresh));
    CHECK(bench.Field(fresh, ShineId) == 7);

    logs.Pump();
    CHECK(CapturedScriptLogs.Contains("1 added and 0 removed modules"));
    CHECK(CapturedScriptLogs.Contains("0 added and 1 removed modules"));
    CHECK(!CapturedScriptLogs.Contains("still holds it"));
}

// 거부가 되풀이되는 모듈 제거: 객체가 남은 동안 같은 제거를 몇 번 해도 등록·host 묶음·기다리는
// 기록이 늘지 않고 객체는 계속 돈다. 객체가 사라지면 바로 다음 제거가 끝난다.
TEST(ScriptReload_RepeatedModuleRemovalRefusals) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Program first(allocator, scene, LibV1, MainV1);
    Program gem(allocator, scene, LibV1, ExtraV1, GemManifest, "Extra.spark");
    REQUIRE(first.built && gem.built);
    Bench bench(allocator, scene);
    REQUIRE(bench.Start(first));
    const usize types = scene.types.Stats().registeredTypes;
    const sparks::BytecodeModule* const program[] = {first.modules[0], first.modules[1],
                                                     gem.modules[1]};
    REQUIRE(Applied(ReloadList(bench, program), bench));
    const ObjectHandle shiny = bench.Spawn(GemType);
    REQUIRE(!shiny.IsNull());
    const usize bindings = bench.runtime.Host().BindingCount();
    const usize scriptClasses = bench.runtime.Host().ScriptClassCount();
    const uint32 revision = bench.CurrentRevision(shiny);

    int64 shine = bench.Field(shiny, ShineId);
    REQUIRE(bench.Tick(shiny));
    const int64 step = bench.Field(shiny, ShineId) - shine;
    REQUIRE(step != 0);
    shine += step;
    for (uint32 round = 0; round < 32; ++round) {
        CHECK(bench.Reload(first).Error() == ErrorCode::Unsupported);
        CHECK(bench.ReasonHas("class Gem of removed module Extra has instances"));
        CHECK(scene.types.Stats().registeredTypes == types + 2);
        CHECK(scene.types.Stats().retiredTypes == 0);
        CHECK(bench.runtime.ClassCount() == 2);
        CHECK(bench.runtime.Host().BindingCount() == bindings);
        CHECK(bench.runtime.Host().ScriptClassCount() == scriptClasses);
        CHECK(bench.runtime.PendingReplacements() == 0);
        CHECK(bench.runtime.RetiredModules() == 0);
        CHECK(bench.runtime.RetiredClassRecords() == 0);
        CHECK(bench.runtime.RetiredValueRecords() == 0);
        CHECK(bench.CurrentRevision(shiny) == revision);
        REQUIRE(bench.Tick(shiny));
        shine += step;
        CHECK(bench.Field(shiny, ShineId) == shine);
        bench.runtime.NotifyFrameEnd();
    }

    REQUIRE(Destroy(bench, shiny));
    auto removed = bench.Reload(first);
    REQUIRE(Applied(removed, bench));
    CHECK(removed.Value().removedModules == 1);
    CHECK(removed.Value().removedClasses == 1);
    CHECK(scene.types.Stats().registeredTypes == types);
    CHECK(bench.runtime.ClassCount() == 1);
    CHECK(bench.runtime.RetiredModules() == 0);
}

// 추가 되돌리기(32.26절 b6-D2): 함께 한 변경이 거부되면 더한 모듈의 등록·VM 모듈·host 묶음을
// 되돌린다(같은 추가를 다시 할 수 있다). 같은 reload에서 등록이 바뀌는 모듈을 쓰는 추가는 거부다.
TEST(ScriptReload_AddRollsBack) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Program first(allocator, scene, LibV1, MainV1);
    Program rebased(allocator, scene, LibV1, MainRebase, RebaseManifest);
    Program gem(allocator, scene, LibV1, ExtraV1, GemManifest, "Extra.spark");
    REQUIRE(first.built && rebased.built && gem.built);
    Bench bench(allocator, scene);
    REQUIRE(bench.Start(first));
    const ObjectHandle counter = bench.Spawn();
    REQUIRE(!counter.IsNull());
    const usize types = scene.types.Stats().registeredTypes;
    const usize bindings = bench.runtime.Host().BindingCount();
    const usize scriptClasses = bench.runtime.Host().ScriptClassCount();

    const sparks::BytecodeModule* const refused[] = {rebased.modules[0], rebased.modules[1],
                                                     gem.modules[1]};
    CHECK(ReloadList(bench, refused).Error() == ErrorCode::Unsupported);
    CHECK(bench.ReasonHas("Sparks class 'Counter' changes its base class"));
    CHECK(scene.types.Stats().registeredTypes == types);
    CHECK(!scene.types.Acquire(GemType));
    CHECK(bench.ValueRevision(GlintType, TypeKind::Struct) == 0);
    CHECK(bench.runtime.ClassCount() == 1);
    CHECK(bench.runtime.Host().BindingCount() == bindings);
    CHECK(bench.runtime.Host().ScriptClassCount() == scriptClasses);
    CHECK(bench.runtime.RetiredModules() == 0);
    REQUIRE(bench.Tick(counter));
    CHECK(bench.Score(counter) == 1);

    const sparks::BytecodeModule* const program[] = {first.modules[0], first.modules[1],
                                                     gem.modules[1]};
    REQUIRE(Applied(ReloadList(bench, program), bench));
    const ObjectHandle shiny = bench.Spawn(GemType);
    REQUIRE(!shiny.IsNull());
    REQUIRE(bench.Tick(shiny));
    CHECK(bench.Field(shiny, ShineId) == 7);

    // Lib의 선언 enum이 바뀌는 reload에서 Lib을 쓰는 모듈은 더하지 않는다.
    Scene toneScene(allocator);
    REQUIRE(toneScene.Prepare());
    Program tone(allocator, toneScene, LibToneV1, MainV1, ToneManifest);
    Program toneGem(allocator, toneScene, LibToneV2, ExtraV1, ToneGemManifest, "Extra.spark");
    REQUIRE(tone.built && toneGem.built);
    Bench toned(allocator, toneScene);
    REQUIRE(toned.Start(tone));
    const usize toneTypes = toneScene.types.Stats().registeredTypes;
    const sparks::BytecodeModule* const toneProgram[] = {toneGem.modules[0], tone.modules[1],
                                                         toneGem.modules[1]};
    CHECK(ReloadList(toned, toneProgram).Error() == ErrorCode::Unsupported);
    CHECK(toned.ReasonHas("is added in the same reload that changes the registration of module"));
    CHECK(toneScene.types.Stats().registeredTypes == toneTypes);
    CHECK(toned.ValueRevision(ToneType, TypeKind::Enum) == 1);
    CHECK(!toneScene.types.Acquire(GemType));
}

// 공유 모듈 목록 변경(32.26절 b6-D5): 새 경로는 공유 객체의 모든 runtime에 더하고(첫 runtime이
// 등록하고 다음은 합류한다), 프로그램에 없는 경로는 가진 runtime마다 지운다(instance가 있으면
// 거부, lead가 등록을 푼다).
TEST(ScriptReload_SharedModuleList) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Program first(allocator, scene, LibV1, MainV1);
    Program gem(allocator, scene, LibV1, ExtraV1, GemManifest, "Extra.spark");
    REQUIRE(first.built && gem.built);
    ScriptTypeShare share(allocator, scene.types);
    Bench owner(allocator, scene, &share);
    Bench joined(allocator, scene, &share, 2);
    REQUIRE(owner.Start(first));
    REQUIRE(joined.Start(first));
    const usize types = scene.types.Stats().registeredTypes;

    const sparks::BytecodeModule* const program[] = {first.modules[0], first.modules[1],
                                                     gem.modules[1]};
    owner.reason.Clear();
    auto added = share.ReloadModules(program, sparks::VmReloadExecutions::Cancel, owner.reason);
    REQUIRE(Applied(added, owner));
    CHECK(added.Value().addedModules == 2);
    CHECK(added.Value().addedClasses == 2);
    CHECK(scene.types.Stats().registeredTypes == types + 2);
    CHECK(owner.runtime.ClassCount() == 2);
    CHECK(joined.runtime.ClassCount() == 2);
    const ObjectHandle a = owner.Spawn(GemType);
    const ObjectHandle b = joined.Spawn(GemType);
    REQUIRE(!a.IsNull() && !b.IsNull());
    REQUIRE(owner.Tick(a));
    REQUIRE(joined.Tick(b));
    CHECK(owner.Field(a, ShineId) == 7);
    CHECK(joined.Field(b, ShineId) == 7);

    CHECK(ShareReload(share, owner, first).Error() == ErrorCode::Unsupported);
    CHECK(owner.ReasonHas("of removed module Extra has instances"));
    CHECK(scene.types.Stats().registeredTypes == types + 2);
    CHECK(owner.runtime.ClassCount() == 2);
    CHECK(joined.runtime.ClassCount() == 2);

    REQUIRE(Destroy(owner, a));
    REQUIRE(Destroy(joined, b));
    auto removed = ShareReload(share, owner, first);
    REQUIRE(Applied(removed, owner));
    CHECK(removed.Value().removedModules == 2);
    CHECK(removed.Value().removedClasses == 2);
    CHECK(scene.types.Stats().registeredTypes == types);
    CHECK(scene.types.Stats().retiredTypes == 0);
    CHECK(!scene.types.Acquire(GemType));
    CHECK(owner.ValueRevision(GlintType, TypeKind::Struct) == 0);
    CHECK(owner.runtime.ClassCount() == 1);
    CHECK(joined.runtime.ClassCount() == 1);
    CHECK(owner.runtime.RetiredModules() == 0);
    CHECK(joined.runtime.RetiredModules() == 0);
    CHECK(owner.runtime.RetiredClassRecords() == 0);
    CHECK(joined.runtime.RetiredClassRecords() == 0);
    CHECK(owner.runtime.RetiredValueRecords() == 0);
    CHECK(joined.runtime.RetiredValueRecords() == 0);

    // 지운 경로를 다시 더하면 다시 등록하고 합류한다.
    owner.reason.Clear();
    REQUIRE(Applied(share.ReloadModules(program, sparks::VmReloadExecutions::Cancel, owner.reason),
                    owner));
    const ObjectHandle c = joined.Spawn(GemType);
    REQUIRE(!c.IsNull());
    REQUIRE(joined.Tick(c));
    CHECK(joined.Field(c, ShineId) == 7);
}

// 모듈 목록 변경의 할당 실패 전수(32.26절): 추가·제거 reload의 n번째 할당이 실패하면
// OutOfMemory와 이전 목록 그대로(더한 등록·VM 모듈이 없다), 상한 안에서 성공한다.
TEST(ScriptReload_ModuleListAllocationFailures) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Program first(allocator, scene, LibV1, MainV1);
    Program gem(allocator, scene, LibV2, ExtraV1, GemManifest, "Extra.spark");
    REQUIRE(first.built && gem.built);
    const sparks::BytecodeModule* const program[] = {gem.modules[0], first.modules[1],
                                                     gem.modules[1]};
    for (uint32 removing = 0; removing < 2; ++removing) {
        bool applied = false;
        uint64 failures = 0;
        for (uint64 attempt = 1; !applied && attempt < MaxReloadAllocations; ++attempt) {
            Bench bench(allocator, scene, nullptr, 1, &failing);
            REQUIRE(bench.Start(first));
            const ObjectHandle counter = bench.Spawn();
            REQUIRE(!counter.IsNull());
            if (removing != 0) {
                REQUIRE(Applied(ReloadList(bench, program), bench));
            }

            const usize types = scene.types.Stats().registeredTypes;
            failing.FailOnAttempt(attempt);
            auto report = removing != 0 ? bench.Reload(first) : ReloadList(bench, program);
            failing.DisableFailure();
            REQUIRE(bench.Tick(counter));
            if (report) {
                applied = true;
                CHECK(bench.runtime.ClassCount() == (removing != 0 ? 1u : 2u));
                CHECK(static_cast<bool>(scene.types.Acquire(GemType)) == (removing == 0));
                CHECK(bench.Score(counter) == (removing != 0 ? 1 : 10));
                continue;
            }

            ++failures;
            CHECK(report.Error() == ErrorCode::OutOfMemory ||
                  FailWith(ErrorCodeName(report.Error()), bench.reason.View()));
            CHECK(scene.types.Stats().registeredTypes == types);
            CHECK(bench.runtime.ClassCount() == (removing != 0 ? 2u : 1u));
            CHECK(static_cast<bool>(scene.types.Acquire(GemType)) == (removing != 0));
            CHECK(bench.Score(counter) == (removing != 0 ? 10 : 1));
            CHECK(bench.runtime.RetiredModules() == 0);
        }

        CHECK(applied);
        CHECK(failures > 0);
    }
}

} // namespace script_reload_tests_file
