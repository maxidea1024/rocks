## 14. 개정 기록

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-02 | 첫 초안. 사용자 요청: "에디터를 만들기 위한 스펙을 작성하고 폴더 구조부터 잡을 수 있게 계획을 세운다", "필요 선행 작업·진행 가능 작업으로 분류해 마일스톤을 수립한다". 조사 셋(런타임 Ui 모듈의 도구 성격 코드 목록, 빌드 도구의 Editor 준비 상태, UE 5.8.4 에디터 폴더·모듈 구성)을 바탕으로 폴더 구조(3장), 모듈(4장), UI 부품 경계(5장), 타깃·부트(6장), 선행 작업(8장), 마일스톤 ST0–ST12(9장), 결정 STD1–STD15(10장)를 정했다 |
| 2 | 2026-12-02 | 제품 이름을 Rocks Studio에서 Rocks Strata로 바꿨다(사용자 결정). 문서 폴더를 `Docs/Design/RocksStrata/`로 옮기고 저장소 전체 표기를 고쳤다(12.1절). 교차 검증 결과를 반영했다(14.1절): 스타일 형식은 `UiCore`에 남김, 도구 스타일 집합은 `ToolElements`, `EditorBackend` 금지 대상 정정, 모듈 적재를 `DynamicModules`로, Editor 그룹 시작 단계, `EditorTests` 구성, World 쪽 선행 셋 추가와 ST4·ST8·ST9 재분류, STD16(에셋 편집기 이름) |

### 14.1 교차 검증(개정 1 → 2)

리뷰어 1명이 초안을 코드·기존 스펙과 대조했다. 필수 8건, 권장 5건, 참고 4건이다.

| 번호 | 지적 | 조치 |
|---|---|---|
| 필수 1 | 작업 트리의 이름은 Strata인데 문서는 Studio다 | 문서·폴더·타깃·실행 파일 이름을 Strata로 맞춤(개정 2) |
| 필수 2 | `StyleSet`이 형식마다 칸이 박힌 닫힌 구조라 스타일 형식을 옮기는 것은 동작 불변 이동이 아니다 | 스타일 형식은 `UiCore`에 남긴다(5.3절). 형식 확장 장치를 SP-UI11·SO8로 올림 |
| 필수 3 | `ScreenColorService`·`ColorWheelImage`·`Checkerboard`·`ColorPickerMath`는 남는 쪽(`Application`·`UiRender`·`ColorBlock`)이 쓴다 | Runtime 잔류로 확정(5.3절 "남는 쪽이 써서 남긴다") |
| 필수 4 | 에디터 스타일 집합을 `EditorFramework`로 옮기면 UiDemo가 쓸 수 없다(Editor 모듈을 링크하지 못한다) | 도구 스타일 집합의 등록은 `ToolElements`. `EditorFramework`에는 Strata 전용 추가분만(5.3절, ST2c·ST3c) |
| 필수 5 | `EditorBackend`는 `WorldIntegration` → `RenderBase` → `Graphics`로 Graphics에 닿는다 | 금지 대상을 Ui*·UiRender·PlatformWindow·그래픽 backend 모듈로 좁히고 "장치를 만들지 않는다"로 정정(STD7, 4.2·4.3절) |
| 필수 6 | 모듈 표 행은 실행 파일의 링크 폐포와 `DynamicModules`에서만 나온다. Engine 계층 기본 시작 단계 `PreDefault`는 "그래픽 장치 뒤 시작"과 어긋난다 | 에디터 모듈을 호스트의 `DynamicModules`로 적고(6.1절), Editor 그룹 모듈의 시작 단계를 명시(6.3절, SO11) |
| 필수 7 | "가능"으로 분류한 단계의 숨은 선행: 레벨 패키지 없음, `SceneComponent` 필드가 `ReadOnly`이고 setter가 없음, World 객체의 영속 안정 ID 없음, `HostKind` 미구현 | SP-AS2·SP-WD1·SP-WD2를 더하고 ST4c·d·e(World 문서)·ST9a를 대기로 옮김. ST3은 `HostKind`에 기대지 않게 고침(8·9장, 6.3절) |
| 필수 8 | `HostKind::Editor`에 대해 시작 화면 4장과 빌드 타깃 3.1절이 어긋난다 | 이 문서는 정하지 않고 SO9와 12.2절에 올림 |
| 권장 9 | 고칠 곳 목록에 정책 세 곳(`UiElementCasts`·`UiRenderBoundary`·`ApiMacros`)과 시험 include 루트가 빠졌다. `ActionButton`·`NoticeBox`가 private 헤더를 쓴다 | 5.3·5.4절에 추가 |
| 권장 10 | `EditorTests`가 하위 층 시험을 포함하면 `BuildInfoTests`가 실패하고, Monolithic이라 에디터 조합을 한 번 더 컴파일한다 | Editor 그룹 시험만 모으게 하고 비용을 적음(6.4절, 1.3절) |
| 권장 11 | 12장에 빠진 개정: UI 툴킷 2장 `EditorFramework` 책임, 6장 메뉴 문장, 26장 견본, `EditorMaterial` 이름, 시작 화면 4장 | 12.2절에 추가. 에셋 편집기 이름은 기존 문서를 따라 `Editor<종류>`로 정함(STD16) |
| 권장 12 | 빠진 주제: 에디터 문자열 지역화, 자동 저장·journal 복구, 쿠킹 호출 방식, 레벨 스크립트 명령, macOS 자체 제목줄 창 Unsupported | 지역화는 4.3절·SP-AP4·SO10, 자동 저장은 ST4a·ST4e·ST5f, 쿠킹 호출은 ST11, 레벨 스크립트 명령은 ST12 `EditorScript`·SP-SK1, macOS는 SP-B6 |
| 권장 13 | 임포트·재임포트는 `AssetService`에 연산이 있어 지금 가능하다 | ST8c를 가능으로(진행 표시만 대기) |
| 참고 14 | 6장 구성은 빌드 도구에서 가능하다. 호스트 소스는 알림과 함께 `Rocks` 프로젝트로 간다. 선행 타깃은 Modular에서 된다 | 6.1절에 근거 추가 |
| 참고 15 | 호스트 모듈 이름은 모듈 로더 3.14절이 이미 정했다(실행 파일 모듈 자신) | SO8을 지우고 6.1절에 반영 |
| 참고 16 | `Application`은 `DockManager`·`MenuBar`를 모르고 `UiWidget`에 색 선택·독 래퍼가 없다. 이동 대상 include 221건 중 남는 쪽 것은 필수 2·3·4뿐이다 | 5.3절 머리말에 적음 |
| 참고 17 | 매크로 사용 건수가 다르다. `Engine/Config`는 `.json`이다 | 건수를 지우고 설정 파일 확장자를 고침(1.1절, 3.1절) |

8장의 상태 값도 이 검증에서 코드로 확인한 것으로 채웠다(SP-B2, SP-RF3, SP-RF4, SP-UI9, SP-UI10, SP-AS1, SP-AS2, SP-WD1–SP-WD3, SP-AP1).
