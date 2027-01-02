#pragma once

#include <Core/Result.h>
#include <Object/ModuleRegistration.h>
#include <Plume/PlumePortClassDesc.h>
#include <Plume/PlumeTypeId.h>

// 시험 포트 서술과 등록 도우미다(Docs/Design/Plume/09-DataPorts/09.7-Pu8aPortFoundation.ko.md
// 9.7.6절). 서술 테이블은 이 모듈 소스에 있다(공유 라이브러리마다 다른 주소가 되지 않게 — 같은 서술
// 재등록 판정은 functions 주소로 한다).
namespace rocks {

class TypeRegistry;

// PlumeFixturePort 서술이다: 멤버 핀 "Fixture", 대상 CPU·GPU, 판 올림 갱신 함수
// PlumeFixturePortUpgrade. 함수:
// - Scale(판 1): value float(기본값 2) → result float. 판 0의 입력 이름 in을 판 1에서 value로
// 바꿨다.
// - Emit: count int(기본값 1). RequiresExecPin·RequiresSerial, roles = 입자 생성·갱신.
// - Tagged: → result vec3. specifier Mode(기본값 Linear).
// - Echo(판 1): value float → value float(같은 이름 입출력 — "value#Out" key). 판 0에서 올리는
//   갱신이 없다(NoUpgrade 시험).
// - GpuOnly·SystemOnly·EmitterOnly·EventOnly(판 0, → result float): 대상 GPU만, roles = 시스템
//   생성·갱신, roles = 이미터 갱신만, roles = 처리기만(PU8b1 대상·역할 시험 —
//   09-DataPorts/09.8-Pu8bPortCompile.ko.md 9.8.11절).
// - CaseEcho(판 0): Value float → value float(대소문자만 다른 입출력 — "value#Out" key).
// - Counter(판 0, → result float): UsesRandomCounter, 대상 CPU(행 난수 카운터 시험 —
//   09-DataPorts/09.20-Pu8g3StaticMeshPort.ko.md 9.20.6절).
// - MakeCoord(판 0): value float → Coord PlumeMeshTriCoordinate, ReadCoord(판 0): Coord
//   PlumeMeshTriCoordinate → result float. 대상 CPU(포트 함수 struct 출력 → struct 입력 연결
//   시험 — 실행 객체는 결합하지 않는다).
// - Gather(판 0): scale float, 가변 입력(float·vec3) → sum float = scale × 가변 성분 합. Spread(판
//   0): value float → count float(가변 성분 수), 가변 출력(float·vec3)의 성분마다 value(가변 핀
//   시험 — 12-GameplayIntegration/12.15-Pu11c1ChannelPorts.ko.md 12.15.3절).
ROCKS_PLUMETESTFIXTURES_API const PlumePortClassDesc& PlumeFixturePortDesc() noexcept;

// PlumeFixtureOtherPort 서술이다: 멤버 핀 "Other", 대상 CPU, 함수 Value(판 1, → result float),
// 갱신 함수 없음.
ROCKS_PLUMETESTFIXTURES_API const PlumePortClassDesc& PlumeFixtureOtherPortDesc() noexcept;

// PlumeFixtureTickPort의 인스턴스 데이터 크기다(9.10.9절 — 정렬 16의 배수가 아닌 크기라 같은
// 시스템의 두 번째 Tick 근원 offset이 48로 올림되는지 시험한다).
inline constexpr uint32 PlumeFixtureTickDataSize = 40;

// Gather·Spread 실행 객체가 받는 가변 성분 수 상한이다.
inline constexpr uint32 PlumeFixtureMaxVariadicComponents = 16;

// PlumeFixtureOtherPort 실행 객체의 Value 결과다.
inline constexpr float PlumeFixtureOtherValue = 7.0f;

// 시험 포트 함수의 판이다(서술과 실행 객체가 같은 값을 쓴다 — 실행 객체는 판이 다르면 결합하지
// 않는다).
inline constexpr uint32 PlumeFixtureScaleVersion = 1;
inline constexpr uint32 PlumeFixtureEchoVersion = 1;
inline constexpr uint32 PlumeFixtureOtherValueVersion = 1;

// PlumeFixtureTickPort 서술이다: 멤버 핀 "Tick", 대상 CPU, 데이터 PlumeFixtureTickDataSize byte,
// 실행 bit PreTick·PostTick·TickGroups·FrameEnd, 갱신 함수 없음. 함수(판 0):
// - Scale: value float → result float = value × (초기화 때의 port scale).
// - InitCount: → result float = 이 데이터의 초기화 번호(실행 객체마다 1부터 — 재초기화하면 는다).
// - PreTicks: → result float = 이 데이터가 받은 앞 tick 수.
// PlumeFixturePort 실행 객체(MakeRuntime)가 결합하는 함수:
// - Scale(value × scale), Echo·CaseEcho(value), SystemOnly·EmitterOnly·EventOnly(scale), Emit(출력
//   없음), Counter(그 행 카운터 값 — 부를 때마다 하나씩 는다).
// - Tagged: Mode가 Linear면 (scale, 2·scale, 3·scale), 그 밖은 NotFound.
// - Gather·Spread: 가변 성분 수가 PlumeFixtureMaxVariadicComponents 이하이고 bind 정보의 성분 수가
//   가변 목록과 맞을 때만(그 밖은 NotFound).
// - GpuOnly: NotFound.
// Other 실행 객체는 Value(PlumeFixtureOtherValue)를 결합하고, Clash·Late·Lossy는 모든 함수가
// NotFound다.
ROCKS_PLUMETESTFIXTURES_API const PlumePortClassDesc& PlumeFixtureTickPortDesc() noexcept;

// PlumeFixtureRefreshPort 서술이다: Tick 서술과 같고(함수·데이터 크기·실행 객체) 멤버 핀은
// "Refresh", 실행 bit에 RefreshInPlace를 더한다(9.13.5절 — 값만 바꾼 User 포트의 제자리 갱신).
ROCKS_PLUMETESTFIXTURES_API const PlumePortClassDesc& PlumeFixtureRefreshPortDesc() noexcept;

// PlumeFixtureIssuePort 서술이다(09.23-Pu8hExternalPortAndIssues.ko.md 9.23.7절): 멤버 핀
// "Issue", 대상 CPU, 함수 없음, 문제 종류 셋 — 0 Error(고침: fixCount 하나 더함)·1 Warning·
// 2 Info. 수집 함수는 칸 값대로 낸다(PlumeFixtureIssuePort 주석). 시험이 직접 등록한다.
ROCKS_PLUMETESTFIXTURES_API const PlumePortClassDesc& PlumeFixtureIssuePortDesc() noexcept;
// PlumeFixtureIssuePort가 reportUnknown일 때 내는 서술에 없는 kind다.
inline constexpr uint32 PlumeFixtureIssueUnknownKind = 9;
// 이 모듈의 리플렉션 타입(시험 포트들)을 등록한다. Plume 타입이 먼저 등록돼 있어야 한다.
ROCKS_PLUMETESTFIXTURES_API Result<void>
RegisterPlumeTestFixturesTypes(ModuleRegistration& registration) noexcept;

// 시험 포트 넷(Fixture·Other·Tick·Refresh)을 포트 등록표에 넣고(프로세스에 한 번 — 다시 불러도
// 같은 타입) 네 타입을 돌려준다.
// 자기 임시 타입 등록표(Plume·이 모듈 타입)로 class를 검사하므로 PlumeSchemaCatalog 등록 전에
// 부른다(catalog가 등록 때 핀 타입 표를 만든다). 실패하면 platform::Fatal이다.
struct PlumeFixturePortTypes {
    PlumeTypeId port;
    PlumeTypeId other;
    PlumeTypeId tick;
    PlumeTypeId refresh;
};

ROCKS_PLUMETESTFIXTURES_API PlumeFixturePortTypes PlumeEnsureFixturePorts() noexcept;

} // namespace rocks
