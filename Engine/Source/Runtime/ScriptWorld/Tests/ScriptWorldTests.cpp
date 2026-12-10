#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/FieldNotifications.h>
#include <Object/ModuleRegistration.h>
#include <Object/PropertyPath.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/ScriptableComponent.generated.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>
#include <stdio.h>
#include <string.h>

// ScriptWorld 시험이다(Docs/Design/ScriptRuntime/11-EI3-Plan.ko.md 14절 EI3b1c): World 서비스가
// 바깥 창의 session을 묶고 스크립트 자리 넷을 채우면, Sparks Actor·Sparks component
// (ScriptableComponent 파생)의 hook이 World Spawn·Tick·파괴에서 돌고, 정지한 Start가 재개 단계 뒤
// CompleteExternalStart로 Tick 보류를 푼다. pause 미룸·단일 스텝, 정지 중 재활성화(관찰자
// 재진입), Start 보류 중 Shutdown, Sparks subobject 동시 파괴, 묶기·풀기 오류, 초기화 실패 뒤 다시
// 묶기, 편집 World 제외, 수명 진입 안 모듈 더하기 거부, VM 프레임 수를 본다.
using namespace rocks;
using namespace rocks::test::script_runtime;
namespace script_world_tests_file {

namespace {

constexpr usize SchemaBytes = 4096;
constexpr double Frame = 1.0 / 60.0;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true, "fields": [
  { "name": "Enabled", "id": @{Actor.enabled_}, "type": "bool", "access": "read" } ], "functions": [
  { "name": "SetEnabled", "id": @{Actor:SetEnabled}, "parameters": [ { "name": "enabled", "type": "bool" } ], "returns": "Result<void>", "deferred": true },
  { "name": "RequestDestroy", "id": @{Actor:RequestDestroy}, "deferred": true } ] },
{ "name": "Component", "id": @{Component}, "kind": "object", "functions": [
  { "name": "SetEnabled", "id": @{Component:SetEnabled}, "parameters": [ { "name": "enabled", "type": "bool" } ], "returns": "Result<void>", "deferred": true },
  { "name": "RequestDestroy", "id": @{Component:RequestDestroy}, "deferred": true } ] },
{ "name": "ScriptableComponent", "id": @{ScriptableComponent}, "kind": "object", "base": "Component", "scriptExtensible": true },
{ "name": "World", "id": @{ScriptWorldContext}, "kind": "object", "events": [
  { "name": "GameStarted", "id": @{ScriptWorldContext.gameStarted} } ] }
] })";

// Trace는 hook 순서의 십진 기록이다: Awake 1, Enable 2, Start 3(정지 뒤 4), Disable 5, Destroy 6.
// Mover의 Start hook 자리는 정지할 수 있는 Hold로 바꾼다(SL Start는 준비 대기만 기다린다 — 모사).
constexpr StringView Program = R"(open class Mover : Actor {
    var Trace: int = 0;
    var Ticks: int = 0;
    var WaitStart = false;
    var WaitFixed = false;
    var WaitDelay = false;
    var Buddy: Actor?;
    var Seen: int = 0;
    var LateSeen: int = 0;
    var Piece: Spinner?;
    var Report: Mover?;
    var LatePiece: int = 0;
    var Resumed: int = 0;
    var Notes: int = 0;

    on Awake() {
        Trace = Trace * 10 + 1;
    }

    on Enable() {
        Trace = Trace * 10 + 2;
    }

    on Start() {
        Trace = Trace * 10 + 3;
    }

    async fn Hold() {
        Trace = Trace * 10 + 3;
        if (WaitStart) {
            await NextTick();
            Trace = Trace * 10 + 4;
        }
        if (WaitFixed) {
            await NextFixedTick();
            Trace = Trace * 10 + 4;
        }
        if (WaitDelay) {
            await Delay(0.001, Clock.Game);
            Trace = Trace * 10 + 4;
            if (let r = Report) {
                r.CountResume();
            }
        }
    }

    on Tick() {
        Ticks = Ticks + 1;
        if (Buddy != null) {
            Seen = Seen + 1;
        }
    }

    on LateTick() {
        if (Buddy != null) {
            LateSeen = LateSeen + 1;
        }
        if (Piece != null) {
            LatePiece = LatePiece + 1;
        }
    }

    fn CountResume() {
        Resumed = Resumed + 1;
    }

    on Disable() {
        Trace = Trace * 10 + 5;
    }

    // 범위 밖 변환(uint8(-1))으로 fault를 낸다(정리 hook이 본 것을 fault 위치로 알린다 — 정리 hook은 다른
    // 객체를 바꿀 수 없고 정리 뒤 객체가 없다).
    fn TripPieceMissing(): int {
        return int(uint8(Ticks - Ticks - 1));
    }

    fn TripBuddySeen(): int {
        return int(uint8(Ticks - Ticks - 1));
    }

    fn TripEnd(): int {
        return int(uint8(Ticks - Ticks - 1));
    }

    // Report가 있으면 정리 hook이 본 것을 fault 위치로 알린다: 자기 Component Piece가 null이면
    // TripPieceMissing, 다른 Actor Buddy가 보이면 TripBuddySeen, 기대대로면 TripEnd.
    on Destroy() {
        Trace = Trace * 10 + 6;
        if (Report != null) {
            if (Piece == null) {
                Notes = TripPieceMissing();
            }
            if (Buddy != null) {
                Notes = TripBuddySeen();
            }
            Notes = TripEnd();
        }
    }
}

class Spinner : ScriptableComponent {
    var Trace: int = 0;
    var Ticks: int = 0;
    var Boss: Actor?;
    var Report: Mover?;
    var Notes: int = 0;

    on Awake() {
        Trace = Trace * 10 + 1;
    }

    on Enable() {
        Trace = Trace * 10 + 2;
    }

    on Start() {
        Trace = Trace * 10 + 3;
    }

    on Tick() {
        Ticks = Ticks + 1;
    }

    on Disable() {
        Trace = Trace * 10 + 5;
    }

    fn TripBossMissing(): int {
        return int(uint8(Ticks - Ticks - 1));
    }

    fn TripEnd(): int {
        return int(uint8(Ticks - Ticks - 1));
    }

    // Report가 있으면 소유 Actor Boss가 null일 때 TripBossMissing, 보이면 TripEnd로 fault를 낸다.
    on Destroy() {
        Trace = Trace * 10 + 6;
        if (Report != null) {
            if (Boss == null) {
                Notes = TripBossMissing();
            }
            Notes = TripEnd();
        }
    }
}

class Rig : Actor {
    let Part = Spinner();
}

// 스크립트 native RequestDestroy·SetEnabled(ScriptRuntime 12장 15절 b2-D3): 요청은 스크립트 단계 끝에
// 적용된다. Trace: Enable 2, Disable 5, Destroy 6.
class Bomber : Actor {
    var Trace: int = 0;
    var SelfBlast = false;
    var Strike = false;
    var Dim = false;
    var Quit = false;
    var Flicker = false;
    var DimPart = false;
    var BlastOnStart = false;
    var Target: Actor?;
    var Part: Spinner?;
    var SeenAfter: int = 0;
    var LateSeen: int = 0;
    var DimSeen: int = 0;
    var Expect: int = 0;
    var Notes: int = 0;

    on Enable() {
        Trace = Trace * 10 + 2;
    }

    on Disable() {
        Trace = Trace * 10 + 5;
    }

    on Start() {
        if (BlastOnStart) {
            RequestDestroy();
        }
    }

    on Tick() {
        if (SelfBlast) {
            RequestDestroy();
            RequestDestroy();
        }
        if (Strike) {
            Strike = false;
            if (let t = Target) {
                t.RequestDestroy();
                t.RequestDestroy();
            }
            if (let p = Part) {
                p.RequestDestroy();
            }
            if (Target != null && Part != null) {
                SeenAfter = SeenAfter + 1;
            }
        }
        if (Dim) {
            Dim = false;
            _ = SetEnabled(false);
            if (!Enabled && Trace == 2) {
                DimSeen = DimSeen + 1;
            }
        }
        if (Quit) {
            Quit = false;
            _ = SetEnabled(false);
            RequestDestroy();
            Expect = 256;
        }
        if (Flicker) {
            Flicker = false;
            _ = SetEnabled(false);
            _ = SetEnabled(true);
        }
        if (DimPart) {
            DimPart = false;
            if (let p = Part) {
                _ = p.SetEnabled(false);
                _ = p.SetEnabled(true);
                _ = p.SetEnabled(false);
                if (p.Trace == 123) {
                    DimSeen = DimSeen + 10;
                }
            }
        }
    }

    on LateTick() {
        if (Target != null) {
            LateSeen = LateSeen + 1;
        }
        if (Part != null) {
            LateSeen = LateSeen + 10;
        }
    }

    fn TripOrder(): int {
        return int(uint8(Trace - Trace - 1));
    }

    // 끔과 파괴를 같은 단계에 요청하면 끔(Disable)이 먼저 적용되고 정리의 Destroy가 뒤다. 아니면 fault.
    on Destroy() {
        Trace = Trace * 10 + 6;
        if (Expect != 0 && Trace != Expect) {
            Notes = TripOrder();
        }
    }
}

class Pacer : ScriptableComponent {
    @tick(Phase: PreRender)
    on Tick() {
    }
}

class PacedRig : Actor {
    let Part = Pacer();
    var Ticks: int = 0;

    @tick(Phase: PostPhysics, Interval: 0.05, Priority: 3)
    on Tick() {
        Ticks = Ticks + 1;
    }
}

// 격리 bridge(ScriptRuntime 12장 15절 b2-D5). Tick hook 자리는 정지할 수 있는 Pulse로 바꾼다: TickFault면
// 그 Tick이 fault(Tick 중지), LateFault면 다음 프레임 재개에서 fault(격리 창 — 세 번째에 격리). Bounce면
// Enable·Disable hook이 반대 SetEnabled를 내는 사슬이다. Trace: Enable 2, Disable 5, Destroy 6.
class Faulter : Actor {
    var Trace: int = 0;
    var Ticks: int = 0;
    var Bounces: int = 0;
    var TickFault = false;
    var LateFault = false;
    var Bounce = false;
    var BlastOnAwake = false;
    var Spin = false;
    var CheckOrder = false;
    var Notes: int = 0;

    on Awake() {
        if (BlastOnAwake) {
            RequestDestroy();
        }
    }

    on Enable() {
        if (Bounce) {
            Bounces = Bounces + 1;
            _ = SetEnabled(false);
        } else {
            Trace = Trace * 10 + 2;
        }
    }

    on Disable() {
        if (Bounce) {
            Bounces = Bounces + 1;
            _ = SetEnabled(true);
        } else {
            Trace = Trace * 10 + 5;
        }
    }

    on Tick() {
    }

    async fn Pulse() {
        Ticks = Ticks + 1;
        if (TickFault) {
            Notes = Trip();
        }
        if (LateFault) {
            await NextTick();
            Notes = Trip();
        }
    }

    fn Trip(): int {
        return int(uint8(Ticks - Ticks - 1));
    }

    fn TripDestroy(): int {
        return int(uint8(Ticks - Ticks - 1));
    }

    fn TripEnd(): int {
        return int(uint8(Ticks - Ticks - 1));
    }

    fn TripOrder(): int {
        return int(uint8(Ticks - Ticks - 1));
    }

    // 격리 instance의 Destroy hook이 도는지 fault 위치(TripDestroy)로 알린다. CheckOrder면 Enable →
    // Disable → Destroy 순서(Trace 256)를 TripEnd, 아니면 TripOrder로 알린다. Spin이면 Teardown 명령
    // 예산보다 훨씬 길게 돈다(예산이 끊는다).
    on Destroy() {
        Trace = Trace * 10 + 6;
        if (LateFault) {
            Notes = TripDestroy();
        }
        if (CheckOrder) {
            if (Trace == 256) {
                Notes = TripEnd();
            } else {
                Notes = TripOrder();
            }
        }
        if (Spin) {
            for (i in 0..<100000000) {
                Ticks = Ticks + i - i + 1;
            }
        }
    }
}

// World 이벤트 proxy(15-EI3f 19.1절 f1): BeginPlay 뒤 첫 스크립트 단계에 한 번 받는다.
class Greeter : Actor {
    var Started: int = 0;

    on World.GameStarted() {
        Started = Started + 1;
    }
}
)";

// Program의 클래스 수다(Mover·Spinner·Rig·Bomber·Pacer·PacedRig·Faulter·Greeter).
constexpr uint32 ProgramClassCount = 8;
constexpr TypeId MoverType{0, 0x701};
constexpr TypeId SpinnerType{0, 0x702};
constexpr TypeId RigType{0, 0x703};
constexpr Guid TraceId{0, 0x711};
constexpr Guid TicksId{0, 0x712};
constexpr Guid WaitStartId{0, 0x713};
constexpr Guid WaitFixedId{0, 0x714};
constexpr Guid WaitDelayId{0, 0x715};
constexpr Guid BuddyId{0, 0x716};
constexpr Guid SeenId{0, 0x717};
constexpr Guid LateSeenId{0, 0x718};
constexpr Guid PieceId{0, 0x719};
constexpr Guid ReportId{0, 0x71a};
constexpr Guid LatePieceId{0, 0x71d};
constexpr Guid ResumedId{0, 0x71e};
constexpr Guid SpinnerBossId{0, 0x723};
constexpr Guid SpinnerReportId{0, 0x724};
constexpr Guid SpinnerTraceId{0, 0x721};
constexpr Guid SpinnerTicksId{0, 0x722};
constexpr Guid PartId{0, 0x731};
constexpr TypeId PacedRigType{0, 0x705};
constexpr TypeId BomberType{0, 0x706};
constexpr Guid BomberTraceId{0, 0x751};
constexpr Guid BomberSelfBlastId{0, 0x752};
constexpr Guid BomberStrikeId{0, 0x753};
constexpr Guid BomberDimId{0, 0x754};
constexpr Guid BomberQuitId{0, 0x755};
constexpr Guid BomberFlickerId{0, 0x756};
constexpr Guid BomberTargetId{0, 0x757};
constexpr Guid BomberPartId{0, 0x758};
constexpr Guid BomberSeenAfterId{0, 0x759};
constexpr Guid BomberLateSeenId{0, 0x75a};
constexpr Guid BomberDimSeenId{0, 0x75b};
constexpr Guid BomberDimPartId{0, 0x75e};
constexpr Guid BomberBlastOnStartId{0, 0x75f};
constexpr TypeId FaulterType{0, 0x707};
constexpr Guid FaulterTraceId{0, 0x771};
constexpr Guid FaulterTicksId{0, 0x772};
constexpr Guid FaulterBouncesId{0, 0x773};
constexpr Guid FaulterTickFaultId{0, 0x774};
constexpr Guid FaulterLateFaultId{0, 0x775};
constexpr Guid FaulterBounceId{0, 0x776};
constexpr Guid FaulterBlastOnAwakeId{0, 0x778};
constexpr Guid FaulterSpinId{0, 0x779};
constexpr Guid FaulterCheckOrderId{0, 0x77a};
constexpr Guid PacedTicksId{0, 0x741};
constexpr TypeId GreeterType{0, 0x708};
constexpr Guid GreeterStartedId{0, 0x781};
constexpr Guid PacedPartId{0, 0x742};

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Mover", "id": "00000000000000000000000000000701", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Spinner", "id": "00000000000000000000000000000702", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Rig", "id": "00000000000000000000000000000703", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Mover.Trace", "id": "00000000000000000000000000000711", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Mover.Ticks", "id": "00000000000000000000000000000712", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Mover.WaitStart", "id": "00000000000000000000000000000713", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Mover.WaitFixed", "id": "00000000000000000000000000000714", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Mover.WaitDelay", "id": "00000000000000000000000000000715", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Mover.Buddy", "id": "00000000000000000000000000000716", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Mover.Seen", "id": "00000000000000000000000000000717", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Mover.LateSeen", "id": "00000000000000000000000000000718", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Mover.Piece", "id": "00000000000000000000000000000719", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Mover.Report", "id": "0000000000000000000000000000071a", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Mover.LatePiece", "id": "0000000000000000000000000000071d", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Mover.Resumed", "id": "0000000000000000000000000000071e", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Mover.Notes", "id": "0000000000000000000000000000071b", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Spinner.Trace", "id": "00000000000000000000000000000721", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Spinner.Ticks", "id": "00000000000000000000000000000722", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Spinner.Boss", "id": "00000000000000000000000000000723", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Spinner.Report", "id": "00000000000000000000000000000724", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Spinner.Notes", "id": "00000000000000000000000000000725", "aliases": [], "retired": false },
{ "kind": "subobject", "name": "Game/Main.Rig.Part", "id": "00000000000000000000000000000731", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Pacer", "id": "00000000000000000000000000000704", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.PacedRig", "id": "00000000000000000000000000000705", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.PacedRig.Ticks", "id": "00000000000000000000000000000741", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Bomber", "id": "00000000000000000000000000000706", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Bomber.Trace", "id": "00000000000000000000000000000751", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Bomber.SelfBlast", "id": "00000000000000000000000000000752", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Bomber.Strike", "id": "00000000000000000000000000000753", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Bomber.Dim", "id": "00000000000000000000000000000754", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Bomber.Quit", "id": "00000000000000000000000000000755", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Bomber.Flicker", "id": "00000000000000000000000000000756", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Bomber.Target", "id": "00000000000000000000000000000757", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Bomber.Part", "id": "00000000000000000000000000000758", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Bomber.SeenAfter", "id": "00000000000000000000000000000759", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Bomber.LateSeen", "id": "0000000000000000000000000000075a", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Bomber.DimSeen", "id": "0000000000000000000000000000075b", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Bomber.Expect", "id": "0000000000000000000000000000075c", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Bomber.Notes", "id": "0000000000000000000000000000075d", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Bomber.DimPart", "id": "0000000000000000000000000000075e", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Bomber.BlastOnStart", "id": "0000000000000000000000000000075f", "aliases": [], "retired": false },
{ "kind": "subobject", "name": "Game/Main.PacedRig.Part", "id": "00000000000000000000000000000742", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Faulter", "id": "00000000000000000000000000000707", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Faulter.Trace", "id": "00000000000000000000000000000771", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Faulter.Ticks", "id": "00000000000000000000000000000772", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Faulter.Bounces", "id": "00000000000000000000000000000773", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Faulter.TickFault", "id": "00000000000000000000000000000774", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Faulter.LateFault", "id": "00000000000000000000000000000775", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Faulter.Bounce", "id": "00000000000000000000000000000776", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Faulter.Notes", "id": "00000000000000000000000000000777", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Faulter.BlastOnAwake", "id": "00000000000000000000000000000778", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Faulter.Spin", "id": "00000000000000000000000000000779", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Faulter.CheckOrder", "id": "0000000000000000000000000000077a", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Greeter", "id": "00000000000000000000000000000708", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Greeter.Started", "id": "00000000000000000000000000000781", "aliases": [], "retired": false }
] })json";

// Warning 이상 기록을 모은다(조용한 실패·불필요한 경고가 없는지). 크기가 커서 정적 객체 하나를
// 시험마다 비워 쓴다.
class WarningCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 32;
    static constexpr usize TextBytes = 256;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level < LogLevel::Warning || count == MaxRecords) {
            return Result<void>::Success();
        }

        char (&out)[TextBytes] = messages[count++];
        const usize bytes =
            event.message.ByteCount() < TextBytes - 1 ? event.message.ByteCount() : TextBytes - 1;
        memcpy(out, event.message.Data(), bytes);
        out[bytes] = 0;
        return Result<void>::Success();
    }

    bool Contains(StringView fragment) const noexcept {
        for (uint32 index = 0; index < count; ++index) {
            if (StringView(messages[index]).Find(fragment, StringComparison::CaseSensitive) !=
                StringView::NotFound) {
                return true;
            }
        }

        return false;
    }

    char messages[MaxRecords][TextBytes]{};
    uint32 count = 0;
};

WarningCapture CapturedWarnings;

// Manual 모드 LogSystem을 시작하고 CapturedWarnings를 붙인다(앞 시험이 버린 기록의 알림은 버리는
// 설치 하나로 먼저 소비한다).
struct StartedLogs {
    StartedLogs() noexcept : logs(allocator, MakeConfig()) {
        {
            LogSystem reset(allocator, LogSystemConfig::ForTool());
            (void)reset.Start();
            LogInstallScope drained(reset);
        }

        CapturedWarnings.count = 0;
        if (!logs.Start() || !logs.AddSink(CapturedWarnings)) {
            platform::Fatal("Manual log system did not start");
        }
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    SystemAllocator allocator;
    LogSystem logs;
};

// 시험 동안 StartedLogs를 설치한다. Pump 뒤에 본다.
struct Logs : StartedLogs {
    Logs() noexcept : installed(logs) {
    }

    uint32 Warnings() noexcept {
        (void)logs.Pump();
        return CapturedWarnings.count;
    }

    bool Contains(StringView fragment) noexcept {
        (void)logs.Pump();
        return CapturedWarnings.Contains(fragment);
    }

    LogInstallScope installed;
};

// 바깥 계층 창: ScriptSession 키에 context(session)를 돌려준다.
void* FindSession(const void* context, SubsystemKey key) noexcept {
    return key == SubsystemKeyOf<ScriptSession>() ? const_cast<void*>(context) : nullptr;
}

// 초기화가 늘 실패하는 Subsystem이다(World 초기화 되돌리기).
class FailingSubsystem final : public WorldSubsystem {
public:
    FailingSubsystem() noexcept = default;

    Result<void> Initialize(World&) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }
};

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

// 타입·컴파일·session과 World 한 벌이다. 소멸은 소유 순서(계약)를 따른다: Shutdown → EndWorld →
// World 소멸 → session → 타입.
struct Fixture {
    Fixture() noexcept
        : types(allocator), modules(types, allocator), schema(allocator), compiled(allocator),
          session(allocator), reason(allocator) {
        prepared = Prepare();
    }

    ~Fixture() {
        Retire(world);
        Retire(other);
        CHECK(modules.Unregister().IsOk());
    }

    bool Prepare() noexcept {
        if (!RegisterWorldTypes(modules) || !RegisterScriptWorldTypes(modules)) {
            return FailWith("register", "World types");
        }

        if (!ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        module = compiled.Build(schema.View(), Program, "Main.spark", Manifest);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        if (!ReplaceHook("Mover", sparks::BytecodeHookKind::Start, "Mover.Hold")) {
            return FailWith("hook", "Mover Start");
        }

        if (!ReplaceHook("Faulter", sparks::BytecodeHookKind::Tick, "Faulter.Pulse")) {
            return FailWith("hook", "Faulter Tick");
        }

        return true;
    }

    // klass의 kind hook 함수를 function(정지할 수 있는 async 함수)으로 바꾼다.
    bool ReplaceHook(const char* klass, sparks::BytecodeHookKind kind,
                     const char* function) noexcept {
        auto& hooks = const_cast<sparks::BytecodeModule*>(module)->hooks;
        const sparks::BytecodeClass& entry = module->classes[ClassNamed(*module, klass)];
        for (uint32 hook = entry.firstHook; hook < entry.firstHook + entry.hookCount; ++hook) {
            if (hooks[hook].kind == kind) {
                hooks[hook].function = FunctionNamed(*module, function);
                return true;
            }
        }

        return false;
    }

    // World 하나를 만든다(창은 이 fixture의 session을 돌려준다 — withSession 거짓이면 창 없음).
    UniquePtr<World> Make(uint64 context, Span<const WorldSubsystemType> subsystems = ScriptOnly,
                          WorldKind kind = WorldKind::Game, bool withSession = true) noexcept {
        WorldDesc desc;
        desc.name = "Script";
        desc.context = {0x53435257ull, context};
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = subsystems;
        desc.kind = kind;
        if (withSession) {
            desc.outerSubsystems = {&FindSession, &session};
        }

        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        return created ? Move(created.Value()) : UniquePtr<World>();
    }

    // 모듈을 더하고 World를 만들어 시작한다.
    bool Start() noexcept {
        if (!session.AddModule(*module, reason)) {
            return FailWith("module", reason.View());
        }

        world = Make(1);
        return world && world->Initialize() && world->BeginPlay();
    }

    // 소유 순서대로 World를 끝낸다(Shutdown → EndWorld → 소멸).
    void Retire(UniquePtr<World>& target) noexcept {
        if (!target) {
            return;
        }

        CHECK(target->Shutdown().IsOk());
        if (session.BoundWorld() == target.Get()) {
            CHECK(session.EndWorld(*target).IsOk());
        }

        target.Reset();
    }

    bool Tick() noexcept {
        return world->Tick(Frame).IsOk();
    }

    Result<int64> ReadInt(ObjectHandle object, Guid id) noexcept {
        FieldValue value(allocator);
        const PathStep step{id};
        if (auto read = PathRead(world->Objects(), world->Access(), object,
                                 PropertyPath{Span<const PathStep>(&step, 1)}, value);
            !read) {
            return Result<int64>::Failure(read.Error());
        }

        return Result<int64>::Success(value.signedInteger);
    }

    bool IntIs(ObjectHandle object, Guid id, int64 expected) noexcept {
        auto read = ReadInt(object, id);
        if (!read) {
            return FailWith("read", ErrorCodeName(read.Error()));
        }

        if (read.Value() != expected) {
            char text[64];
            snprintf(text, sizeof(text), "actual %lld", static_cast<long long>(read.Value()));
            return FailWith("value", StringView(text));
        }

        return true;
    }

    Result<void> WriteBool(ObjectHandle object, Guid id, bool flag) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::Bool;
        value.boolean = flag;
        const PathStep step{id};
        return PathWrite(world->Objects(), world->Access(), object,
                         PropertyPath{Span<const PathStep>(&step, 1)}, value);
    }

    Result<void> WriteReference(ObjectHandle object, Guid id, ObjectHandle target) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::WeakObjectReference;
        value.reference = target;
        const PathStep step{id};
        return PathWrite(world->Objects(), world->Access(), object,
                         PropertyPath{Span<const PathStep>(&step, 1)}, value);
    }

    // Start가 정지하는 Mover를 만든다(flag를 FinishSpawning 전에 켠다).
    Result<ObjectHandle> SpawnWaiting(Guid flag) noexcept {
        auto actor = world->SpawnActorDeferred(MoverType);
        if (!actor) {
            return actor;
        }

        if (auto written = WriteBool(actor.Value(), flag, true); !written) {
            return Result<ObjectHandle>::Failure(written.Error());
        }

        if (auto finished = world->FinishSpawning(actor.Value()); !finished) {
            return Result<ObjectHandle>::Failure(finished.Error());
        }

        return actor;
    }

    uint64 VmFrame() noexcept {
        return session.Runtime() != nullptr ? session.Runtime()->Session().Frame() : 0;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    StringBuilder<SchemaBytes> schema;
    Compiled compiled;
    const sparks::BytecodeModule* module = nullptr;
    ScriptSession session;
    StringBuilder<256> reason;
    UniquePtr<World> world;
    UniquePtr<World> other;
    bool prepared = false;
};

} // namespace

// Sparks Actor와 Sparks component의 hook이 World Spawn·Tick·파괴에서 돈다. 묶기 전에 넣은 모듈은
// 묶을 때 등록된다.
TEST(ScriptWorld_HookOrder) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.session.AddModule(*fixture.module, fixture.reason));
    CHECK(fixture.session.ModuleCount() == 1);
    CHECK(fixture.session.Runtime() == nullptr);
    fixture.world = fixture.Make(1);
    REQUIRE(fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(fixture.session.Runtime() != nullptr);
    CHECK(fixture.session.BoundWorld() == &world);
    CHECK(fixture.session.Runtime()->ClassCount() == ProgramClassCount);
    REQUIRE(world.BeginPlay());
    auto actor = world.SpawnActor(MoverType);
    REQUIRE(actor);
    auto part = world.AddComponent(actor.Value(), SpinnerType);
    REQUIRE(part);
    CHECK(fixture.IntIs(actor.Value(), TraceId, 12));
    CHECK(fixture.IntIs(part.Value(), SpinnerTraceId, 12));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(actor.Value(), TraceId, 123));
    CHECK(fixture.IntIs(part.Value(), SpinnerTraceId, 123));
    CHECK(fixture.IntIs(actor.Value(), TicksId, 1));
    CHECK(fixture.IntIs(part.Value(), SpinnerTicksId, 1));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(actor.Value(), TicksId, 2));
    CHECK(fixture.IntIs(part.Value(), SpinnerTicksId, 2));
    REQUIRE(world.DestroyActor(actor.Value()));
    REQUIRE(fixture.Tick());
    // 파괴 뒤 instance가 떨어져 경로 읽기는 Destroyed다(hook이 돈 것은 경고 없음으로 본다).
    CHECK(!fixture.ReadInt(actor.Value(), TraceId).IsOk());
    CHECK(logs.Warnings() == 0);
}

// World 문맥과 World 이벤트 proxy(15-EI3f 19.1절 f1): BeginPlay 전에 spawn한 Sparks Actor의
// `on World.GameStarted()`는 첫 Tick(ScriptInput 단계)에 한 번 오고 다시 오지 않는다. 문맥 객체는
// World마다 하나이고 runtime 문맥이 그것이다. 정리(Deinitialize) 뒤 runtime 문맥은 비어 있다.
TEST(ScriptWorld_GameStartedReachesActors) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.session.AddModule(*fixture.module, fixture.reason));
    fixture.world = fixture.Make(1);
    REQUIRE(fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto* service = world.GetSubsystem<ScriptWorldSubsystem>();
    REQUIRE(service != nullptr);
    const ObjectHandle context = service->Context();
    CHECK(!context.IsNull());
    CHECK(fixture.session.Runtime()->Host().Context(ScriptContextKind::World) == context);
    auto greeter = world.SpawnActor(GreeterType);
    REQUIRE(greeter);
    REQUIRE(world.BeginPlay());
    CHECK(fixture.IntIs(greeter.Value(), GreeterStartedId, 0));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(greeter.Value(), GreeterStartedId, 1));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(greeter.Value(), GreeterStartedId, 1));

    // BeginPlay 뒤에 spawn한 Actor는 이미 지난 발행을 받지 않는다.
    auto late = world.SpawnActor(GreeterType);
    REQUIRE(late);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(late.Value(), GreeterStartedId, 0));
    // Shutdown이 subsystem을 소멸하므로 정리 결과는 runtime 문맥으로만 본다.
    REQUIRE(world.Shutdown());
    CHECK(fixture.session.Runtime()->Host().Context(ScriptContextKind::World).IsNull());
    REQUIRE(fixture.session.EndWorld(world));
    fixture.world.Reset();
    CHECK(logs.Warnings() == 0);
}

// 정지하는 Start: Tick 보류 → ScriptResume 재개·Settle → 관찰자 → CompleteExternalStart → Tick.
TEST(ScriptWorld_PendingStartHoldsTick) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    auto actor = fixture.SpawnWaiting(WaitStartId);
    REQUIRE(actor);
    CHECK(fixture.IntIs(actor.Value(), TraceId, 12));
    // Start의 NextTick은 같은 프레임 재개 단계에서 풀리지 않는다(다음 프레임 — SL 6.1절).
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(actor.Value(), TraceId, 123));
    CHECK(fixture.IntIs(actor.Value(), TicksId, 0));
    // 다음 프레임 재개 단계(PostPhysics 시작)에서 끝나 보류가 풀린다 — 그 프레임 PrePhysics Tick은
    // 지났으므로 Tick은 그다음 프레임부터다.
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(actor.Value(), TraceId, 1234));
    CHECK(fixture.IntIs(actor.Value(), TicksId, 0));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(actor.Value(), TicksId, 1));
    CHECK(logs.Warnings() == 0);
}

// 고정 step 대기의 Start는 같은 프레임 ScriptFixedResume의 FixedStep·Settle로 끝난다(Start 뒤 첫
// 고정 tick이 "다음 고정 tick"이다). 그 프레임 PrePhysics Tick은 이미 지나 Tick은 다음
// 프레임부터다.
TEST(ScriptWorld_FixedStartResumesInFixedStage) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    auto actor = fixture.SpawnWaiting(WaitFixedId);
    REQUIRE(actor);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(actor.Value(), TraceId, 1234));
    CHECK(fixture.IntIs(actor.Value(), TicksId, 0));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(actor.Value(), TicksId, 1));
    CHECK(logs.Warnings() == 0);
}

// 재개 단계 앞에서 등록한 짧은 양수 Delay도 같은 프레임에 풀리지 않는다(등록 프레임 뒤 첫 재개
// 단계 — SL 6.1절, 프레임 dt가 기한보다 길어도).
TEST(ScriptWorld_ShortDelayWaitsOneFrame) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    auto actor = fixture.SpawnWaiting(WaitDelayId);
    REQUIRE(actor);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(actor.Value(), TraceId, 123));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(actor.Value(), TraceId, 1234));
    CHECK(logs.Warnings() == 0);
}

// pause 중에는 프레임이 올라도 NextTick이 풀리지 않고 해제 다음 프레임에 풀린다. 미룬 Start
// (ScriptInput)의 NextFixedTick은 그 프레임 첫 고정 step에서 풀린다.
TEST(ScriptWorld_PausedWaitsAndDeferredFixedStart) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    auto actor = fixture.SpawnWaiting(WaitStartId);
    REQUIRE(actor);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(actor.Value(), TraceId, 123));
    world.SetPaused(true);
    const uint64 frame = fixture.VmFrame();
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Tick());
    CHECK(fixture.VmFrame() == frame + 2);
    CHECK(fixture.IntIs(actor.Value(), TraceId, 123));
    auto fixed = fixture.SpawnWaiting(WaitFixedId);
    REQUIRE(fixed);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(fixed.Value(), TraceId, 12));
    world.SetPaused(false);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(actor.Value(), TraceId, 1234));
    CHECK(fixture.IntIs(fixed.Value(), TraceId, 1234));
    CHECK(logs.Warnings() == 0);
}

// pause 중 Spawn한 Start는 미뤄지고 pause를 풀면 다음 프레임 ScriptInput에서 돈다. pause 중 단일
// 스텝 프레임은 그 프레임에 돈다.
TEST(ScriptWorld_PausedStartDeferred) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    world.SetPaused(true);
    auto actor = world.SpawnActor(MoverType);
    REQUIRE(actor);
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(actor.Value(), TraceId, 12));
    world.SetPaused(false);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(actor.Value(), TraceId, 123));
    CHECK(fixture.IntIs(actor.Value(), TicksId, 1));

    world.SetPaused(true);
    auto stepped = world.SpawnActor(MoverType);
    REQUIRE(stepped);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(stepped.Value(), TraceId, 12));
    REQUIRE(world.Clock().RequestSingleStep());
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(stepped.Value(), TraceId, 123));
    CHECK(logs.Warnings() == 0);
}

// 정지 중 비활성화 → 재활성화(Start가 바로 끝남): Enable 진입 끝 관찰자가 World EnableActor 안에서
// CompleteExternalStart를 부르고 Tick이 돈다.
TEST(ScriptWorld_ReenableCompletesStartInsideEnable) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    auto actor = fixture.SpawnWaiting(WaitStartId);
    REQUIRE(actor);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(actor.Value(), TraceId, 123));
    REQUIRE(world.With<Actor>(actor.Value(),
                              [](Actor& value) noexcept { return value.SetEnabled(false); }));
    CHECK(fixture.IntIs(actor.Value(), TraceId, 1235));
    REQUIRE(fixture.WriteBool(actor.Value(), WaitStartId, false));
    REQUIRE(world.With<Actor>(actor.Value(),
                              [](Actor& value) noexcept { return value.SetEnabled(true); }));
    CHECK(fixture.IntIs(actor.Value(), TraceId, 123523));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(actor.Value(), TicksId, 1));
    CHECK(logs.Warnings() == 0);
}

// Start 보류 중 Shutdown은 오류·경고 없이 끝나고 EndWorld가 성공한다.
TEST(ScriptWorld_ShutdownWhileStartHeld) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    auto actor = fixture.SpawnWaiting(WaitStartId);
    REQUIRE(actor);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(actor.Value(), TraceId, 123));
    REQUIRE(fixture.world->Shutdown());
    REQUIRE(fixture.session.EndWorld(*fixture.world));
    CHECK(fixture.session.Runtime() == nullptr);
    CHECK(fixture.session.BoundWorld() == nullptr);
    fixture.world.Reset();
    CHECK(logs.Warnings() == 0);
}

// Sparks Actor와 그 Sparks component subobject를 함께 파괴해도 Component 필드 비우기가 경고하지
// 않는다(b1b 넘김 항목 — instance를 뗀 뒤의 Destroyed).
TEST(ScriptWorld_SparksSubobjectDestroyedWithOwner) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    auto rig = world.SpawnActor(RigType);
    REQUIRE(rig);
    FieldValue part(fixture.allocator);
    const PathStep step{PartId};
    REQUIRE(PathRead(world.Objects(), world.Access(), rig.Value(),
                     PropertyPath{Span<const PathStep>(&step, 1)}, part));
    const ObjectHandle spinner = part.reference;
    REQUIRE(!spinner.IsNull());
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(spinner, SpinnerTraceId, 123));
    CHECK(fixture.IntIs(spinner, SpinnerTicksId, 1));
    REQUIRE(world.DestroyActor(rig.Value()));
    REQUIRE(fixture.Tick());
    CHECK(!logs.Contains("Could not clear the actor fields"));
    CHECK(logs.Warnings() == 0);
}

// 묶기·풀기 오류: session 없는 World NotFound, 묶인 session 다시 묶기 InvalidArgument, Shutdown 전
// EndWorld WrongContext, 다른 World EndWorld InvalidArgument.
TEST(ScriptWorld_BindErrors) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    {
        UniquePtr<World> lonely = fixture.Make(3, ScriptOnly, WorldKind::Game, false);
        REQUIRE(lonely);
        CHECK(lonely->Initialize().Error() == ErrorCode::NotFound);
        CHECK(fixture.session.Runtime() == nullptr);
    }

    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    fixture.other = fixture.Make(2);
    REQUIRE(fixture.other);
    CHECK(fixture.other->Initialize().Error() == ErrorCode::InvalidArgument);
    CHECK(fixture.session.BoundWorld() == &world);
    CHECK(fixture.session.EndWorld(world).Error() == ErrorCode::WrongContext);
    CHECK(fixture.session.EndWorld(*fixture.other).Error() == ErrorCode::InvalidArgument);
    CHECK(fixture.session.Runtime() != nullptr);
    CHECK(logs.Contains("give no script session"));
    CHECK(logs.Contains("already bound"));
    CHECK(logs.Contains("before World"));
}

// 뒤 Subsystem 실패로 World 초기화가 실패해도 묶음이 남고, Shutdown → EndWorld 뒤 새 World에
// 다시 묶인다.
TEST(ScriptWorld_InitializeFailureRebinds) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.session.AddModule(*fixture.module, fixture.reason));
    static const SubsystemKey needsScript[] = {SubsystemKeyOf<ScriptWorldSubsystem>()};
    const WorldSubsystemType failing[] = {
        ScriptWorldSubsystem::Type(),
        MakeSubsystemType<WorldSubsystem, FailingSubsystem>("Failing", needsScript)};
    UniquePtr<World> broken = fixture.Make(2, failing);
    REQUIRE(broken);
    CHECK(broken->Initialize().Error() == ErrorCode::Unsupported);
    CHECK(fixture.session.BoundWorld() == broken.Get());
    REQUIRE(broken->Shutdown());
    REQUIRE(fixture.session.EndWorld(*broken));
    broken.Reset();
    fixture.world = fixture.Make(1);
    REQUIRE(fixture.world);
    REQUIRE(fixture.world->Initialize());
    CHECK(fixture.session.BoundWorld() == fixture.world.Get());
    CHECK(fixture.session.Runtime()->ClassCount() == ProgramClassCount);
}

// 편집 World에는 서비스가 없다(session을 묶지 않는다).
TEST(ScriptWorld_EditorWorldHasNoService) {
    Fixture fixture;
    REQUIRE(fixture.prepared);
    fixture.world = fixture.Make(1, ScriptOnly, WorldKind::Editor);
    REQUIRE(fixture.world);
    REQUIRE(fixture.world->Initialize());
    CHECK(fixture.world->GetSubsystem<ScriptWorldSubsystem>() == nullptr);
    CHECK(fixture.session.BoundWorld() == nullptr);
}

// 수명 진입 안(스크립트 필드 통지 handler — 진입 끝 통지)의 AddModule은 WrongContext다.
TEST(ScriptWorld_AddModuleInsideEntryRefused) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    auto actor = world.SpawnActor(MoverType);
    REQUIRE(actor);
    ErrorCode inner = ErrorCode::None;
    uint32 calls = 0;
    auto subscribed = world.Objects().TrySubscribe(
        world.Access(), actor.Value(), NotifyTarget{TicksId},
        FieldChangeDelegate::CreateLambda([&](ObjectHandle, Guid) noexcept {
            ++calls;
            StringBuilder<128> reason(fixture.allocator);
            auto added = fixture.session.AddModule(*fixture.module, reason);
            inner = added ? ErrorCode::None : added.Error();
        }));
    REQUIRE(subscribed);
    REQUIRE(fixture.Tick());
    CHECK(calls == 1);
    CHECK(inner == ErrorCode::WrongContext);
    CHECK(fixture.session.ModuleCount() == 1);
}

// VM 프레임은 World 프레임마다 하나씩 오른다(보통·pause·Initialized 프레임 — Advance가 프레임마다
// 정확히 한 번).
TEST(ScriptWorld_VmFramePerWorldFrame) {
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.session.AddModule(*fixture.module, fixture.reason));
    fixture.world = fixture.Make(1);
    REQUIRE(fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const uint64 start = fixture.VmFrame();
    REQUIRE(fixture.Tick());
    CHECK(fixture.VmFrame() == start + 1);
    REQUIRE(world.BeginPlay());
    REQUIRE(fixture.Tick());
    CHECK(fixture.VmFrame() == start + 2);
    world.SetPaused(true);
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Tick());
    CHECK(fixture.VmFrame() == start + 4);
}

// `@tick`(EI3b1d): Sparks Actor는 그 단계·간격·순서로 돌고, Sparks 소유 component(선언 subobject)도
// 자기 클래스 기본값의 단계를 받는다.
TEST(ScriptWorld_TickAttributeDefaults) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    auto rig = world.SpawnActor(PacedRigType);
    REQUIRE(rig);
    FieldValue part(fixture.allocator);
    const PathStep step{PacedPartId};
    REQUIRE(PathRead(world.Objects(), world.Access(), rig.Value(),
                     PropertyPath{Span<const PathStep>(&step, 1)}, part));
    REQUIRE(!part.reference.IsNull());
    REQUIRE(fixture.Tick()); // Tick 등록은 Start 뒤다
    auto rigPhase = world.GetTickEffectivePhase(TickPoint{rig.Value(), TickHook::Update});
    REQUIRE(rigPhase);
    CHECK(rigPhase.Value() == TickPhase::PostPhysics);
    auto partPhase = world.GetTickEffectivePhase(TickPoint{part.reference, TickHook::Update});
    REQUIRE(partPhase);
    CHECK(partPhase.Value() == TickPhase::PreRender);
    // 0.05초 간격은 1/60초 프레임 여섯 개(0.1초)에서 매 프레임보다 적게 돈다.
    constexpr int frames = 6;
    for (int frame = 0; frame < frames; ++frame) {
        REQUIRE(fixture.Tick());
    }

    FieldValue ticks(fixture.allocator);
    const PathStep ticksStep{PacedTicksId};
    REQUIRE(PathRead(world.Objects(), world.Access(), rig.Value(),
                     PropertyPath{Span<const PathStep>(&ticksStep, 1)}, ticks));
    CHECK(ticks.signedInteger >= 1 && ticks.signedInteger < frames - 1);
    CHECK(logs.Warnings() == 0);
}

// 스크립트 진입 안(Sparks Tick 진입 끝의 필드 통지 handler — SL 4.3절 출처 셋째)의 C++ 파괴는 그
// 단계 끝에 적용된다(EI3b2 b2b — 진입 경계가 World 진입 계수를 연다): handler 안에서는 아직 파괴
// 대기가 아니고, 같은 프레임 뒤 단계(LateTick)의 스크립트는 파괴 대기가 된 그 객체를 null로
// 읽는다(b2b2 — b2-D7). 진입 밖 C++ 파괴의 PendingDestroy 조회도 본다(Component는 소유 Actor로).
TEST(ScriptWorld_EntryDestroyAppliesAtStageEnd) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    auto watcher = world.SpawnActor(MoverType);
    auto buddy = world.SpawnActor(MoverType);
    REQUIRE(watcher && buddy);
    REQUIRE(fixture.WriteReference(watcher.Value(), BuddyId, buddy.Value()));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(watcher.Value(), SeenId, 1));
    CHECK(fixture.IntIs(watcher.Value(), LateSeenId, 1));

    bool armed = true;
    bool inEntry = false;
    bool pendingInside = true;
    auto subscribed = world.Objects().TrySubscribe(
        world.Access(), watcher.Value(), NotifyTarget{TicksId},
        FieldChangeDelegate::CreateLambda([&](ObjectHandle, Guid) noexcept {
            if (!armed) {
                return;
            }

            armed = false;
            inEntry = world.InScriptEntry();
            CHECK(world.DestroyActor(buddy.Value()).IsOk());
            pendingInside = world.IsPendingDestroy(buddy.Value());
        }));
    REQUIRE(subscribed);
    REQUIRE(fixture.Tick());
    CHECK(inEntry);
    CHECK(!pendingInside);
    // 같은 단계(PrePhysics Tick)에서는 살아 있었고(SD3), LateTick(LateUpdate)은 파괴 대기라 null로
    // 읽었다(살아 있는 viewer에는 예외가 없다).
    CHECK(fixture.IntIs(watcher.Value(), SeenId, 2));
    CHECK(fixture.IntIs(watcher.Value(), LateSeenId, 1));
    CHECK(!world.HasActor(buddy.Value()));
    CHECK(!world.InScriptEntry());

    // 진입 밖 C++ 파괴는 즉시 파괴 대기이고, 그 Component도 파괴 대기로 조회된다.
    auto other = world.SpawnActor(MoverType);
    REQUIRE(other);
    auto part = world.AddComponent(other.Value(), SpinnerType);
    REQUIRE(part);
    CHECK(!world.IsPendingDestroy(part.Value()));
    REQUIRE(world.DestroyActor(other.Value()));
    CHECK(world.IsPendingDestroy(other.Value()));
    CHECK(world.IsPendingDestroy(part.Value()));
    REQUIRE(fixture.Tick());
    CHECK(!world.IsPendingDestroy(other.Value()));
    CHECK(logs.Warnings() == 0);
}

// 적용 뒤 null은 살아 있는 viewer에 예외가 없다(ScriptRuntime 12장 15절 b2-D7 — 리뷰 M1): 단독
// 파괴된 Component를 살아 있는 소유 Actor의 LateTick이 같은 프레임에 null로 읽는다(정리 전).
TEST(ScriptWorld_PendingHiddenFromLiveOwner) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    auto owner = world.SpawnActor(MoverType);
    REQUIRE(owner);
    auto piece = world.AddComponent(owner.Value(), SpinnerType);
    REQUIRE(piece);
    REQUIRE(fixture.WriteReference(owner.Value(), PieceId, piece.Value()));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(owner.Value(), LatePieceId, 1));
    REQUIRE(world.DestroyComponent(piece.Value()));
    CHECK(world.IsPendingDestroy(piece.Value()));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(owner.Value(), LatePieceId, 1));
    CHECK(!world.IsPendingDestroy(piece.Value()));
    CHECK(logs.Warnings() == 0);
}

// 정리 hook은 같은 Actor의 정리 대상만 본다(b2-D7): Actor Destroy hook은 자기 Component를 보고
// 같은 정리의 다른 Actor는 null로 읽는다. Component Destroy hook은 파괴 대기인 소유 Actor를 본다.
TEST(ScriptWorld_CleanupHookSeesOwnBundle) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    auto report = world.SpawnActor(MoverType);
    auto doomed = world.SpawnActor(MoverType);
    auto buddy = world.SpawnActor(MoverType);
    REQUIRE(report && doomed && buddy);
    auto piece = world.AddComponent(doomed.Value(), SpinnerType);
    REQUIRE(piece);
    REQUIRE(fixture.WriteReference(doomed.Value(), ReportId, report.Value()));
    REQUIRE(fixture.WriteReference(doomed.Value(), BuddyId, buddy.Value()));
    REQUIRE(fixture.WriteReference(doomed.Value(), PieceId, piece.Value()));
    REQUIRE(fixture.WriteReference(piece.Value(), SpinnerBossId, doomed.Value()));
    REQUIRE(fixture.WriteReference(piece.Value(), SpinnerReportId, report.Value()));
    REQUIRE(fixture.Tick());
    // doomed를 먼저 정리해 그 정리 hook이 Buddy를 파괴 대기(Registry로는 Alive)로 본다.
    REQUIRE(world.DestroyActor(doomed.Value()));
    REQUIRE(world.DestroyActor(buddy.Value()));
    REQUIRE(fixture.Tick());
    CHECK(!world.HasActor(doomed.Value()) && !world.HasActor(buddy.Value()));
    // 기대대로면 두 정리 hook 모두 끝의 TripEnd에서만 fault가 났다(Piece·소유 Actor는 보이고 다른
    // Actor Buddy는 null).
    const Span<const sparks::VmSession::FaultRecord> faults =
        fixture.session.Runtime()->Session().Faults();
    const uint32 moverEnd = FunctionNamed(*fixture.module, "Mover.TripEnd");
    const uint32 spinnerEnd = FunctionNamed(*fixture.module, "Spinner.TripEnd");
    uint32 ends = 0;
    for (const sparks::VmSession::FaultRecord& fault : faults) {
        const bool atEnd = fault.function == moverEnd || fault.function == spinnerEnd;
        ends += atEnd ? 1 : 0;
        CHECK(atEnd);
    }

    CHECK(ends == 2);
}

// 적용된 instance의 정지 실행은 재개하지 않는다(b2-D7 VM admission — SparksRuntime 2.6절): 같은
// 프레임 재개 단계에서 기한이 된 Delay도 건너뛰고 정리가 취소한다. 파괴하지 않은 짝은 재개한다.
TEST(ScriptWorld_AppliedInstanceDoesNotResume) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    auto report = world.SpawnActor(MoverType);
    auto doomed = world.SpawnActor(MoverType);
    auto kept = world.SpawnActor(MoverType);
    REQUIRE(report && doomed && kept);
    for (ObjectHandle mover : {doomed.Value(), kept.Value()}) {
        REQUIRE(fixture.WriteBool(mover, WaitDelayId, true));
        REQUIRE(fixture.WriteReference(mover, ReportId, report.Value()));
    }

    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(report.Value(), ResumedId, 0));
    REQUIRE(world.DestroyActor(doomed.Value()));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(report.Value(), ResumedId, 1));
    CHECK(fixture.IntIs(kept.Value(), TraceId, 1234));
    CHECK(!world.HasActor(doomed.Value()));
    CHECK(logs.Warnings() == 0);
}

// 스크립트의 RequestDestroy(b2-D3): 같은 단계 안 반복 요청은 안전하고, 다른 Actor·Component의
// 파괴는 그 단계 끝에 적용된다(같은 단계는 읽히고 LateTick은 null). 자기 파괴도 단계 끝이다. 경고
// 없음.
TEST(ScriptWorld_RequestDestroyAppliesAtStageEnd) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    auto bomber = world.SpawnActor(BomberType);
    auto victim = world.SpawnActor(MoverType);
    auto holder = world.SpawnActor(MoverType);
    REQUIRE(bomber && victim && holder);
    auto part = world.AddComponent(holder.Value(), SpinnerType);
    REQUIRE(part);
    REQUIRE(fixture.WriteReference(bomber.Value(), BomberTargetId, victim.Value()));
    REQUIRE(fixture.WriteReference(bomber.Value(), BomberPartId, part.Value()));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(bomber.Value(), BomberLateSeenId, 11));

    REQUIRE(fixture.WriteBool(bomber.Value(), BomberStrikeId, true));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(bomber.Value(), BomberSeenAfterId, 1));
    CHECK(fixture.IntIs(bomber.Value(), BomberLateSeenId, 11));
    CHECK(!world.HasActor(victim.Value()));
    CHECK(world.HasActor(holder.Value()));
    CHECK(!fixture.ReadInt(part.Value(), SpinnerTraceId).IsOk());

    REQUIRE(fixture.WriteBool(bomber.Value(), BomberSelfBlastId, true));
    REQUIRE(fixture.Tick());
    CHECK(!world.HasActor(bomber.Value()));
    CHECK(fixture.session.Runtime()->Session().Faults().Size() == 0);
    CHECK(logs.Warnings() == 0);
}

// 스크립트의 SetEnabled(b2-D3): 단계 안에서는 원하는 값만 바뀌고(Enabled 거짓, Disable hook 아직)
// 단계 끝에 hook이 돈다. 같은 단계 안 끔 → 켬은 hook이 없다. 끔과 파괴를 함께 요청하면 끔이 먼저다.
TEST(ScriptWorld_SetEnabledAppliesAtStageEnd) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    auto bomber = world.SpawnActor(BomberType);
    auto quitter = world.SpawnActor(BomberType);
    REQUIRE(bomber && quitter);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(bomber.Value(), BomberTraceId, 2));

    REQUIRE(fixture.WriteBool(bomber.Value(), BomberFlickerId, true));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(bomber.Value(), BomberTraceId, 2));

    REQUIRE(fixture.WriteBool(bomber.Value(), BomberDimId, true));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(bomber.Value(), BomberDimSeenId, 1));
    CHECK(fixture.IntIs(bomber.Value(), BomberTraceId, 25));

    REQUIRE(fixture.WriteBool(quitter.Value(), BomberQuitId, true));
    REQUIRE(fixture.Tick());
    CHECK(!world.HasActor(quitter.Value()));
    CHECK(fixture.session.Runtime()->Session().Faults().Size() == 0);
    CHECK(logs.Warnings() == 0);
}

// 다른 Component의 SetEnabled(b2-D3): 단계 안 끔 → 켬 → 끔은 큐에 하나라 단계 끝에 마지막 값으로
// Disable이 한 번 돈다(단계 안에서는 hook 전 — Trace 123).
TEST(ScriptWorld_ComponentSetEnabledAppliesAtStageEnd) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    auto bomber = world.SpawnActor(BomberType);
    auto holder = world.SpawnActor(MoverType);
    REQUIRE(bomber && holder);
    auto part = world.AddComponent(holder.Value(), SpinnerType);
    REQUIRE(part);
    REQUIRE(fixture.WriteReference(bomber.Value(), BomberPartId, part.Value()));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(part.Value(), SpinnerTraceId, 123));

    REQUIRE(fixture.WriteBool(bomber.Value(), BomberDimPartId, true));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(bomber.Value(), BomberDimSeenId, 10));
    CHECK(fixture.IntIs(part.Value(), SpinnerTraceId, 1235));
    CHECK(logs.Warnings() == 0);
}

// Start hook(시작 처리 창)의 RequestDestroy는 시작 처리 끝에 적용된다.
TEST(ScriptWorld_RequestDestroyFromStart) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    auto bomber = world.SpawnActorDeferred(BomberType);
    REQUIRE(bomber);
    REQUIRE(fixture.WriteBool(bomber.Value(), BomberBlastOnStartId, true));
    REQUIRE(world.FinishSpawning(bomber.Value()));
    CHECK(world.HasActor(bomber.Value()));
    REQUIRE(fixture.Tick());
    CHECK(!world.HasActor(bomber.Value()));
    CHECK(fixture.session.Runtime()->Session().Faults().Size() == 0);
    CHECK(logs.Warnings() == 0);
}

// World 장부 밖 객체의 RequestDestroy는 반환 값이 없으므로 Warning을 남긴다(b2-D3 — 개정 93).
// 스크립트 진입 밖 C++ 호출은 Destroy와 같이 즉시 파괴 대기다.
TEST(ScriptWorld_RequestDestroyOutsideWorldWarns) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    auto permit = world.BeginExternalCreation();
    REQUIRE(permit);
    auto stray = world.Objects().NewObject<SceneComponent>(
        world.Access(), ObjectTypeIdOf<SceneComponent>(), {}, {}, permit.Value().CreationKey());
    permit.Value().Release();
    REQUIRE(stray);
    REQUIRE(
        world.With<SceneComponent>(stray.Value().Handle(), [](SceneComponent& component) noexcept {
            component.RequestDestroy();
        }));
    CHECK(logs.Warnings() == 1);
    CHECK(logs.Contains("RequestDestroyFailed"));

    auto actor = world.SpawnActor(MoverType);
    REQUIRE(actor);
    REQUIRE(
        world.With<Actor>(actor.Value(), [](Actor& value) noexcept { value.RequestDestroy(); }));
    CHECK(world.IsPendingDestroy(actor.Value()));
    REQUIRE(fixture.Tick());
    CHECK(!world.HasActor(actor.Value()));
    CHECK(logs.Warnings() == 1);
}

// function 위치의 fault 기록 횟수다(없으면 0).
uint64 FaultCount(Fixture& fixture, const char* function) noexcept {
    const uint32 index = FunctionNamed(*fixture.module, function);
    uint64 count = 0;
    for (const sparks::VmSession::FaultRecord& record :
         fixture.session.Runtime()->Session().Faults()) {
        count += record.function == index ? record.count : 0;
    }

    return count;
}

// Actor의 Tick 켜고 끄기·phase 바꾸기·비활성화 → 활성화(외부 Tick 재등록 경로 모두)를 낸다.
void ReviveTicks(World& world, ObjectHandle actor) noexcept {
    CHECK(world.With<Actor>(actor, [](Actor& value) noexcept {
        CHECK(value.SetTickEnabled(false).IsOk());
        CHECK(value.SetTickEnabled(true).IsOk());
    }));
    CHECK(world.SetTickPhase(actor, TickPhase::PostPhysics).IsOk());
    CHECK(world.With<Actor>(actor, [](Actor& value) noexcept { return value.SetEnabled(false); }));
    CHECK(world.With<Actor>(actor, [](Actor& value) noexcept { return value.SetEnabled(true); }));
}

// Tick hook fault는 VM Tick 중지이고 bridge가 World 외부 Tick 등록을 뺀다(b2-D5 — C++ Tick이 남는
// 것은 World ExternalLifecycle_StopExternalTicks). Tick 재등록 경로가 되살리지 않고, Tick 중지는
// 격리가 아니라 Disable·Enable hook은 돈다.
TEST(ScriptWorld_TickFaultStopsExternalTicks) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const uint32 base = world.Stats().ticks.registered;
    auto faulter = world.SpawnActor(FaulterType);
    REQUIRE(faulter);
    REQUIRE(fixture.Tick());
    CHECK(world.Stats().ticks.registered == base + 1);
    CHECK(fixture.IntIs(faulter.Value(), FaulterTicksId, 1));

    REQUIRE(fixture.WriteBool(faulter.Value(), FaulterTickFaultId, true));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(faulter.Value(), FaulterTicksId, 2));
    CHECK(FaultCount(fixture, "Faulter.Trip") == 1);
    CHECK(world.Stats().ticks.registered == base);

    ReviveTicks(world, faulter.Value());
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Tick());
    CHECK(world.Stats().ticks.registered == base);
    CHECK(fixture.IntIs(faulter.Value(), FaulterTicksId, 2));
    CHECK(fixture.IntIs(faulter.Value(), FaulterTraceId, 252));
    CHECK(FaultCount(fixture, "Faulter.Trip") == 1);
    CHECK(!logs.Contains("could not stop"));
}

// 격리 창의 세 번째 fault(재개된 Tick 실행)는 격리이고 bridge가 외부 Tick 등록을 뺀다(b2-D5). 격리
// 뒤 비활성화 → 활성화에 Disable·Enable hook이 없고, 파괴 때 Destroy hook은 한 번 돈다.
TEST(ScriptWorld_IsolationStopsExternalTicks) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const uint32 base = world.Stats().ticks.registered;
    auto faulter = world.SpawnActor(FaulterType);
    REQUIRE(faulter);
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.WriteBool(faulter.Value(), FaulterLateFaultId, true));
    // 프레임마다 Tick(PrePhysics)이 정지하고 다음 프레임 재개 단계(ScriptResume — PostPhysics
    // 시작)에서 fault한다: 세 번째 fault는 넷째 프레임의 Tick 뒤라 Tick 횟수는 처음 1 + 넷이다.
    constexpr uint32 Frames = sparks::VmSession::IsolationFaults + 1;
    for (uint32 frame = 0; frame < Frames; ++frame) {
        REQUIRE(fixture.Tick());
    }

    CHECK(FaultCount(fixture, "Faulter.Trip") == sparks::VmSession::IsolationFaults);
    CHECK(fixture.IntIs(faulter.Value(), FaulterTicksId, 1 + Frames));
    CHECK(world.Stats().ticks.registered == base);

    ReviveTicks(world, faulter.Value());
    REQUIRE(fixture.Tick());
    CHECK(world.Stats().ticks.registered == base);
    CHECK(fixture.IntIs(faulter.Value(), FaulterTicksId, 1 + Frames));
    CHECK(fixture.IntIs(faulter.Value(), FaulterTraceId, 2));

    REQUIRE(world.DestroyActor(faulter.Value()));
    REQUIRE(fixture.Tick());
    CHECK(!world.HasActor(faulter.Value()));
    CHECK(FaultCount(fixture, "Faulter.TripDestroy") == 1);
    CHECK(!logs.Contains("could not stop"));
}

// 한 진입(재개 단계) 안에서 VM 기록 상한(VmSessionMaxStateChanges)보다 많은 instance가 격리되면
// ScriptRuntime이 instance 표를 훑어 넘친 객체까지 모두 외부 Tick을 멈춘다(b2-D5 넘침 — Info).
TEST(ScriptWorld_StateChangeOverflowScansInstances) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const uint32 base = world.Stats().ticks.registered;
    constexpr uint32 Count = sparks::VmSessionMaxStateChanges + 6;
    ObjectHandle faulters[Count];
    for (ObjectHandle& faulter : faulters) {
        auto spawned = world.SpawnActor(FaulterType);
        REQUIRE(spawned);
        faulter = spawned.Value();
    }

    REQUIRE(fixture.Tick());
    CHECK(world.Stats().ticks.registered == base + Count);
    for (const ObjectHandle faulter : faulters) {
        REQUIRE(fixture.WriteBool(faulter, FaulterLateFaultId, true));
    }

    // 모두 같은 프레임에 정지·재개하므로 세 번째 fault 프레임의 재개 단계 하나가 모두 격리한다.
    for (uint32 frame = 0; frame < sparks::VmSession::IsolationFaults + 1; ++frame) {
        REQUIRE(fixture.Tick());
    }

    CHECK(FaultCount(fixture, "Faulter.Trip") ==
          uint64{Count} * sparks::VmSession::IsolationFaults);
    CHECK(world.Stats().ticks.registered == base);
    REQUIRE(fixture.Tick());
    CHECK(
        fixture.IntIs(faulters[Count - 1], FaulterTicksId, 2 + sparks::VmSession::IsolationFaults));
    CHECK(!logs.Contains("could not stop"));
}

// Disable·Enable hook이 서로 반대 SetEnabled를 내는 스크립트 사슬은 한 번에 64 round까지 적용하고
// 나머지를 넘긴다(b2a 상한 — 넘김 Warning 한 번). 사슬을 끊으면 넘긴 요청이 적용된다.
TEST(ScriptWorld_EnableChainCarriesOver) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    auto faulter = world.SpawnActor(FaulterType);
    REQUIRE(faulter);
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.WriteBool(faulter.Value(), FaulterBounceId, true));
    // 진입 밖 C++ 비활성화는 즉시: 그 Disable hook의 켜기 요청부터 적용 루프가 64 round 돈다.
    REQUIRE(world.With<Actor>(faulter.Value(),
                              [](Actor& value) noexcept { return value.SetEnabled(false); }));
    CHECK(fixture.IntIs(faulter.Value(), FaulterBouncesId, 1 + World::MaxChangeApplyRounds));
    CHECK(world.DeferredChangeCount() == 1);
    CHECK(logs.Warnings() == 1);
    CHECK(logs.Contains("DeferredChangesCarried"));

    REQUIRE(fixture.WriteBool(faulter.Value(), FaulterBounceId, false));
    REQUIRE(world.Settle());
    CHECK(world.DeferredChangeCount() == 0);
    CHECK(fixture.IntIs(faulter.Value(), FaulterTraceId, 22));
    CHECK(logs.Warnings() == 1);
}

// 모든 fault 기록의 횟수 합이다.
uint64 TotalFaults(Fixture& fixture) noexcept {
    uint64 count = 0;
    for (const sparks::VmSession::FaultRecord& record :
         fixture.session.Runtime()->Session().Faults()) {
        count += record.count;
    }

    return count;
}

// kind 종류 Faulter를 flag를 켜고 만든다(FinishSpawning 결과를 돌려준다).
Result<ObjectHandle> SpawnFaulterWith(Fixture& fixture, Guid flag,
                                      const SpawnParams& params = {}) noexcept {
    auto actor = fixture.world->SpawnActorDeferred(FaulterType, params);
    if (!actor) {
        return actor;
    }

    if (auto written = fixture.WriteBool(actor.Value(), flag, true); !written) {
        return Result<ObjectHandle>::Failure(written.Error());
    }

    if (auto finished = fixture.world->FinishSpawning(actor.Value()); !finished) {
        return Result<ObjectHandle>::Failure(finished.Error());
    }

    return actor;
}

// 자기 Awake hook의 RequestDestroy(b2e 결정): 생성 중 대상이라 즉시 파괴 대기가 되고 Spawn은 성공해
// handle을 돌려준다(스크립트에는 null로 보인다 — UE SpawnActor의 null과 같은 관찰). 켜지지 않으며
// (Enable hook 없음 — Trace 0) fault·경고는 없고 정리의 Destroy hook은 한 번 돈다(LateFault의
// TripDestroy 위치로 확인 — Tick은 돌지 않는다).
TEST(ScriptWorld_SelfDestroyInAwakeKeepsSpawn) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    auto actor = world.SpawnActorDeferred(FaulterType);
    REQUIRE(actor);
    REQUIRE(fixture.WriteBool(actor.Value(), FaulterBlastOnAwakeId, true));
    REQUIRE(fixture.WriteBool(actor.Value(), FaulterLateFaultId, true));
    REQUIRE(world.FinishSpawning(actor.Value()));
    CHECK(world.IsPendingDestroy(actor.Value()));
    CHECK(fixture.IntIs(actor.Value(), FaulterTraceId, 0));
    REQUIRE(fixture.Tick());
    CHECK(!world.HasActor(actor.Value()));
    CHECK(FaultCount(fixture, "Faulter.TripDestroy") == 1);
    CHECK(TotalFaults(fixture) == 1);
    CHECK(logs.Warnings() == 0);
}

// Teardown 명령 예산(SL 9.3절): 끝나지 않는 Destroy hook은 예산이 끊고(fault 기록 하나) 정리가
// 끝난다. World는 이어서 돈다.
TEST(ScriptWorld_TeardownBudgetEndsDestroyHook) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    auto spinner = SpawnFaulterWith(fixture, FaulterSpinId);
    REQUIRE(spinner);
    REQUIRE(fixture.Tick());
    REQUIRE(world.DestroyActor(spinner.Value()));
    REQUIRE(fixture.Tick());
    CHECK(!world.HasActor(spinner.Value()));
    CHECK(TotalFaults(fixture) == 1);
    auto next = world.SpawnActor(MoverType);
    REQUIRE(next);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(next.Value(), TicksId, 1));
}

// // 서브 레벨 unload의 정리는 Disable → Destroy 순서다(SL 9.1절 표 — Destroy hook이 Trace 256을
// 본다). persistent Level의 객체는 정리 hook을 받지 않는다.
TEST(ScriptWorld_LevelUnloadRunsDisableThenDestroy) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    auto level = world.CreateLevel("Streamed");
    REQUIRE(level);
    SpawnParams params;
    params.level = level.Value();
    auto actor = SpawnFaulterWith(fixture, FaulterCheckOrderId, params);
    auto stays = SpawnFaulterWith(fixture, FaulterCheckOrderId);
    REQUIRE(actor && stays);
    REQUIRE(fixture.Tick());
    REQUIRE(world.DestroyLevel(level.Value()));
    REQUIRE(fixture.Tick());
    CHECK(!world.HasActor(actor.Value()));
    CHECK(world.HasActor(stays.Value()));
    CHECK(fixture.IntIs(stays.Value(), FaulterTraceId, 2));
    CHECK(FaultCount(fixture, "Faulter.TripEnd") == 1);
    CHECK(FaultCount(fixture, "Faulter.TripOrder") == 0);
}

// Tryout Stop: Tryout World 종료(TryoutEnded)는 Disable → Destroy로 정리하고 EndWorld가 묶음을
// 푼다.
TEST(ScriptWorld_TryoutStopEndsSession) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.session.AddModule(*fixture.module, fixture.reason));
    fixture.world = fixture.Make(2, ScriptOnly, WorldKind::Tryout);
    REQUIRE(fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    auto actor = SpawnFaulterWith(fixture, FaulterCheckOrderId);
    REQUIRE(actor);
    REQUIRE(fixture.Tick());
    REQUIRE(world.Shutdown(EndPlayReason::TryoutEnded));
    CHECK(FaultCount(fixture, "Faulter.TripEnd") == 1);
    CHECK(FaultCount(fixture, "Faulter.TripOrder") == 0);
    REQUIRE(fixture.session.EndWorld(world));
    CHECK(fixture.session.Runtime() == nullptr);
    CHECK(!logs.Contains("ScriptInstancesLeftAtEndWorld"));
    fixture.world.Reset();
}

// EndWorld 때 World가 끝났는데도 붙은 instance가 남으면 Error(수)를 남기고 hook 없이 뗀 뒤 묶음을
// 푼다(b2-D6 — 시험은 VM에 직접 붙인 instance로 모사한다).
TEST(ScriptWorld_EndWorldClosesLeftInstances) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    REQUIRE(world.Shutdown());
    sparks::VmSession& vm = fixture.session.Runtime()->Session();
    REQUIRE(vm.Modules().Size() == 1);
    constexpr uint64 StrayHandle = 0x7777000000000001ull;
    REQUIRE(vm.AttachInstance(StrayHandle, *vm.Modules()[0], ClassNamed(*fixture.module, "Faulter"),
                              nullptr));
    CHECK(vm.AttachedCount() == 1);
    REQUIRE(fixture.session.EndWorld(world));
    CHECK(fixture.session.Runtime() == nullptr);
    CHECK(logs.Contains("ScriptInstancesLeftAtEndWorld"));
    fixture.world.Reset();
}

} // namespace script_world_tests_file
