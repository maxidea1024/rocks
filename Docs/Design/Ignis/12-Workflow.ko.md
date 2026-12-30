# Ignis — 12. 작업 흐름

[목차](README.ko.md)

## 12. 작업 흐름

### 12.1 에디터(Strata)

- **명령**: Build 메뉴 → Build Lighting(품질 선택: Preview·Medium·High·Production, 7.7절), Build Lighting Only Selected Levels(Levels 패널에서 고른 Level). 툴바 Build 버튼의 하위 메뉴에도 둔다(UE 메뉴 자리 그대로 — `LevelEditorMenu`의 Build 메뉴). 단축키 없음(UE와 같다).
- **고른 Level만 굽기**: UE와 같이 고른 Level의 primitive만 라이트맵을 받고, 고르지 않은 Level의 기하·광원은 가림·빛으로 그대로 참여한다. 고르지 않은 Level의 기존 결과는 바꾸지 않는다(UE `ED/StaticLightingSystem/StaticLightingSystem.cpp:635–648, 1299–1374`). 볼륨 라이트맵은 고른 Level 몫 벽돌만 다시 만들고 주 Level을 고르지 않았으면 색인을 바꾸지 않는다(9.5.2절).
- **비동기**: 추출이 끝난 뒤의 굽기는 에디터를 막지 않는다. ProgressHub의 `Background` 작업으로 단계·진행률·남은 시간 추정과 취소 단추를 보인다(진행 보고 9.4절). `PendingWorkRegistry`에는 등록하지 않는다. 쿠킹과 종료가 굽기를 기다리면 안 되기 때문이다(14.16.7절). UE도 굽기 중 편집을 막지 않고 알림에 Cancel을 둔다(2.1절).
- **굽기 중 편집**: IG-V 전에는 추출한 때의 장면을 끝까지 굽는다. 그 뒤에 바뀐 물체는 항목 지문이 달라 "다시 구워야 함"이 된다(14.16.4절). IG-V부터 에디터 굽기는 GPU Lightmass와 같이 편집을 따라간다. 입력이 바뀌면 새 revision으로 처음부터 다시 쌓는다(12.7절). 게시되는 것은 마지막 revision의 완전한 결과뿐이다.
- **완료**: 게시 뒤 렌더러가 새 데이터를 다음 프레임에 쓴다. 메시지 로그에 진단(오류·경고·정보)을 객체 링크와 함께 남긴다(겹친 UV, 해상도 상한 초과, Stationary 채널 넘침, 미지원 머티리얼 등).
- **진행 중 미리보기(IG-V)**: 결과가 tile 단위로 쌓이는 대로 viewport에 보이고, 보이는 것을 먼저 굽는다(12.7절).

### 12.2 headless(`bake-lighting`)

```
Commandlet bake-lighting --project=<폴더> --level=<레벨 경로>[,<레벨 경로>...] [--only-levels=<레벨 경로>,...]
    [--quality=Preview|Medium|High|Production] [--backend=Auto|Cpu|Gpu]
    [--out-only=<폴더>] [--seed=<정수>] [--no-denoise] [--if-stale] [--keep-intermediate]
    [--threads=<수>] [--memory-budget-mib=<수>] [--wait=<ms>] [--progress=jsonl | --no-progress]
```

- `--level`의 첫 레벨이 주 Level이고 나머지는 그 World에 단독 편입한다(에디터에서 연 상태와 같다). 완전히 열리지 않은 레벨은 굽지 않는다(14.16.5절). `--only-levels`는 Build Lighting Only Selected Levels와 같다.
- 에디터와 같은 검사·추출·배치·머티리얼 굽기·worker·게시 코드를 쓴다(계획 14.10절 "같은 validator·scene snapshot·seed·작업 manifest" — manifest 몫은 단위 파일 헤더가 한다, 14.10.12절).
- `--out-only`는 게시하지 않고 결과 파일만 쓴다(CI 대조용). 종료 코드: 0 성공(이미 최신인 것 포함), 1 잘못된 인자나 검사 오류, 2 계산 실패, 3 게시 실패, 130 취소. 옵션의 뜻은 14.16.5절이다.
- 진행은 콘솔 줄(`ConsoleProgressReporter`)과 `--progress=jsonl` 기계 판독 줄로 낸다(진행 보고 9.5절의 공용 인자).

### 12.3 중단·재개

- 취소하면 worker가 진행 중인 작업 단위를 버리고, 끝난 단위는 파일로 남긴 채 끝난다(3.4절).
- 같은 레벨을 다시 구우면, `BakeScene` revision·백엔드·판·목표 표본 수가 단위 파일과 같을 때 그 단위를 이어 쓴다. 다른 단위는 다시 계산한다(이유를 IGN025 Info로 남긴다).
- 결과 폴더는 `<Project>/Intermediate/Ignis/<레벨 ID>/<revision>/`이다. 게시가 끝나면 지운다. 새 굽기는 같은 레벨의 다른 revision 폴더를 시작할 때 지운다. 재개는 늘 하므로 고르는 옵션이 없다. 두 프로세스가 같은 레벨을 함께 굽지 못하게 `<레벨 ID>` 폴더의 잠금을 쥔다(14.16.4절).

### 12.4 원자 게시

1. worker 결과 파일의 checksum을 다시 계산해 worker가 적은 값과 대조한다(다르면 IGN018).
2. 결과로 `LevelLightingData` 에셋 내용을 만든다(텍스처 원본·볼륨 데이터·인스턴스 표·광원 채널 표, 9장).
3. 에셋 저장은 임시 파일에 쓰고 rename으로 바꾼다(에셋 시스템 저장 규칙). 실패하면 이전 에셋이 그대로다. 텍스처는 새 이름으로 먼저 쓰고 `LevelLightingData` 파일을 바꾸는 순간을 확정으로 삼는다(14.16.2절). 게시는 저장까지다. UE는 바뀐 상태로 두고 사용자가 저장한다(IGD101).
4. 편집 World에 적용한다: `World::SetLevelLightingData`가 등록부에 알리고, 등록부가 옛 자료를 내린 뒤 새 자료를 읽는다(14.16.3절). 게임 스레드에서 굽기 세션의 `Update`가 한 번에 한다.
5. 계획 14.10절 "예산 부족·취소·worker crash 뒤 부분 결과를 성공 asset으로 게시하지 않는다"는 1–3의 순서로 지킨다. 부분 결과(일부 작업 단위만 끝남)는 미리보기 외에는 쓰지 않는다.

### 12.5 stale 표시

- stale 판정은 **입력 지문** 둘로 한다(정의는 11.3.1·14.9.10절). 항목 지문은 싸서 그리면서 늘 비교한다. 레벨 지문은 머티리얼 번역까지 필요하므로 Build를 누를 때와 `bake-lighting`이 확인할 때 표면 평가 없는 추출로 계산한다. 구울 때와 열린 Level 집합이 다르면 레벨 지문은 비교하지 않는다.
- 게시된 결과는 굽기 때의 지문을 갖는다. 다르면 viewport 왼쪽 위에 "LIGHTING NEEDS TO BE REBUILT (N unbuilt objects)"를 표시한다(UE와 같은 자리·문구 — 2.1절, 하나면 "1 unbuilt object"). N은 11.3절에서 유효하지 않은 primitive·광원 수다. 머티리얼·하늘·설정만 바뀌면 UE처럼 이 문구를 띄우지 않고, 레벨 지문을 확인하는 자리(Build 메뉴 결과·`bake-lighting`)에서 다시 구워야 하는 Level로 알린다.
- Static 메시를 옮기거나 바꾸면 그 인스턴스는 stale이고, 렌더러는 그 인스턴스의 라이트맵을 쓰지 않고 볼륨 라이트맵으로 낮춘다(11.3·11.4절). 이전 라이트맵을 정상처럼 쓰지 않는다(계획 14.10절).
- **다시 굽기 영향 범위**(계획 14.10절 "재베이크 영향 dependency"): 바뀐 입력에서 영향받는 항목을 계산한다 — 바뀐 primitive 자신, 바뀐 광원을 관련 광원으로 가진 primitive(9.6절 목록), 바뀐 Static 광원을 포함한 볼륨 라이트맵, 레벨 지문만 다르면(머티리얼·설정·하늘) 그 Level 전체. 항목으로 가려지는 집합이 stale 수 N, 메시지 로그의 "영향받는 객체" 목록(객체 링크), Build Lighting Only Selected Levels의 Level 제안이 된다. 굽기 자체는 고른 Level 전체를 다시 계산한다 — 간접광이 장면 전체에 걸치기 때문이다(UE와 같다).

### 12.6 시각화

| 보기 | 내용 | UE 대응 |
| --- | --- | --- |
| Lightmap Density | texel 밀도 색(이상값 기준 `idealLightmapDensity`) + 격자 | `LightMapDensityShader.usf`(엔진 셰이더 A20) |
| Lighting Only·Detail Lighting | 라이트맵 결과만 | 같은 이름 view mode |
| Lightmap UV 겹침 | chart 겹침·여백 부족 texel을 빨강으로(14.19.7절) | 메시 에디터 UV 보기 |
| Texel 유효성 | 뒷면 hit 비율로 무효 texel 표시(7.7절) | GPU Lightmass "Visualize irradiance cache"는 다름 — Rocks 추가 |
| Volume Lightmap | 볼륨 표본점 구와 SH 색 | `VisualizeVolumetricLightmap.usf` |
| Stationary 채널 | 광원별 채널 번호와 넘침 광원 | UE "Stationary Light Overlap" view mode |
| 진행 | 남은 작업 단위 수·현재 단계·예상 시간 | 알림 |
| 미리보기 진행 막대 | tile마다 표본 진행 비율(12.7절) | GPU Lightmass `bShowProgressBars` |

view mode 자리는 렌더러 RN6 view mode 표(Renderer 42장)에 행을 더한다(14.3절 다른 문서 개정).

### 12.7 진행 중 미리보기(progressive, IG-V)

계획 14.10절 "progressive preview와 최종 품질을 구분"을 따른다. GPU Lightmass의 대화형 굽기(2.2절)와 같은 동작을 두 백엔드 모두에서 낸다(결정 IGD21).

- **보이는 방식**: worker는 tile의 누적 표본 수가 1, 2, 4, …(2의 거듭제곱)에 처음 닿은 구간이 끝날 때와 다 쌓였을 때 그 tile의 스냅샷을 낸다. 그래서 viewport에서 잡음이 점점 줄어드는 그림이 보인다. 스냅샷은 tile마다 많아야 log2(목표 표본 수) + 1개다.
- **전달**: 스냅샷은 `<결과 폴더>/preview/<단위 ID>.tile`에 임시 파일 + rename으로 쓰고, 진행 JSONL 확장 사건 `ignis.previewTile`(단위 ID, 표본 수, 경로)로 알린다(3.6절). 에디터의 `IgnisPreviewReceiver`가 읽어 미리보기 텍스처를 고친다. 이미 있는 자식 프로세스 경계(파일 + JSONL)를 쓰고, tile 스냅샷(64² texel × 항)은 파일로 충분해 공유 메모리를 새로 만들지 않는다.
- **표시**: 미리보기는 저장하지 않는 등록부 층이다(11.2절). 할당마다 첫 스냅샷이 오기 전에는 그 primitive가 이전 상태(유효한 게시 결과 또는 미구움 정책)를 그대로 쓰고, 첫 스냅샷부터 미리보기 텍스처를 쓴다. 미리보기 텍스처는 할당마다 한 장이다. 9.1절 HQ 인코딩을 고정 범위 scale·add(LogL −16…16)로 해서 tile 단위로만 고친다(할당 전체를 다시 인코딩하지 않음). 렌더러는 최종 결과와 같은 정책·셰이더로 그린다(새 퍼뮤테이션 없음).
  - Stationary 그림자는 할당 하나가 작업 단위다(14.11.4절). 저해상도 가시성(7.5절 1단계)이 끝나면 할당 전체를 반그림자 폭 1로 보여 주고, 거리장이 끝나면 바꾼다.
  - 볼륨 라이트맵은 벽돌 묶음이 다 쌓일 때 바꾼다.
- **진행 막대**: `showProgressBars`(기본 참, UE `bShowProgressBars`)면 tile 아래쪽에 표본 진행 비율만큼 초록 막대를 미리보기 텍스처에만 그린다. 최종 결과에는 들어가지 않는다.
- **보이는 것 먼저**: 에디터는 활성 viewport에서 보이는 primitive(렌더러 가시성 결과)의 할당을 화면 크기 내림차순으로 모아 control 확장 명령 `ignis.priority`로 보낸다. 카메라가 움직이면 다시 보낸다. worker는 그 할당의 작업 단위를 먼저, 나머지를 ID 순으로 돈다. 순서는 결과를 바꾸지 않는다(3.4·3.5절).
- **viewport 부하**: viewport가 Realtime이면 `realtimeWorkloadFactor`(기본 1, UE `TilePassesInSlowMode`), 아니면 `nonRealtimeWorkloadFactor`(기본 8, UE `TilePassesInFullSpeedMode`)만큼 GPU 백엔드가 한 번에 tile pass를 돈다. 에디터가 `ignis.viewportRealtime`으로 알린다. CPU 백엔드는 worker 프로세스 우선순위를 보통보다 낮게 두어 에디터 반응을 지킨다. 부하 설정은 결과를 바꾸지 않는다(구간 분할 규칙 — 8.3.2절).
- **굽기 중 편집**: 입력이 바뀌면(12.5절 지문 입력과 같은 변경 알림) 에디터는 편집이 멈춘 뒤(마지막 변경 뒤 0.5 초 — 끌기 중 반복 재시작을 막음) 검사·추출·배치·머티리얼 굽기를 다시 해 새 `BakeScene` revision을 만들고 `ignis.restart`로 보낸다. 바뀌지 않은 머티리얼 표면 데이터·라이트맵 UV는 캐시(6.4·5.3절)를 다시 쓴다. worker는 누적을 모두 버리고 새 revision으로 처음부터 쌓는다(UE `BumpRevision`과 같다 — 2.2절). 화면은 새 스냅샷이 올 때까지 앞 미리보기를 유지한다. 시험은 시간 대신 명시 flush 명령으로 재시작을 일으킨다.
- **최종과의 관계**: 미리보기는 최종 결과를 바꾸지 않는다. 미리보기를 켠 굽기, 우선순위를 바꾼 굽기, 중간에 재시작한 뒤 끝난 굽기는 마지막 revision을 처음부터 한 번에 구운 것과 checksum이 같다(13.11절). denoise는 `DuringInteractivePreview`일 때만 tile마다 걸린다(10.3절).
- **headless**: 미리보기를 내지 않는다(`ignis.previewTile` 사건·스냅샷 파일 없음).
- **`BakeWhatYouSee`**(보이는 가상 텍스처 tile만 굽고 Save로 저장): 가상 텍스처 feedback이 기반이라 가상 텍스처 라이트맵과 함께 단계로 더한다(1.3절).
