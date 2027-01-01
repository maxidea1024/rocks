## 8. 다른 문서 개정과 개정 이력

### 8.1 다른 문서 개정(구현 때 먼저 적는다)

- [리플렉션 기반](../ReflectionFoundations.ko.md) 118행 "탐색은 빌드마다 한다 … 필요해지면 캐시"를 2장(메타 단계 증분)으로 바꾼다. [리플렉션 생성 소스](../ReflectionGeneratedSources.ko.md) 6.3절(메타 생성 실행)에 모듈 판정·병렬·inventory 게시를 적는다(MI1–MI3).
- [셰이더 시스템](../ShaderSystem/README.ko.md) 16.2절(셰이더 파라미터 생성): `shader-parameters:<모듈>` 판정(MI2).
- [유니티 빌드·PCH](../UnityBuildPch.ko.md): 4.1절 선언 입력 key에서 헤더 이름 목록을 빼고 정밀 include 검증을 더한다(SCS1). 7.1절 작업 파일 집합의 병합 규칙(1.6절). 8.7절 도구 빌드 ID 정규화에 3.4.1절 인자. 그 문서는 이미 500줄을 넘으므로 개정 때 장별 폴더로 나눈다.
- [빌드 타깃](../BuildTargets/README.ko.md) 3.2절: 서드파티에 타깃 매크로를 넘기지 않는 안(1.7절, 선택 — 정책 검사 "서드파티 원본·`Rocks.patch`에서 `ROCKS_WITH_*` 사용 금지"와 함께).
- `Programs/Rocks.Build/README.ko.md`: 저장소 설정·보고 항목, 메타 단계 기록 파일.
- `.github/workflows/foundation.yml`(빌드를 부르는 모든 작업 흐름): `ROCKS_COMPILE_STORE=off`, `ROCKS_META_INCREMENTAL` 값 명시(3.8절).

### 8.2 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-11-28 | 첫 초안. 출력 폴더 301개·빌드 로그·coordinator의 wt-ut5 측정(Sandbox 증분 523초)으로 원인 넷을 찾았다(1장). 1순위 메타 단계 증분(BR1–BR8, MI0–MI4), 2순위 공유 compile 결과 저장소(BR9–BR24, SCS1–SCS6). 다른 세션 요구(물리·텍스처·메시·UI·머티리얼)를 4장에 대조했다 |
| 2 | 2026-11-28 | 교차 검증 반영. B1(다시 생성한 의존 모듈은 stage와 대조, T5-2 기대 정정), B2(입력 메모 하나·메타 단계 안정 검사·도구 디렉터리 포함), B3(저장소 게시는 빌드 끝 안정 검사 뒤 대기 목록에서, 게시 직전 재해시). I1 도구 ID(디렉터리 전체·런타임 판·SDK 경로·게시 위치·clang-format 전달), I2 clang wrapper·depfile 강제·제외 규칙(T6), I3 열거·존재 확인 기록, I4 이름 목록 방식 조건 확대·모든 파일 이름 inventory·대소문자·reparse·모든 후보, I5 PCH 탐색 목록(BR29), I6 inventory 정규화·도구 경로 독립(BR30), I7 시험 하네스·CI·TimeProvider(3.8절), I8 증분 정리·dedupe 시각 갱신, I9 MI0 내용·shadow mode(BR25)·단계 순서, I10 DAG 간선·실패 보고·메모리 상한. M1 UE 근거 정정(link cache·`validateCacheWritesOutput`·UHT 모듈별 기록), M2 `meta-ids`를 `meta`에 합침, `--check`·`OutputInvocationLock` 전제, stdout 정규화, 전체 재컴파일 한 번으로 묶음, up to date 줄의 형식 수, 의존 기록 위치, prefix map 우선순위(T2-3)·Coverage `-fcoverage-compilation-dir` |
| 3 | 2026-11-28 | MI0·MI1(shadow)·MI2 구현 반영: 기록 위치를 `meta-cache.json` 하나로, 인자의 stage 경로는 모두 `<STAGE>`, 실패한 clang 실행도 depfile 필수(실측), 셰이더 파라미터 key에서 clang-format 제외, 이번 단계가 나중에 쓰는 출력(셰이더 파라미터 루트)은 판정·안정 검사에서 뺌. MI0 측정(2.12절)과 shadow 확인(2.13절 — 불일치 0, 무관한 `.cpp` 수정에서 28/28 would-hit) |
| 4 | 2026-12-01 | MI `on` 기본 전환(BR25 — 사용자 지시, shadow 불일치 0): hit 모듈은 게시본을 stage로 복사해 인자·key를 shadow와 같게 두고 MetaCompiler·`ids verify`·게시·새 기록을 건너뛴다, `meta-ids-set`·셰이더 파라미터도 hit면 건너뛴다, 요약 줄·보고의 `skipped`, 통합 시험(2.7절 "on 구현"). 설치 SDK 루트 아래 의존은 임시 디렉터리여도 정당한 입력. MI3·MI4의 세부는 [MetaCompiler 속도 개선 계획](../MetaCompilerSpeed.ko.md)으로 분리(2.9·2.10절). |
| 5 | 2026-12-04 | 9장 추가: no-op 빌드 측정(할당 6.9 → 3.4GB, Cli 32 → 24초), OS 호출·중복 판정 줄이기(9.2, BT-A1), UE `TargetMakefile` 대응 계획 기록(9.3, BT-P1·P2), 빌드 증거 스냅샷을 `test`·CI로(9.4, BT-P3), 결정 BR31–BR33 |
| 6 | 2026-12-31 | 10장 추가: 정밀 include 검증(SCS1)을 공유 저장소보다 먼저, 지역 증분에만 넣는다. 실제 기록 2,647개로 3.3.3절을 확인하고 고쳤다(이미 겹치는 이름, include 스택의 이름, 툴체인 이름, 의존 기록 형식 유지와 옛 기록 이전). 결정 BR34–BR37, SCS1 단계와 시험 갱신 |
| 7 | 2027-01-01 | 9.4절: 소스 스냅샷을 나란히 읽고, 같은 폴더를 두 번 훑지 않고, 루트 아래의 다른 작업 사본을 세지 않는다. 결정 BR38 |
| 8 | 2027-01-01 | 9.4절: 메타 배치가 헤더를 미리 나란히 읽고, 도구를 최적화해서 짓고, BuildInfo가 같은 인자를 한 번만 바꾼다. 부르기 직전에 저장한 파일을 액션 중의 변경으로 보지 않는다. 결정 BR39 |
| 9 | 2027-01-01 | 정밀 include 검증(SCS1)의 기본을 `on`으로 바꿈(BR37 — shadow의 불일치 0). 새 판정으로 다시 쓴 기록도 컴파일한 때의 `Key`를 지키게 고침: 되돌린 첫 빌드가 낡은 것을 다시 컴파일한다(10.5절, 10.6절) |
| 10 | 2027-01-01 | 9.7절 추가: 컴파일이 없는 빌드를 구간별로 다시 재고(Commandlet Debug 67초), 액션 그래프와 `git status`를 되풀이하는 것을 찾아 다음 후보를 적음 |
| 11 | 2027-01-01 | 9.8절 추가: 빌드 정보의 정의 TU를 더할 때 그 모듈만 다시 계획하고, `git status`를 한 번 덜 부르고, 소스 훑기·메타 단계·`build-info`의 시간을 나눠 기록. 9.9절 추가: 함께 쓰는 인자의 글을 한 번만 만든다. 9.3절을 교차 검증해 고침: 규칙과 배치는 저장하지 않고, native 계획은 다시 잰 뒤 정한다 |
| 12 | 2027-01-02 | 사용자가 SCS2–SCS6을 승인. 3.4.1절을 탐침 결과로 고침(소스를 상대 경로로 넘김, 매핑 순서, PCH 이름). 3.2–3.6절을 구현(SCS3·SCS4)에 맞춰 고침: 저장소 자리, PCH의 정체, 방식, 정리. 결정 BR42–BR44 |
| 13 | 2027-01-02 | 3.7절을 구현(SCS5)에 맞춰 고침: 묶음 blob, 넣지 않는 조건, 도구에서 commit 번호와 경로를 뺌. 리뷰 반영: 출력 폴더 이름을 key에(BR45), 정리의 크기 어림, 옛 형식 판 지우기, 받은 액션의 글 출력. PoseBench 실측(5.3절) |
| 14 | 2027-01-02 | CI에서 저장소를 끄는 설정이 필요한 때를 정함(BR47): 기본값을 켤 때만. 3.5절의 옛 저장소 자리를 바로잡음 |
