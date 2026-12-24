# 물리 모듈 — 10. 큰 월드(PH11)

[목차](README.ko.md)

2026-12-11 설계. 전체 구현 계획 16.5절(큰 월드와 PhysicsRegion)과 수용 시험 PC07 가운데 지금 할 수 있는 부분이다. 16.5절은 기본안을 Jolt float 위치 build + PhysicsRegion 지역 원점으로 두고, double 위치 build(`JPH_DOUBLE_PRECISION`)를 쓸지는 PC07 비용 측정으로 정한다고 적었다. 이 장은 그 측정과 판정, 판정에 따른 전환을 정한다.

## 10.1 범위

| 이번(PH11) | 나중 |
|---|---|
| float·double 위치 build의 비용·정밀도 측정 도구와 결과(PH11a) | 서버 다중 physics system·region 사이 body 이관·band 질의 병합(16.5절 — 전용 서버, 네트워크 단계) |
| 판정과 그에 따른 전환(PH11b): double이면 build 정의·어댑터·시험을 바꾸고, float이면 client region 원점 이동 설계로 넘어간다 | World Partition cell 크기에 묶인 region grid(16.5절). 서버 다중 system 단계에서 만들고, cell 크기는 `World::WithWorldSettings<WorldSettings>`로 `streaming.mainGrid`·`additionalGrids`에서 읽는다([WorldStreaming 2.2절](../WorldStreaming/02-DataModel.ko.md)) |
| | PC07의 epoch 위반·handoff 접촉 누락 시험(서버 다중 system이 있어야 한다) |

## 10.2 UE 5.8

- Chaos는 위치를 double로 둔다: `FReal`은 double이다(`ChaosCore/Public/Chaos/Real.h:22`). constraint solver는 float로 푼다(`CHAOS_CONSTRAINTSOLVER_LOWPRECISION 1`이면 `FSolverReal = FRealSingle` — `CH/Public/Chaos/Evolution/SolverBody.h:15·38`). 그래서 UE는 큰 좌표에서 물리 원점을 옮기지 않는다.
- UE의 World 원점 이동(`UWorld::SetNewWorldOrigin` — `E/Private/World.cpp:8097-8102`)은 물리 장면을 `FPhysScene::SupportsOriginShifting()`일 때만 옮기는데, Chaos는 거짓을 돌려주고(`E/Private/PhysicsEngine/Experimental/PhysScene_Chaos.cpp:2262-2265`) `ApplyWorldOffset`은 0이 아닌 offset을 `check`로 막는다(`:2267-2270`). 즉 UE 물리는 원점을 옮기지 않고 double 위치로 큰 좌표를 다룬다.
- Jolt double build도 같은 모양이다: 위치(`RVec3`)만 double이고 속도·형상·solver는 float이며, 질의는 base offset 기준 float 결과를 낸다(어댑터 경계 J10, Jolt `Docs/Architecture.md` "Big Worlds").

## 10.3 측정 도구(PH11a)

`Tools/JoltPrecision/` — 엔진 밖 도구다(Engine 층에는 런타임 핵심만 둔다). `run.py`가 Jolt 소스(`Engine/Source/ThirdParty/Jolt/ThirdParty.json`의 번역 단위·include·정의 — Rocks.patch가 적용된 저장소 원본 그대로)를 두 번 컴파일한다.

- float: manifest 정의 그대로(`JPH_CROSS_PLATFORM_DETERMINISTIC`·`JPH_ENABLE_ASSERTS`·`JPH_OBJECT_LAYER_BITS=32`).
- double: 같은 정의 + `JPH_DOUBLE_PRECISION`.
- 컴파일 인자: 고정 LLVM의 `clang++`, `-std=c++17 -O2 -DNDEBUG -ffp-contract=off -fno-fast-math`, ISA 인자 없음(Rocks 빌드와 같이 x64 SSE2·ARM64 NEON — 어댑터 경계 10.2절). 결과 실행 파일은 측정 probe `JoltPrecisionProbe.cpp`와 링크한다.
- 시간 측정은 단일 스레드 job system(`JobSystemSingleThreaded`)으로 한다. 두 build를 같은 조건에서 견주기 위해서다(스레드 수는 두 build에 같은 비율로 듣는다).
- 실행: build마다 `--runs` 번(기본 5) 번갈아 돌리고 시간은 중앙값을 쓴다. 결과는 JSON 한 줄씩이고 `run.py`가 표와 비율을 낸다.

probe 장면(단위 m·s — Jolt 그대로, 축은 Jolt Y 위):

| 이름 | 내용 | 재는 것 |
|---|---|---|
| `pile` | Static 바닥 box(반폭 50 × 0.5 × 50) 위에 반폭 0.25 m 상자 10 × 10 × 10개를 0.6 m 간격 격자로 띄워 떨어뜨린다. 1/60 s로 600 step | step 한 번 평균 시간(접촉 많은 경우) |
| `query` | `pile` 600 step 뒤 장면에 위에서 아래로 ray 10,000개(격자 100 × 100, 결정적 위치), 그다음 반경 0.3 m 구 sweep 2,000개 | 질의 한 번 평균 시간 |
| `stack` | 원점에서 거리 d만큼 옮긴 바닥 위에 반폭 0.5 m 상자 8개 탑. d ∈ {0, 1 km, 10 km, 50 km, 100 km}(X·Z 양쪽에 d). 1/60 s로 600 step | 상자마다 (최종 위치 − d) 와 d = 0 결과의 최대 차, 마지막 step 최대 선속도, 모두 잠들었는지 |

- `stack`의 float build 기대: 위치 반올림 단위가 d·2^-23이다(10 km ≈ 1.2 mm, 100 km ≈ 12 mm). 이 크기의 떨림·어긋남이 실제로 보이는지 확인한다. double build는 d와 무관하게 d = 0 결과와 거의 같아야 한다.
- probe는 assert 실패·abort에서 대화상자를 띄우지 않고 오류를 출력한 뒤 `_exit(1)`로 끝낸다.

## 10.4 판정 기준

측정 전에 정한다.

- double 채택: `pile` step 시간 증가와 `query` 시간 증가가 모두 20% 이하이다. 근거: UE가 double 위치를 쓰고 물리 원점 이동을 하지 않는다(10.2절). float로 가면 client region 원점 이동(전환 때 모든 body·constraint·장부 재배치), physicsOriginEpoch, 이전 epoch 질의·이벤트 거부가 따라오고, 이 비용과 오류 위험이 몇십 % 이하의 step 비용보다 크다. 결정성 build(약 8%)도 같은 근거로 켰다(어댑터 경계 10.2절).
- float 유지: 둘 중 하나라도 20%를 넘는다. 그러면 16.5절 client region 원점 이동 설계를 이 장 10.6절로 이어 쓴다.
- `stack` 결과는 판정에 쓰지 않고, float build에 region이 필요하다는 근거(또는 필요 없다는 반증)로 기록한다.

## 10.5 결과

2026-12-11, Windows x64(Intel Core i5-13600KF), LLVM 22.1.8, `python Tools/JoltPrecision/run.py --runs 7`(질의는 한 실행에 10번 되풀이). 시간은 7회 중앙값이다. 첫 시도(1회, 질의 되풀이 없음)는 질의 비율이 1.44로 나왔으나 찬 캐시 잡음이었고, 되풀이·중앙값으로 아래 값에 수렴했다.

| 측정 | float | double | 비율 |
|---|---|---|---|
| `pile` step(ms) | 1.0272 | 1.0672 | 1.039 |
| ray 한 번(us) | 0.2035 | 0.2228 | 1.095 |
| 구 sweep 한 번(us) | 0.8771 | 0.8784 | 1.002 |

두 build의 질의 hit 수는 같았다(ray 10,000, sweep 2,000).

`stack`(상자 8개 탑, 600 step 뒤 d = 0 결과와의 최대 위치 차 — 모두 잠듦, 최대 속도 0):

| d | float | double |
|---|---|---|
| 1 km | 1.3 mm | 0 |
| 10 km | 9.9 mm | 0 |
| 50 km | 14.3 mm | 0 |
| 100 km | 14.3 mm | 0 |

- float는 1 km에서 이미 mm 단위로 어긋나고 10 km에서 1 cm 가까이 된다(접촉 풀이가 위치 반올림 단위 d·2^-23을 쌓는다). region 없이 float로는 열린 월드를 다루지 못한다는 16.5절의 전제가 맞다.
- double은 d와 무관하게 d = 0과 bit 단위로 같다(위치 차를 double로 뺀 값이 0).
- 판정(10.4절): step 비율 1.039, 질의 비율 1.095로 둘 다 1.20 이하 — **double 채택**. PH11b는 10.6절 double 전환이다.

## 10.6 전환(PH11b — 완료)

double 채택(10.5절)에 따라 2026-12-11에 다음을 했다.

- `ThirdParty.json` `defines`·`consumerDefines`에 `JPH_DOUBLE_PRECISION`(버전 ID 기능 bit — `VerifyJoltVersionID`가 소비자와 라이브러리가 같은지 본다). 어댑터 경계 10.2절 표를 고친다.
- 어댑터: 위치 변환(`ToJoltPosition`·`FromJoltPosition`)은 이미 `RVec3`다. `JoltPhysicsScene`의 지역 원점 `origin_`은 0으로 두고 지운다(double이면 필요 없다 — 16.5절 "client 원점 이동은 없앤다"). 접촉 통지·질의 결과의 base offset(`ContactManifold::mBaseOffset`, `CollideShapeResult` 기준점)을 `RVec3`로 더해 월드 위치를 만든다. `RVec3`·`Vec3`이 섞여 컴파일이 깨지는 곳을 고친다.
- 시험: PA09(큰 월드 — 7.1.2절)에 10 km·100 km 위치 body의 resting 상자·ray hit 위치 오차(mm 이하) 시험을 더한다. 바뀐 범위(Physics 전체·World·SkeletalPhysics) 시험.
- 계획 16.5절 개정 요청(7.4절): 기본안을 double 위치 build로, client 원점 이동 없음, 서버 다중 system 분할은 별도 판단.

결과:

- `ThirdParty.json` 정의·소비자 정의에 `JPH_DOUBLE_PRECISION`을 더했고, 어댑터 경계를 개정 10으로 고쳤다(6절·10.2절).
- `ToJoltPosition`·`FromJoltPosition`은 원점 인자 없이 double 성분을 그대로 옮긴다(이전에는 float `Vec3`를 거쳐 반올림했다). `JoltPhysicsScene::origin_`과 모든 호출의 원점 인자를 지웠다. 접촉점·질의 결과는 이미 `RVec3` base offset을 더해 월드 위치를 만들고 있어 바꿀 곳이 없었다(컴파일 오류 0).
- 측정 도구의 float build는 manifest 정의에서 `JPH_DOUBLE_PRECISION`을 빼고 만든다.
- 시험: PA09 `PhysicsAdapter_StackRestsSameFarAway`(10 km·100 km 상자 탑이 원점과 1 mm 안, 옆 ray가 바닥 윗면을 0.1 mm 안). 지역 원점 인자를 쓰던 PA03·PA06 시험은 먼 절대 위치로 바꿨다.
- double에서 드러난 시험 가정 둘을 고쳤다(제품 동작 변경 아님):
  - `Physics_ConstraintRadialLimitBreaks`: 한계는 넘었을 때만 켜지므로(Jolt 축 한계와 같다) 위치 반올림으로 한계 바로 안에 든 스텝은 힘 0, 다음 스텝은 두 스텝치 운동량(하중의 약 두 배 — 2를 조금 넘는다)이다. 견디는 문턱 2배가 이 값에 걸려 끊겼다 — 3배로 올렸다. 3배가 다른 회귀를 가리지 않게 스텝마다 견디는 쪽 힘이 하중의 두 배(허용 5%)를 넘지 않는지도 본다(PH10 리뷰 반영). 사용자 쪽 주의는 8.7절.
  - `PhysicsMaterial_ContactRestitutionCombine`: 튀는 비의 분모를 마지막 아래 속도로 덮어, 반발 0 구가 닿은 뒤 남은 1e-7 cm/s 수준 아래 속도가 분모가 되었다 — 가장 빠른 낙하 속도로 바꿨다.
- 바뀐 범위 시험: Physics 578·SkeletalPhysics 179·World 383·StaticMesh 88·SkinnedMesh 38 통과.

(float 유지였다면 이 절에 client region 원점 이동을 설계했을 것이다 — 측정 결과 필요 없다.)
