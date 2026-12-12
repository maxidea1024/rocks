# 노드 그래프(NodeGraph) 설계

## 17. 개정 기록

- 개정 1(2026-11-22): 초판. 사용자 요청("언리얼의 노드그래프 시스템을 분석하고 rocks에 도입하기 위한 계획")에 따라 작성했다. UE 5.8.4 조사는 세 갈래로 했다.
  - EdGraph 데이터·GraphEditor 화면
  - 도메인 사용례: 머티리얼·Sound Cue·애니메이션 그래프·Behavior Tree·Niagara·PCG·Dataflow
  - 모델 우선 구조: RigVM·MetaSound Frontend·실험 플러그인

  결정 GD1–GD22는 모두 권장안이다.
- 개정 2(2026-11-22): 교차 검증 1회 반영. UE 인용 약 50개를 대조한 결과, 줄 범위·수치는 맞았다. 반영 내용은 다음과 같다.
  - **필수 9.**
    - 모델 모듈의 ObjectRuntime 의존 제거: 속성을 Record 바이트로 보관(GD23), NodeGraphTools 분리(GD21)
    - 모르는 노드 보존을 리플렉션 기능 없이 성립시키고, 해제 때 lease 문제 해소(GD14·10절)
    - `OrderedMap` 삽입 순서 대신 정렬 배열 정규 순서(6.3절)
    - 재경유 규정 통일(6.1·8.4절, GR2)
    - revision 하나 + semantic hash 판정(GD8)
    - 의미 바이트의 도메인 정규화 hook과 migration 뒤 hash(8.4절)
    - 간선 순번은 출력 핀 전용, `ReorderEdges` 추가, 조각에 order(GD4·8.1·9.2절)
    - JSON 쓰기는 Canonical 엄격 JSON(GD12·9.2절)
    - 최소 메뉴·편집 명령 결합을 NG5로 이동(14절)
  - **권장 14.**
    - bracket 중 다른 출처 `Busy`, interactive 미리보기(8.2절)
    - 고아 핀 재결합·제거 기록·타입 변경 처리(6.4절, GI8)
    - 해제 통지(10절), 검증 단계 용량 예약(8.2절)
    - 파생 색인과 지역 검사(6.1·6.3·11.3절)
    - UiCore hit grid 재사용과 공용 2D 격자(GD16·GR5)
    - `PinKey` = Name(GD2), 활성 상태 의미와 `DevelopmentOnly` 제외(6.5절)
    - 하위 그래프 경계 노드(GD25), 스레드 소유(GD24)
    - 계획 22.2절 인용 정정과 undo budget(GD6·1절·GR3)
    - 배치 struct 분리로 EditorOnly(9.1절)
    - seed 발급기 충돌 방지(8.5절·GI9)
    - UE 공통 명령 추가: 북마크·상하류 선택·연결 없는 핀 숨기기·삭제 후 다시 잇기·핀 연결 끊기·기본값 복원·복제·맞춤 zoom(11.2절)
  - **참고 11.**
    - `ImportNodesFromText` 파일 수, MetaSound Tick 호출 경로, `INodeUpdateTransform` 실험 버전
    - LOD 표현, 머티리얼 PostUndo 인용, Core 경로
    - 8.1절 명령 나열, 진단의 AssetId, `rocks::nodegraph` 이름공간
    - B9 구현 완료 표기(1절), Runtime 배치 근거(GD21)

  리플렉션 개정 요청(개정 1의 GR3)은 GD23으로 필요 없어져 지우고, 요청 번호를 GR1–GR5로 다시 매겼다.
- 개정 4(2026-11-22): NG0 착수 전 정리. 리플렉션 생성 codec이 ObjectRuntime 헤더를 써서 "리플렉션 struct로 저장"과 "ObjectRuntime 비의존"이 함께 성립하지 않는 것을 확인했고, 사용자 결정으로 문서 타입을 리플렉션 struct로 두고 NodeGraph가 ObjectRuntime에 의존하게 했다(원칙 1·GD21·GD23·11.1절·GT14). 객체·`TypeLease`·`InstancedStruct`는 계속 쓰지 않는다. 함께 정한 것: 이름 키의 NamePool 토큰과 원문 정렬 규칙, 배치 필드(`Vec2`·`LinearColor`, 그래프 이름은 배치), `domainRole`, 공통 노드 `Graph.Reroute`, 불변식 GI11–GI14와 알 수 없는 종류의 검사 범위, 의미 바이트 v1 형식과 재경유 접기의 순번 규칙, NG0의 `GraphSchema` 부분과 구현 범위(14절).
- 개정 5(2026-11-23): NG0 구현을 반영했다. 모듈 `Engine/Source/Runtime/NodeGraph`(14절 NG0 구현 범위의 헤더), 시험 53개(규칙마다 양성·음성, 경계 사례, 의미 바이트 golden hash), policy `nodegraph-boundary`(GT14). 리뷰어 1명 교차 검증(필수 2·권장 7·참고 9)을 반영했다.
  - 잘못된 Name 토큰은 검사를 오류로 끝내지 않고 GI11로 보고한다(6.3절).
  - 동적 핀도 정적 핀과 같은 핀 규칙으로 검사하고, 동적 핀 계산 오류는 GI13으로 보고한다. 속성이 틀린 노드는 동적 핀을 계산하지 않는다(6.2·6.3절).
  - 재경유 핀은 값 정책 Hidden이고, 재경유의 입력 기본값(GI14)·고아 핀(GI13)을 거부한다(6.2·6.3절).
  - 의미 바이트는 입력 배열 순서와 무관하게 정규 순서로 쓰고, schema가 무시한 쓰기 오류도 실패로 돌려준다. 머리의 그래프 수와 간선 필드 순서를 적었다(8.4절).
  - 동적 핀 표시 이름의 수명 규정을 하나로 맞추고, schema 등록 함수 이름을 코드(`RegisterSchema`)에 맞췄다(6.2·7절).
  - 함께 고친 것: 시험 실행기의 시험 수 상한(4,096 → 이름 있는 상수 16,384, EngineTests가 4,142개로 넘었다), policy의 여러 줄 의존 목록·`DynamicModules` 검사.
  - 남긴 것(NG1 이후): 핀·종류 조회의 선형 탐색(파생 색인과 함께), `MaxElements` 리터럴과 상수의 컴파일 시점 연결, `WriteSemanticBytes`의 바이트 복사 1회.
- 개정 6(2026-11-23): NG1 착수 전 정리. 8.2절 적용 절차를 "차례로 적용·검증, 실패하면 무할당 되돌리기"로 바꾸고, 8.6절(명령 목록, 맞바꾸기 op와 patch·합치기, 파생 색인, 명령별 검증 규칙, bracket·통지·Guid 발급기, schema 추가)을 더했다. revision 충돌 오류는 `StaleHandle`, 통지 원인에 `Cancel`을 더했다.
- 개정 8(2026-11-23): NG2 구현(NG2a–NG2d, 단계마다 리뷰어 1명 반영 — 9.4절 각 "구현에서 정한 점"). 착수 전 정리로 9.4절(레코드 값 텍스트·조각·문서 형식, 복사·붙여넣기 절차, 공통 명령 `InsertNode`·`InsertEdge`, schema `CanPasteNode`·`AllowExternalEdgeReconnect`, diff, commandlet)을 더했다. 속성 텍스트화에 필요한 독립 struct Record codec이 없어서 리플렉션 보강 26절로 기반에 더한다(사용자 결정, NG2a). 9.2절 예시를 레코드 값 형식으로 고쳤다.
- 개정 7(2026-11-23): NG1 구현을 반영했다(14절 NG1 구현 범위). 리뷰어 1명 교차 검증(필수 6·권장 9·참고 다수)을 반영해 8.6절을 보강했다.
  - undo·redo LIFO를 상태 토큰으로 검사(`StaleHandle`), bracket 취소의 할당 실패 의미(bracket 유지), 확정 무할당.
  - 명령 규칙: 고아 핀 자동 정리(GI7), 고아 핀 가림 거부(GI8), 재경유 순환 거부(GI10), 중복 id, 값·그래프 크기 상한(`MaxGraphNodes` 추가), 변환 노드의 동적 핀·`SinglePerDocument`·찬 입력, 순번 다시 매기기의 결정적 순서, `EdgeOrderChanged`는 핀마다 하나, 같은 바이트 속성은 무동작.
  - 발급한 id는 실패해도 돌려놓지 않음, 빈 목록도 revision을 올림, `InvariantBroken`(시험용 전체 검사).
  - 등록표 hash 조회의 완전성 표지, `WouldCreateCycle` 서명·비용 문구, GT3 출력 문구.
  - NG3·NG4로 미룬 것: 통지의 AssetId, 원인 Migration·Reload·Registry, `DocumentReloaded`·`NodeTypesChanged`, `RemoveGraph`의 부모 참조 정리, 경계 노드 이동.
- 개정 3(2026-11-22): 다른 문서 개정 요청 GR1·GR2·GR3·GR5를 해당 문서에 반영하고 15절에 상태 열을 더했다. GR4(오디오)는 미반영이다. GD16의 2D 격자 참조를 공간 색인 5.3절로 고쳤다.
- 개정 9(2026-11-24): 문서를 장별 폴더로 나눈 뒤(이동 커밋, 내용 변경 없음) NG3 설계(10.1절)를 더하고 NG3a·NG3b를 구현했다.
  - 설계 교차 검증 1회(필수 7·권장 7·참고 5) 반영: 핀 재정리 규칙 2·3을 GI8에 맞춰 방향 충돌·Hidden을 실패로, GI13에 migration 전 노드(핀 목록 모름) 명시, 붙여넣기 migration은 하지 않음(9절 6단계·9.4절 개정), 키 재지정 항등 사상·단계 안 중복 금지, 노드마다 계획 후 바로 적용, 없는 오류 코드 대신 `TypeMismatch`·`DependencyFailed`, 재등록 때 이력 낡음, 종류·버전이 바뀐 노드의 `NodePinsChanged`, 10절 해제 순서·8.1절 표·GT8 정리, NG3c 경계 핀 저장(타입 이름·`maxEdges`, 표시 이름은 키)·전용 decoder·GI15·GI16 범위·연쇄 삭제·펼치기 기본값·`requireMake`.
  - NG3a: `MigrateFn`·`NodeMigrationResult`·`MaxMigrationSteps`(서술), `GraphMutator::Migrate`·`MigrateGraphDocument`(`GraphMigration.h`), 핀 재정리 공통 루틴(`GraphMutatorReconcile.cpp`), `SetNodeProperties`의 고아 처리·재결합(사유 `PinsDropped` 삭제, `MigrationInvalid` 추가), migration 전 노드의 `TypeVersion` 거부, 버전 1보다 큰 서술의 `migrate` 필수, 통지 원인 Migration.
  - NG3b: `NodeTypeRegistryListener`·`NodeTypeKey`(해제 순서: 조회에서 빼기 → 통지 → lease 놓기, 콜백 안 등록·해제는 `Busy`), `GraphMutator::RefreshNodeTypes`·`Reload`(`GraphMutatorReload.cpp`), 통지 `NodeTypesChanged`·`DocumentReloaded`, 원인 Reload·Registry.
  - `ResetInputDefault`는 핀 목록 없이 되므로 migration 전 노드에도 허용한다(알 수 없는 종류와 같다).
  - 코드 리뷰 1회 반영(필수 1·권장 3·참고 5): 연쇄·교환 키 재지정에서 간선이 사라지던 결함을 고쳤다(바뀌는 간선을 모두 지운 뒤 넣는다). `RefreshNodeTypes`는 검사 할당 실패도 `DependencyFailed` 상태로 두고, 재등록 이력 낡음을 통지 기록보다 먼저 한다. bracket 중·통지 콜백 안의 등록표 변경은 버리지 않고 미뤘다가 bracket이 끝날 때·통지가 끝날 때 반영한다. `Migrate`·`Reload`는 통지 콜백 안이면 `Busy`다. 시험을 더했다: 교환·연쇄·None 재지정, 자기 간선, 양 끝이 옮겨지는 간선, 교체 뒤 이어받기, 해제 뒤 undo·redo, 버전을 낮춘 재등록, bracket 중 미루기.
  - 남긴 것: migration 할당 실패 주입 시험(NG3c 무작위 시험과 함께), 해제 콜백 안 lease 생존 시험.
- 개정 10(2026-11-24): NG3c를 구현했다.
  - 설계 변경(10.1절): 경계 핀 목록을 노드 속성 Record가 아니라 하위 그래프의 필드(`Graph::ownerNode`·`inputs`·`outputs`, `GraphBoundaryPin`)로 옮겼다. 핀을 셀 때 Record 디코드(ObjectRegistry·소유 스레드·디코드 문자열 수명)가 필요 없고, 부모 참조가 `ownerNode` 한쪽에만 있다. 버린 대안은 10.1절에 적었다. GD25·6.1절을 고쳤다.
  - 코드: 공통 종류 `Graph.Input`·`Graph.Output`·`Graph.Collapsed`(속성 없음, 등록표 `CollectPins`가 인터페이스에서 핀 계산), `PinKind` 리플렉션 enum, GI15·GI16 검사, 공통 명령 `SetGraphBoundary`(그래프 머리 op `GraphBoundary` — 적용 때 `GraphBoundaryChanged`·`NodePinsChanged`), `AddGraph`의 `ownerNode`, `RemoveNodes`·`RemoveGraph`의 하위 그래프 연쇄 삭제·`GraphReferenced`, 경계 종류 자리·순환 검사(`BoundaryNode`·`CollapsedCycle`)와 목록 끝 검사, `GraphFold.h` 접기·펼치기 도우미, 의미 바이트·Name 순위표·텍스트 codec·diff(`graph-boundary`)의 새 필드.
  - 시험 표본의 Collapsed 그래프에 부모 `Graph.Collapsed`와 경계 노드를 더하고, 기존 시험(역할 바꾸기·그래프 지우기·실패 주입 목록·golden)을 맞췄다. 새 시험: GI15·GI16 양성·음성, `SetGraphBoundary` 고아 핀·undo·통지, 명령 규칙·연쇄 삭제, 접기·펼치기 왕복(의미 hash 동일·undo 바이트 동일), 텍스트 왕복, migration 할당 실패 주입.
  - 남긴 것: 해제 콜백 안 lease 생존은 시험용 등록이 빈 lease라 관찰할 수 없어 순서 검사(통지 때 조회에서 빠짐)로 대신한다.
  - 코드 리뷰 1회 반영(필수 2·권장 4·참고 4): 펼치기에서 그대로 지나는 경계 간선(Input → Output)을 바깥끼리 잇고, `Graph.Collapsed`·경계 노드의 고아 핀이 있으면 `Unsupported`로 거부한다(간선·값을 조용히 버리던 결함). 접기는 Structural 핀을 `Unsupported`로 거부한다(Data로 바꾸던 결함). 옮길 곳 없는 기본값을 모두 센다. 스펙의 순환 사유를 `CollapsedCycle`로, 표시 이름 문구를 실제 동작(빈 표시 이름, 화면이 키 원문)으로 고쳤다. 검증이 경계 타입 Name 유효성을 명령과 같게 본다. 이름 있는 상수. 시험을 더했다: 그대로 지나는 간선 펼치기, 고아 핀 거부, 기본값 옮기기·버리기 수, redo 바이트.
  - 남긴 것: 무작위 명령열에 접기·펼치기 섞기와 경계 세 종류 붙여넣기 조각 시험(NG4 Transaction 시험과 함께), 경계 핀 타입 이름 → 색인 조회의 캐시(측정 뒤).
- 개정 11(2026-12-04): 컴파일 공용 도우미(10.1절)를 더했다. 머티리얼 모듈의 `FlattenCollapsedGraphs`(MaterialCompiler 비공개)와 `NodePropertyReader`·`NodePropertyList`(MaterialSchema)를 NodeGraph(`GraphFlatten.h`·`NodePropertyReader.h`·`NodePropertyList.h`, namespace `nodegraph`)로 옮겼다. 동작은 그대로이고 SoundGraph 컴파일러(AudioSystem 3.57 AU10f3)가 함께 쓴다.
- 개정 12(2026-12-04): 동적 핀 함수가 `PinList::SetDisplayName`으로 정적 핀 표시 이름을 바꿀 수 있게 했다(6.2절 — MaterialSystem UXR13).
- 개정 13(2026-12-12): NG4 설계(8.7절). 선행이던 EditorBackend Transaction이 Strata ST4b–ST4e로 구현돼 풀렸다. 세션 `GraphEditSession`·표 `GraphEditing`(문서 닫힘과 수명), 도메인 결합 `GraphBinding`, 명령 `GraphCommands`(Execute·bracket 넷 — undo·redo는 기록부 공용), 구조 단계 `GraphPatchStep`(객체 없는 내용 단계, patch 크기를 스냅샷 예산에), 검증 실패 `Rejected`·`DocumentRule`, bracket 동안 revision 그대로, Open 때 migration은 기록 없는 변경(dirty·revision), NG1이 미룬 통지 AssetId는 세션 통지로 대신, NG3이 미룬 무작위 접기·펼치기·경계 조각 시험을 NG4 시험에 넣었다. 설계 리뷰 1회 반영(필수 6·권장 5 — 세션 수명은 패키지, 배타 bracket 표지, `AppendChanged`, 등록표 변경 때 기록부 비우기·`CheckUndo`·`CheckRedo`, Cancel은 End, override 기록, migration은 dirty 없음).
- 개정 14(2026-12-12): NG4 구현(8.7절, EditorBackend `GraphEditing/`). 설계와 달라진 점: 낡은 단계 거부는 mutator `CheckUndo`·`CheckRedo` 대신 세션 이력 세대다(한 Transaction의 그래프 단계 둘이 토큰 검사로는 늘 실패한다), 읽기 `GraphSessionRead`·쓰기 `Hold` 규칙, `GraphEditing` 소멸은 기록부를 비우고 못 비우면 Fatal, 결합은 `MakeGraphBinding`(필드 id를 리플렉션 이름으로), 붙여넣기 조각 경계 시험은 NodeGraphTools로 옮김. 코드 리뷰 1회 반영(필수 2·권장 5 — 통지 콜백 재진입 `Busy`, 등록표 변경은 도메인 먼저·읽기 잡기, 고장 때 기록부 비우기 예약, 기록부 `RequestReset`과 세션 이력 세대, `GraphMutator::IsBroken`, Commit `Hold`, 반영 중 `Open` `Busy`).
- 개정 15(2026-12-12): NG5 설계(11.4절). 하위 단계 NG5a–NG5f, 결정 GD-V1–GD-V9(모델 경계 `GraphViewModel`과 세션·독립 mutator 두 구현, 그래프 좌표·UE 20단계 확대와 Ctrl 1:1 경계, 오른쪽·가운데 pan, UE 격자 값, render transform과 LOD, 화면 px 고정 연결선 두께, UE 접선 식, UE 선택 규칙, 서술 문구 Text), NG5a 세부(모델·변환·격자·캔버스·시험). 설계 리뷰 1회 반영(필수 4·권장 11·참고 9 — UE Ctrl 확대 규칙을 식 그대로, 세션 모델 수명 `GraphEditingListener::OnSessionClosing`, mutator 모델 콜백 재진입 `Busy`·팩토리·등록표 구독, 격자·연결선·hover는 패널 좌표·노드만 render transform, UE LOD 동작 표, `FitGraphBox` UE 규칙, 그래프별 보기 상태·`SetZoomAmount`, 몸짓 중 다른 변경이면 취소, 밖의 bracket 취소, 제목 Text(LP1), 등록 자리, 단계 배정, 그리기 층, 읽기 전용 근거, 오른쪽만 pan·커서 잠금·휠 올림). NG5a 구현 반영: 격자·배경 값은 `GraphCanvasStyle`(UE 사용자 설정 값 — 배경 그림은 로컬 클론에 없어 테마 Panel), 확대 컨테이너는 NG5b로, 통지 인자 `own`, `FitGraphBox`는 Optional, 의존은 단계마다 더함, 문맥 메뉴 요청·놓을 때 커서 자리.
- 개정 16(2026-12-13): NG5a 구현 리뷰 반영(첫 전체 보기 양보, 모델 자기 참조·own 규칙·빈 bracket 밖 취소·호출 중 등록표 변경)과 NG5b 세부 설계(11.4절 — 묶음 NG5b1–NG5b3, 결정 GD-V13 절차적 모양·GD-V14 노드 Element와 순수 배치 함수·GD-V15 hover 강조 즉시·GD-V16 시각 등록표 소유, `GraphVisualRegistry`·`GraphNodeStyle`·`ComputeGraphNodeLayout`·보일 핀 규칙·`GraphNodeElement`·확대 층·적중·`WirePainter`·갤러리 쪽·시험). 설계 리뷰 1회 반영(필수 13·권장 12·참고 6 — 핀 위젯 안쪽 4와 끝점 14, 데이터 핀 15×11, UE 핀 표시 방식·고급 화살표 규칙, 연결선 hover 결과·강조 집합·도메인별 약화 비율, 비활성 연결선 ×0.5·두께 0.5·통과 핀 제외, 화면 밖 노드도 측정, 그림자는 노드 층이 먼저(GD-V17 층 구조), 캔버스 인접 표·통지별 증분 갱신, 핀 목록 실패 노드, 갤러리 소멸 순서·의존, hover 시간 곡선 그대로(GD-V15), UE 글자색, 접힘은 도메인 본문만(GD-V18), 와일드카드 색, 연결선 색 방식, 핀 적중 상자, 확대 단계별 선분, 미리보기 선 API, 진단 표지(GD-V19)).
- 개정 17(2026-12-13): NG5b1 구현(11.4절). 시각 등록표·노드 배치 계산·노드 내용·노드 Element·노드 층·캔버스 증분 갱신·적중. 설계와 달라진 점: 적중 함수 이름을 `HitTestGraph`로(기반 `Element::HitTest`를 가리지 않게), `PinEndpoint`는 방향을 함께 받는 `GraphPinRef`, 위치만 바뀐 노드는 다시 채우지 않는다(시험 항목 정정), 모은 변경은 배치에서 반영하고 그 자리에서 노드 층을 다시 잰다. 시각 등록표의 도메인 조회는 `Domain(domain)` 하나 대신 `DefaultPinColor`·`WireColor`·`HoverDeemphasisDarkFraction`으로 나눴다(등록되지 않은 도메인의 기본값을 항목마다 돌려준다). 오류 줄 label은 문구 툴팁을 보이려고 적중 대상이다(노드의 다른 label은 적중하지 않는다). 새 노드의 층 자리 계산(`LayerIndexFor`)은 그래프 노드 수에 비례한다(한 명령의 노드 추가는 적어 증분 갱신 상한 256 안에서 충분하다). 가장 낮은 상세의 그림자 생략은 노드 층 그리기를 공개로 관찰할 수 없어 시험하지 않는다. 리뷰 반영: 지우기와 더하기가 섞인 명령도 그리기 순서가 그래프 노드 순서를 따르고, 간선 증감은 양 끝 노드 표만 고치며, 내용 채우기 실패는 그대로 오류로 올린다.
- 개정 18(2026-12-13): NG5b2 구현(11.4절). `WirePainter`(선마다 `GraphWireSegments` — 시작–끝 차와 방향으로 캐시), 비공개 연결선 층 `GraphWireLayer`(노드 층 아래, 포인터 안 받음), 캔버스 연결선 표(동기화에서 만들고 간선 통지로 줄만 더하고 뺀다), 배치에서 끝점·화면 안 여부, `HitTestGraph`의 연결선 적중(노드 밖, 가장 가까운 선), hover 강조(핀은 연결이 있을 때만)와 프레임 타이머 fade, 노드 내용 핀 줄의 `passThrough`, 공용 `SameGraphEdgeEnds`. 설계와 달라진 점: 선분 캐시는 확대 단계별 표 대신 선마다 시작–끝 차로 쥔다(확대가 차에 담기므로 같은 효과에 표가 없다), 연결선 적중 두께는 강조 전 두께(UE는 강조 뒤), 모양 다시 정하기는 노드를 다시 채운 배치에서 연결선 표 전체(O(E)), 자리 노드·핀 목록 실패 노드에서 나오는 선은 도메인 기본 핀 색. 리뷰 반영: 연결선 hover는 UE처럼 지연 없이 fade, 전체 재구성은 중복 찾기 없이 더함(O(E)), `PaintedWireLook`은 그리기 전 빈 값, 캔버스는 간선 `order`를 쓰지 않음, 끝점 없는 선 경고는 방어 경로로 명시, 시험 보강(화면 밖 선·타이머 해제·입력 핀 hover·노드 지우기·그래프 바꾸기·모델 떼기·켜고 끄기).
