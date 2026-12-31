# WorldSettings

기준일: 2026-12-31 · 개정 17 · 상태: **WT3·WT5a–WT5d·WT6(AI 스위치)·WT7(내비게이션, 미빌드) 구현, WTR6 Sparks 끝 — WT4는 Strata**

레벨마다 하나씩 있는 설정 Actor다. 주 Level의 것이 World 전체의 설정이 된다. UE `AWorldSettings`(`EN/Classes/GameFramework/WorldSettings.h`)에 해당한다. [Ignis](../Ignis/README.ko.md) 14.1절이 선행 단계로 정했다(결정 IGD14 — 없는 기반을 다른 자리에 임시로 두지 않고 정식으로 먼저 만든다).

| 장 | 내용 |
| --- | --- |
| [1. 범위·UE 대조](01-ScopeUe.ko.md) | 범위, UE 5.8 구조, Rocks 현재 상태와 막힌 점 |
| [2. 타입·World 규칙](02-TypeAndWorld.ko.md) | `WorldSettings` 클래스, Actor 성질, Level마다 하나, 주 Level과 유효 WorldSettings, 수리, 알림, API |
| [3. 필드](03-Fields.ko.md) | UE 필드 전부의 Rocks 자리·이름·기본값·소비자·단계, 넣지 않는 필드와 까닭 |
| [4. 저장·열기·시작](04-SaveLoadStart.ko.md) | 새 레벨, 저장 검사, 편집 열기·게임 로드·Tryout, 맵 열기 순서(Director 선택), 쿠킹, 네트워크 |
| [5. 편집기](05-Editor.ko.md) | Strata World Settings 패널, 여는 길, 아웃라이너·선택·삭제, World Override 메뉴, 편집 후처리 |
| [6. 결정·단계](06-DecisionsStages.ko.md) | 결정 WTD1–, UE와 다른 점, 단계 WT1–WT7, 시험, 다른 문서 개정·요청, 리뷰 반영, 개정 기록 |

## 용어

| Rocks | UE 5.8 | 뜻 |
| --- | --- | --- |
| `WorldSettings` | `AWorldSettings` | Level마다 하나인 설정 Actor(코드 이름. 문서에서도 이 이름으로 쓴다) |
| 주 Level | persistent Level(맵 패키지의 Level) | World가 연 맵의 Level. World마다 많아야 하나(2.4절) |
| 유효 WorldSettings | `UWorld::GetWorldSettings()` | 주 Level의 WorldSettings, 주 Level이 없으면 persistent Level의 것(2.4절) |
| persistent Level | (대응 없음 — 2.4절) | World가 시작할 때 스스로 만드는 저장하지 않는 Level(`World::PersistentLevel`) |
| 설정 문맥 | `GetDefault<U…Settings>()` | `World::Settings()`가 돌려주는 프로젝트·엔진 설정(`config::ConfigContext`). WorldSettings와 다른 것이다 |

**이름 주의.** Rocks 문서는 지금까지 "World 설정 문맥"을 `World::Settings()`(설정 문맥)의 뜻으로 써 왔다. 이 문서와 소비자 문서는 레벨 설정 Actor를 언제나 `WorldSettings`로 쓰고 "World 설정"이라고 줄이지 않는다(WTD2).

## 경로 약어

- `EN/` = UE `Engine/Source/Runtime/Engine/`, `ED/` = UE `Engine/Source/Editor/`, `EC/` = UE `Engine/Config/`. 확인한 클론: `C:\github\UnrealEngine`(UE 5.8.4, f45729c0b6f0).

## 다른 문서와의 관계

- 레벨 패키지·편입: [레벨 패키지](../LevelPackage/README.ko.md) 3·6장, [엔진 런타임 29장](../EngineRuntime/29-LevelAdoption.ko.md).
- 맵 열기·Director: [엔진 런타임](../EngineRuntime/README.ko.md) 18.5·19·21장.
- 편집기: [Rocks Strata](../RocksStrata/README.ko.md) 20장(기본 배치에 World Settings 자리가 이미 있다)·24장(아웃라이너)·29장(Inspector)·40장(요청).
- 필드 소비자: 3장 표의 각 문서가 그 필드의 동작을 정하고 구현 단계를 가진다. 이 문서는 필드의 자리·이름·형·기본값과 WorldSettings 쪽 공통 규칙만 정한다.
