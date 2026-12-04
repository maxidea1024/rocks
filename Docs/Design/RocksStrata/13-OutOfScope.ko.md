## 13. 범위 밖과 열린 항목

### 13.1 범위 밖

- 에디터 기능의 상세 설계: Transaction 기록 형식(ST4a), Inspector(ST6a), viewport·gizmo·picking(ST9), Tryout(ST10a). 각 단계 착수 때 이 폴더에 장으로 더한다.
- 편집 명령의 외부 전달(자동화·원격 도구용 RPC, 전체 계획 22.1절). 명령 schema는 ST4d가 만들고 전달 계층은 뒤에 정한다.
- 제작 템플릿과 카탈로그(전체 계획 22.3–22.5절), source control 연동, 여러 사용자 동시 편집.
- 핫 리로드·Live Coding(모듈 로더 범위 밖 항목), 콘솔 명령 `Module Load/Unload/Reload`.
- Linux용 Strata(전체 계획 2.5절이 자동 확정하지 않는다고 적었다).
- Rocks Lens 프로그램 자체. 이 문서는 Lens가 `ToolElements`를 쓴다는 것만 전제한다.
- 에셋 편집기 각각의 설계(ST12). 도메인 문서가 정한다.
- 레벨 패키지 형식, World 객체의 안정 ID, 컴포넌트 필드 setter의 설계. Strata의 선행이지만 엔진 런타임·에셋 문서가 정한다(8.5절).

### 13.2 열린 항목

| ID | 항목 | 정할 시점 |
|---|---|---|
| SO1 | 5.3절 감사 항목(명령 모델, 숫자·벡터 입력, 열 머리, 검색 상자 등)의 최종 위치 | ST2a |
| SO2 | 이름·값 격자의 겉모습(행·범주·열 나눔)을 `ToolElements`에 두고 `Inspector`가 Object 연결만 맡을지, 전부 `Inspector`에 둘지. 기본값은 앞쪽이다(Lens의 설정·CVar 화면이 같은 격자를 쓸 수 있다) | UI 툴킷 UW4d3 설계 때 |
| SO3 | Editor 타깃의 CI 범위(구성·플랫폼)와 빌드 시간 예산 | ST3e |
| SO4 | Modular에서 그래픽 backend·UiRender·셰이더 호스트가 문제없이 도는지(SP-B2). 문제가 있으면 ST3을 Monolithic Editor로 먼저 띄우고 ST7 전에 Modular로 바꾸는 길을 빌드 타깃 문서와 정한다 | ST3a |
| SO5 | `Engine/Content/Editor`의 마운트·쿠킹 제외 규칙과 `ToolElements` 자원 위치 | ST3e |
| SO6 | 에디터 설정 파일 이름과 키, 사용자 층 저장 위치 | ST5 |
| SO7 | 선택을 Transaction에 기록할지(UE는 기록한다) | ST4a |
| SO8 | 도구 스타일 형식(`DockTabStyle` 등)을 `ToolElements`로 옮기기 위한 `StyleSet` 형식 확장 장치(SP-UI11) | UI 세션과, ST2 뒤 |
| SO9 | `HostKind`에 `Editor`를 더할지. 시작 화면 4장(더하지 않음, `SplashKind`로 구분)과 빌드 타깃 3.1절(더함)이 어긋난다 | 앱 정보·명령줄 구현 때 |
| SO10 | 에디터 화면 문자열의 지역화 표·키 배치(SP-AP4) — 키·표는 ST3c에서 정함(16.13절). 남은 것: 번역 catalog 파일·culture 설정·실행 중 언어 바꾸기·원문 모으기 도구 | ST3c(키·표), 나머지는 지역화 단계 |
| SO11 | Editor 그룹 모듈의 기본 시작 단계를 `PostEngineInit`으로 둘지, 모듈마다 명시할지 | ST1c |
| SO12 | World 쪽 선행 셋(SP-AS2 레벨 패키지, SP-WD1 객체 안정 ID, SP-WD2 필드 편집 경로)을 맡을 세션과 문서 | ST0b |
