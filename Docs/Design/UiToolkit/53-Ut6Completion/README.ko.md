## 53. UT6 판정과 완성(UH)

- 상태: 개정 19(2026-12-18) — 판정과 단계 계획, UH1 세부 설계(53.5절), UH1a1·UH1a2·UH1b1·UH1b2·UH1c1·UH1c2 구현, UH1c3 변환 함수 구현(UH1 끝), UH2 세부 설계(53.6절), UH2a 재생 틀·UH2b 트랙·UH2c 이벤트 트랙 구현(UH2 끝), UH3 세부 설계(53.7절). 세부 설계는 단계마다 시작 때 이 장에 절로 더한다.
  - 개정 1: UT5 구현(51장 UG1–UG6 — UG6c 측정은 다음 전체 빌드 멈춤 때)이 끝난 뒤 9장 UT6(완성)의 범위·완료 조건을 지금 코드·시험과 맞춰 본 판정이다. 바인딩·애니메이션·엔트리 목록·월드 Widget·cache는 기반이 있고 넓힐 것이 남았다. 서식 텍스트는 27장으로 대부분 통과다. 곡선·타임라인·코드 편집 Element와 접근성 OS 다리는 없다. 단계 UH1–UH10을 둔다. 전문 Designer는 Strata ST12로 넘긴다(53.3절 결정 1).
  - 개정 2(UH1 세부 설계 — 53.5절): 지금 단일 ViewModel·한 단계 결합을 UE MVVM 구조로 옮긴다 — 에셋 확장 자료 `ViewModelAssetData`와 인스턴스 확장 `WidgetViewModels`(UE `UMVVMViewClass`·`UMVVMView`), 정의 여럿과 생성 방식 6종(수동·인스턴스 생성·전역 모음·속성 경로·해석기·문맥), 방향 넷·실행 시점 넷(지연·매 프레임은 `Application` 배치 전 대기열 — 엔진 tick이 없는 UiWidget의 UE와 다른 점), 변환 함수·긴 경로·진단 코드. 통지 없는 소스는 UE와 달리 오류로 둔다(40.7절 규칙 유지, 5.5절 문장 고침). 컬렉션 → 목록은 UH3.
  - 개정 3(UH1a1 구현 — 53.5.1절 9항): UH1a를 UH1a1(확장 틀·수동·인스턴스 생성·위젯·자기 소스·옛 구조 이전)과 UH1a2(나머지 생성 방식 넷)로 나눈다. 확장 자료는 클래스마다 사슬을 모아 한 번 Compile해 값 자료(템플릿 확장)를 만들고, 수명 hook은 UE 순서(Destruct만 사용자 먼저), 결합은 Construct에서 실행한다(`Instantiate`의 외부 소스 인자를 없앤다). `Manual`만 늘 설정 가능하고 그 밖은 `settable`(UE `bCreateSetterFunction`)을 따른다.
  - 개정 4(UH1a2 구현 — 53.5.1절 10항): 나머지 생성 방식 넷을 연다. 전역 모음 `ViewModelCollection`(UserWidget `SetViewModelCollection` — outer 사슬의 가장 가까운 값, 게임은 UiWorld `GameViewModelCollection`이 viewport 화면에 준다 — 6항의 `Instantiate` 선택 인자를 이것으로 바꾼다), 속성 경로(객체 참조 단계를 따라 평가), 해석기(정의는 클래스, 인스턴스마다 객체 하나, Resolve·Release는 owner handle), 문맥(가장 가까운 조상의 같은 이름 소스, 조상 소스가 바뀌면 자손이 따라감). 모음 변화·조상 변화는 수동으로 설정한 정의를 바꾸지 않는다.
  - 개정 5(UH1b1 구현 — 53.5.2절 7항): UH1b를 UH1b1(OneWayToSource·재귀 막기·스레드 규칙)과 UH1b2(실행 시점·`Application` 대기열)로 나눈다. OneWayToSource는 Construct 때 실행하지 않고(UE는 → 대상 결합만 첫 실행) 대상 필드 통지를 소스 쓰기로 옮긴다. 구독 setter는 결합 방향마다 실행 중 마커로 감싸 재진입을 Warning 후 건너뛴다.
  - 개정 6(UH1b2 결정 — 53.5.2절 8항): 실행 시점 `ViewModelExecution`(기본 Auto — 구독 필드가 둘 이상이면 지연, UH1c 전까지는 늘 즉시)과 배치 전 대기열을 정한다. 대기열은 `Application`이 아니라 UiCore `UiHostServices::DeferUntilLayout`이다. `PrepareLayout` 시작에서 돌고, 도는 중 넣은 항목도 같은 배치에 돈다(UE 같은 프레임 규칙). Tick 결합은 프레임 시작 대기열을 거쳐 다음 배치에 다시 든다. 트리에 붙을 때 Rocks 확장 hook `OnHostAttached`가 처리를 다시 건다. 첫 실행은 실행 시점과 무관하게 바로 한다(UE와 같다).
  - 개정 7(UH1c1 — 53.5.3절 5항): UH1c를 UH1c1(진단 코드)·UH1c2(긴 소스 경로)·UH1c3(변환 함수)으로 나눈다. 결합 검사가 원인 코드를 함께 돌려주어 통지 없는 소스는 RUI1015 `ViewModelNotifyMissing`, 방향에 맞지 않는 대상 Notify·소스 쓰기는 RUI1016 `ViewModelBindingModeInvalid`가 된다(지금까지는 RUI1012). `validate --ui`·쿠킹은 코드를 그대로 쓴다.
  - 개정 8(UH1c2 설계 — 53.5.3절 6항): 결합에 객체 참조 단계 `sourcePath`(정적 배열 8칸)를 더한다. 중간 단계는 Notify 객체 참조이고, 통지가 오면 UE 동적 소스처럼 경로를 다시 평가해 구독을 새 끝 객체로 옮기고 결합을 실행한다. 정의의 PropertyPath 경로도 같은 감시자를 쓴다. 시험용 fixture 모듈 `UiWidgetTestFixtures`를 둔다.
  - 개정 9(UH1c2 구현 — 53.5.3절 6항): 결합 경로 감시자 `ViewModelSourcePathWatch`와 정의 경로 감시를 구현했다. Manual 정의는 늘 선택이라 빈 끝에서 알리지 않는다(시험 기대를 이 규칙에 맞췄다).
  - 개정 10(UH1c3 설계 — 53.5.3절 7항): 변환 함수를 결합과 따로 변환 테이블에 둔다(인자마다 소스 경로 또는 리플렉션 텍스트 상수). 허용 함수는 `ViewModelConversionLibrary` 파생의 Static·Pure 함수와 컨트롤러의 Const·Pure 멤버이고, 거절은 RUI1017이다. 경로 인자가 둘 이상이면 Auto가 지연이다. 이번에는 → 대상 쪽 변환만 연다.
  - 개정 11(UH1c3 설계 보강 — 53.5.3절 7항): 변환 매개변수·반환은 단일 값만이다(struct·컨테이너는 결합 값 경로가 다룰 때). 기본 모음에서 BoolToColor를 빼고 FloatToText는 Text::Format 숫자 인자로 정한다. BoolToVisibility 대상이 되도록 Widget `visibility`를 결합 대상에 더한다(`Widget::SetVisibility(WidgetVisibility)`).
  - 개정 12(UH1c3 구현 — 53.5.3절 7항 결과): 변환 테이블·실행기·기본 모음·결합 대상 `visibility`를 구현하고 시험 결과를 적는다. UH1c 끝.
  - 개정 13(UH2 세부 설계 — 53.6절): UI 애니메이션을 UH2a(Application마다 일괄 평가기·시계 넷·해체 때 콜백 없는 취소·사건 결합 코드 API), UH2b(여백·색·보이기 트랙 — 속성 테이블, RUI1018), UH2c(이벤트 트랙·에셋 사건 결합, RUI1019)로 나눈다. 시계 선택은 Rocks 추가이고 기본은 UE와 같은 실제 시간이다.
  - 개정 14(UH2a 구현 — 53.6.1절 7항 결과): 평가기·Application 부착 자료·해체 취소·시계 소스·사건 결합·통계를 구현했다. UiWorld 게임 시계는 새 GameInstance Subsystem `GameUiClock`이 viewport Subsystem에 GameInstance를 알리고, 소스가 UI 프레임마다 World 시계를 읽는다. 결합은 에셋으로 만든 클립(stable ID)만 받는다.
  - 개정 15(UH1 리뷰 반영 — 53.5.4절): Construct 두 번 정리, 정의마다 모음 다시 찾기(`followCollection`), CreateInstance 객체 번호 이름·optional 거절, 같은 값 SetViewModel 무시, 지연 대기열 Resolve 실패 처리, 재귀 Warning 문구, 유휴 창 프레임 동작, 빈 끝 Warning 한 곳, 상수 인자 변환, 시험 보강. 53.1절 생성 방식 여섯.
  - 개정 16(UH2b 구현·R6 리뷰 반영 — 53.6.2절 6항): 여백·색·보이기 채널, 트랙 `slot`, 애니메이션 속성 테이블, 진단 RUI1018 `AnimationPropertyInvalid`를 구현했다. R6 리뷰 반영은 다섯 가지다 — 앱 루트가 바뀌면 평가기 타이머를 다시 건다(`ApplicationAttachment::OnRootChanged`), 숨은 조상 아래 재생은 멈춘다, 부착 key는 비const 변수다, Started 결합은 onStarted보다 먼저다, 변환 인자 빈 끝 판정은 빈 인자 전부를 본다. 53.5.4절 3항·11항과 53.6.1절 4항 문장을 코드에 맞췄다.
  - 개정 17(UH2c 구현 — 53.6.3절 5항–7항): 이벤트 키(`WidgetAnimationEventKey`·방향 플래그)와 에셋 사건 결합(`WidgetAnimationEventBinding` — 인스턴스 Commit 뒤 UserWidget 결합으로 등록), 진단 RUI1019 `AnimationEventInvalid`, `validate --ui` RUI1018·RUI1019 줄 시험을 더했다. 트랙 없이 키만 있는 애니메이션도 재생한다. 리뷰 반영으로 끝나는 프레임의 키가 재생 제어를 바꾸면 Finished를 내지 않는다. UH2 끝.
  - 개정 18(UH3 세부 설계 — 53.7절): Widget 층 엔트리 목록을 UH3a(엔트리 계약 `IUserObjectListEntry`·엔트리 클래스·`WidgetPool` 행·통지·사건), UH3b(`SetListItems` 차이 반영·항목 색인·빠진 선택 지움), UH3c(에셋 엔트리 `entryWidgetAsset`·`WidgetTemplateLibrary`·엔트리 ViewModel 확장, RUI1020·RUI1021), UH3d(ViewModel 객체 배열 → 목록 `items` 결합), UH3e(패드 Widget 층 시험·inventory 견본 1만 항목, Sandbox·UiDemo self-test)로 나눈다.
  - 개정 19(UH3 설계 리뷰 반영 — 53.7절): 행 재사용을 `ListView spare_` 한 겹으로 하고 엔트리와 행을 1:1로 둔다(`DiscardRow` 추가, `WidgetPool` 안 씀). 엔트리는 목록 Widget의 Transient 참조가 쥔다(GC root 아님). 통지는 바뀔 때만, 생성 사건은 항목 설정 뒤 동기로 반납 사건과 짝이다. 선택 가능을 항목·엔트리 두 층으로, 트리 자식(`SetOnGetItemChildren`·`childrenField`)을 더한다. `SetListItems`는 새 `ObjectRegistry::AssignReferences`로 원자적이고, `KeepRows`가 순서를 거스르는 이동도 행을 남기며(`Element::TryMoveChild`), 펼침은 `RefreshItems`다. 객체 배열 결합을 따로 두고 원소는 공변이다. 계약 interface는 Sparks도 구현한다(NativeOnly 아님).

| 절 | 내용 |
|---|---|
| [53.1 판정](53.01-Verdict.ko.md) | UT6 범위·완료 조건별 지금 상태와 빈자리 |
| [53.2 단계](53.02-Stages.ko.md) | UH1–UH10 범위와 완료 판정 |
| [53.3 결정](53.03-Decisions.ko.md) | Designer·에디터 부품 자리·자막 소스·월드 표시·profiler 표시 |
| [53.4 UT6 밖](53.04-OutOfScope.ko.md) | 남기는 것 |
| [53.5 UH1 세부 설계](53.05-Uh1Design.ko.md) | ViewModel 바인딩 — UH1a 정의·생성·확장, UH1b 방향·실행 시점, UH1c 변환 함수·긴 경로·검증 |
| [53.6 UH2 세부 설계](53.06-Uh2Design.ko.md) | UI 애니메이션 — UH2a 재생 틀·시계, UH2b 트랙, UH2c 이벤트 트랙·사건 결합 |
| [53.7 UH3 세부 설계](53.07-Uh3Design.ko.md) | Widget 층 엔트리 목록 — UH3a 엔트리 계약, UH3b 차이 반영, UH3c 에셋 엔트리·엔트리 ViewModel, UH3d ViewModel 컬렉션 결합, UH3e 패드·inventory 견본 |
