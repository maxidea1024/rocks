## 16. 개정 이력

- 개정 1(2026-11-20): 초안. 사용자 지시(2026-11-19 "언리얼에서 텍스쳐·스테이틱메시·매터리얼·애니메이션을 임포트하는 기능 … 관련 자료구조 잡는것도 같이")에 따라 작성했다. UE 5.8.4 조사 세 갈래(텍스처·정적 메시 원본 / 스켈레톤·스킨 메시·애니메이션 / 머티리얼 그래프·플러그인 기반)를 근거로 했다.
- 개정 2(2026-11-20): 교차 검증(설계 반례 리뷰, UE 사실 확인) 반영. 17절.
- 개정 3(2026-11-20): 15절 요구 MR1–MR10을 대상 문서에 반영했다(RenderBase 29, Renderer 10, TextureStreaming 5, MaterialSystem 6, PhysicsJoltAdapter 1, AssetSystem 10). MR8은 확인 결과 `FrameRate`·`Box<double>` 미러만 없어 MA2·MA6 단계에 넣었다. 15절에 상태 열을 더했다.
- 개정 4(2026-11-20): MA2 전 결정을 권장안으로 확정해 반영했다(사용자 지시 "MA2 전 결정 사항들도 권장안대로"). index 형식은 GraphicsTypes `IndexFormat` 번호(자체 `MeshIndexWidth` 삭제, MA-D10 개정), skinned 쿠킹 데이터는 섹션별 palette 대신 LOD 통합 bone map과 256 기준 번호 폭(RenderBase R18), 메시 LOD 스트리밍은 TextureStreaming 4.9절(T9). 15절 MR2·MR3·MR7 상태를 고쳤다.
- 개정 5(2026-11-20): MA1 `MeshSource` 모듈 구현에서 정한 점을 3.7절에 적었다(위치 속성 `Position`, Load·Store 인자와 AssetRuntime `MemoryBulkSource`, 로드·검증 판정 분담, 엔진 이름 속성 판정, 스킨 가중치 중복·합 0, 값 정리 순서, 가변 길이 값의 메모리 형태, 진단 형식, 위상 조회). 3.2절 표에 `Position`을 더하고 13절 MA1 상태를 적었다.

- 개정 6(2026-11-21): 사용자 지시 "진행 가능한거부터"에 따라 MA2를 MA2a(빌드 핵심 — 순수 함수·MikkTSpace)와 MA2b(클래스·쿠킹·임포트)로, MA4를 MA4a(본 계층·스켈레톤 클래스·병합 판정)와 MA4b(임포트·병합 저장)로 나눴다. MA3·MA5·MA6의 선행을 b 단계로 고쳤다.

- 개정 7(2026-11-21): MA2a 구현에서 정한 점을 5.4절에 적었다(API·입출력 형태, 지금 모듈 의존, 원본 사본의 범위, UE 원본 임계값 확정과 removeDegenerates를 끈 때의 정확 일치 퇴화 제거, 정점 단위 법선 묶음과 대각선 soft, 비유한 중간값, buildScale 검사(`InvalidSetting`), MikkTSpace 저자 원본·패치·원본 버그 수정·참조 글루, Core `Acos`, 용접 색 비교, 섹션·슬롯, 경고 순서, 결정성, 진단 등록, 시험 도우미 이동). 5.2절 9단계 임계값 문장, 12.2절 대조표, 13절 MA2a 상태를 고쳤다.

- 개정 8(2026-11-21): MA4a 구현에서 정한 점을 6.4절에 적었다(모듈 의존, 계층 불변식의 순서와 경계, pose 정규화 함수, 스켈레톤 필드 규칙, 새 진단 코드 `InvalidSkeletonData`와 `SkeletonDiagnostic`, UE 기본 경로를 옮긴 병합 판정과 대소문자 이름 바꾸기, 결정성, 시험 환경). 11절 표에 `InvalidSkeletonData`를 더하고 12.3절 대조표, 13절 MA4a 상태를 고쳤다.

- 개정 9(2026-11-21): MA3·MA5·MA6도 같은 방식으로 a·b로 나눴다(MA3a 충돌 값·검증, MA5a 스킨 빌드 핵심, MA6a 클립 핵심 — 에셋 DB·쿠커 없이 되는 부분). UX1a는 엔진 플러그인 빌드 지원(BuildTargets BS4 엔진 쪽)이 없어 보류했다.

- 개정 10(2026-11-21): MA5a 구현에서 정한 점을 6.5절에 적었다(API·결과 형태, 설정 struct 상속과 필드 번호, 스킨 빌드의 buildScale 보존, 설정 검사와 영향 상한 기본값, 가중치를 담은 원본 사본, 스킨 임계값과 번호가 겹친 삼각형 제외, 영향 줄이기와 루트 본 대체(`MissingInfluences` — 새 경고), 용접의 스킨 항목(영향·프로필·morph), 가중치 프로필 빌드, 쿠킹 칸 수와 8비트 잔차, bone map과 필요 본, inverse-bind와 `SingularBindPose`, morph target 짝·법선 재계산·담는 조건, 경고 순서, 정적 빌드와의 단계 공유, 진단 등록, 결정성). 11절 표에 `MissingInfluences`를 더하고 12.4절 대조표, 13절 MA5a 상태를 고쳤다.

- 개정 11(2026-11-21): MA6a 구현에서 정한 점을 7.5절에 적었다(파일·의존, `AnimationAsset`과 Build 의존 시점, CoreTypeBindings `FrameRate` 미러와 검증 hook, 플랫폼별 목표 비율 `PlatformFrameRate`, 커브 표시 bool과 변환 커브 채널 배열, 원본 bulk 배치·정렬·상수 접기, 원본 검증, UE `Evaluate`와 같은 샘플링 규칙(7.4절의 slerp를 UE nlerp로 바꿈), 쿠킹 변환의 정수 표본 수·트랙 대응·변환 커브 제외, 쿠킹 bulk 배치, 클립 검증·정렬, 진단 등록, 결정성). 13절 MA6a 상태, 15절 MR8 상태, 12.5절 대조표를 고쳤다.

- 개정 12(2026-11-21): MA3a 구현에서 정한 점을 4.8절에 적었다(형상 struct와 공통 필드·UE 기본값·열거 번호, 크기 규칙(반경·크기 양수, 캡슐 길이 0 허용, 실린더 길이 양수, 유한값), 볼록 형상 bulk 배치와 점 수·index·삼각형 수 상한·transform 규칙, 형상 수 상한, 검증 함수와 새 진단 `InvalidCollisionData`, 임포터의 `UnsupportedCollisionShape` 형식, 결정성). 11절 표에 `InvalidCollisionData`를 더하고 12.6절 대조표, 13절 MA3a 상태를 고쳤다.

- 개정 13(2026-11-21): MA 묶음 리뷰를 반영했다. 원본 로드의 Name 값 bulk 최소 길이 판정과 다각형 묶음 수 상한 `MeshMaxPolygonGroups`(3.1절, 3.7절 12), 겹치는 코너의 UE 가중합 정렬 키(5.4절 16), MikkTSpace 느린 경로의 자기 index 방어와 오브젝트 검사를 미룬 사유(5.4절 17), 본 없는 메시 병합 거부(6.4절 6), 쿠킹 데이터 로드의 규칙별 진단과 신뢰 범위(7.5절 10), 12절 머리 목록(스레드·palette·재쿠킹 항목 정리), 13절 b 단계 행의 로드 경로 검증 항목.
- 개정 14(2026-11-23): MA2b의 머티리얼 선행을 MaterialSystem MS3(에셋 모듈 전체)에서 MS3a(`MaterialBase`·`Material` 골격)로 좁혔다. 슬롯 참조 타입만 있으면 되기 때문이다(사용자 결정 2026-11-23 "Material 에셋 클래스만 먼저 만들어").
- 개정 15(2026-11-25): MA2b를 MA2b1(타입·로드 검증)·MA2b2(쿠킹 패킹·처리기)·MA2b3(임포트 서비스)로 나누고 구현 명세를 5.5절에 적었다(사용자 지시 "애셋임포트 작업 해야함" — 컴포넌트 D2b가 StaticMesh를 기다린다). 5.1절 필드(`hasBakedSource`, `sectionInfo` EditorOnly, `doubleSidedGeometry`, `numStreamedLods`, 기본값), 5.3절 쿠킹 배치(LOD마다 bulk 하나 + stream 구간 — TextureStreaming 4.9절), 8절 Mesh 의존, 13절 단계표, 15절 MR7·MR8 상태를 고쳤다. 설계 교차 검증(리뷰어 1명, 20건)을 반영해 `sourceLods`를 `Array`로, 플랫폼별 값을 ReflectionExtensions 7.2절 `PerPlatformFloat`(맵 EditorOnly, `TextureDownscale` 대체)로, `virtualGeometry`·`complexCollisionMesh`를 EditorOnly로, bounds를 확장 없이(UE와 같이), tangent w를 1로, 범위 밖 슬롯을 기본 머티리얼로, 서버 쿠킹을 메타만 남기도록 정했고 4·9.3절을 함께 고쳤다.
- 개정 16(2026-11-25): MA4b 구현 명세를 6.6절에 적었다(사용자 지시 "SkeletalMesh도 처리해" — MA5b 선행). 새 모듈 `AnimationTools`(8절), 스켈레톤 재임포트는 병합(본을 지우지 않음 — UE `MergeAllBonesToBoneTree`)과 편집 보존, 로드 검증은 소비자 호출(5.5.1절 9와 같은 규칙), 너겟 무효화는 Build 의존.
- 개정 17(2026-11-25): MA5b를 MA5b1(타입·로드 검증)·MA5b2(쿠킹 패킹·처리기)·MA5b3(임포트 서비스)로 나누고 6.7절에 명세를 적었다. 스킨 메시 쿠킹은 메시 본만 쓰므로 스켈레톤 Build 의존을 빼고(9.3절 — UE와 같다, 6.6절 7 고침), inverse-bind는 쿠킹이 float로 한 번 만든다(UE는 로드 때 계산), 섹션 materialIndex에 `lodMaterialMap`을 굽는다. 기존 스켈레톤에 본 더하기(임포트 계약 확장)는 MA5b3 착수 때 사용자 결정으로 남긴다.
- 개정 18(2026-11-26): MA5b2 구현에서 더 정한 점을 6.7.2절 7에 적었다(처리기 공용 단계 확장, 스킨 너겟 머리 배치와 상한, 원본 LOD 수 상한·적중의 본 계층 검사, bulk 정렬 하한 하나와 순서, 서버 프로파일의 프로필·morph). 스켈레톤 변경 시험은 MA5b3으로 옮겼다. 리뷰(1명) 반영으로 LOD 머티리얼 맵을 UE `IsValidMaterialIndex`처럼 슬롯 범위 안 값만 굽게(패킹에 슬롯 수 인자), 키에 `StaticMeshBuildVersion`을 더하고, 패킹 입력 검사·진단 detail을 정했다. 13절 MA5b2 상태를 고쳤다.
- 개정 19(2026-11-26): 6.7.3절 3 열린 결정을 닫았다(사용자 "계약 확장") — 기존 스켈레톤에 본을 더할 때 AssetSystem 7.1절 20 A2f4 `EditAsset`으로 스켈레톤을 고쳐 메시와 같이 저장한다. 병합 충돌은 `SkeletonMismatch`, 묶음 구성원 스켈레톤은 고치지 않는다. 13절 MA5b3 선행에 A2f4를 더했다.
- 개정 20(2026-11-26): MA5b3 구현에서 정한 점을 6.7.3절 5에 적었다(모듈 의존 MeshTools → AnimationTools, 명세 struct, 검증 순서, 스켈레톤 세 경우의 처리와 묶음 순서 조건, 쓰기·재임포트 보존). 리뷰(1명) 반영으로 기존 스켈레톤 고치기를 마지막 단계로 옮기고 병합 뒤 `ValidateSkeleton`을 부르며, 재임포트 소켓은 새 메시 본에 그 본이 있는 것만 두고(UE와 같다), 명세 안 소켓 이름 겹침을 거부한다. 11절 `SkeletonMismatch`에 `MissingSkeletonBones`를 더하고 13절 MA5b3 상태를 고쳤다.
- 개정 21(2026-11-26): MA6b를 MA6b1(Build 의존·쿠킹 처리기·쿠킹 로드 검증)·MA6b2(임포트 서비스)로 나누고 7.6절에 명세를 적었다. 클립 처리기는 v1에서 너겟을 쓰지 않는다(압축 때 더한다), 스켈레톤은 Build 의존 hook으로 선언하고 기준 클립은 Hard로 둔다, 제품 명령 연결은 MA7.
- 개정 22(2026-11-26): MA6b1 구현·리뷰 반영 — 처리기는 쿠킹 playback을 에디터 객체 할당기로 만든다(되돌린 뒤 객체가 쿠킹 할당기를 붙잡지 않게), Build hook은 참조 대상의 바깥 끝 패키지 id(자기 패키지·패키지 밖은 건너뜀), 전용 서버 근거를 UE 기본값으로 적었다. 13절 MA6b 상태를 고쳤다.
- 개정 23(2026-11-26): MA6b2 구현·리뷰 반영 — 재임포트 보존 모드는 명세의 재생 설정·기준 클립을 만들지도 검증하지도 않고, 커브·변환 커브는 UE Interchange처럼 옛 커브 가운데 같은 이름이 없는 것을 남기며, 플랫폼 키는 None으로 접히는 문자열을 거부한다(7.6.2절 5). bulk 옮기기는 AssetDatabase `TransferImportBulk`로 공용화했다. 13절 MA6b를 완료로 고쳤다.
- 개정 24(2026-11-26): MA7 — 13.1절 명세(제품 명령의 처리기·hook 묶음 `ProductAssetSetup`, `AssetTypeModules`에 Mesh, 메시·클립 임포터는 파일 형식 단계에서 등록, 연결 시험), 12.7절 b 단계 요구 대조표와 coverage 보고(닿지 않은 곳의 사유, 측정으로 찾은 스킨 축소 판정 시험 공백 보강, 할당 실패 시험은 후속), 8절 모듈 표. 13절 MA7을 완료로 고쳤다.
- 개정 25(2026-11-27): 11.1절 손상 데이터 오류 `CorruptData` 이전(AssetSystem 19장 — 에셋 세션 공지): 메시 원본·볼록 충돌·클립 원본·쿠킹 playback bulk 읽기와 메시 너겟 머리 읽기는 `CorruptData`, 검증 함수·빌드 인자·임포트 명세·`NuggetMismatch`는 `InvalidArgument`.
- 개정 26(2026-12-01): PhysicsModule PH6c4가 더한 `StaticMesh.defaultCollision`(`BodyCollisionDefaults`)을 5.1절 필드 목록에 적고, `StaticMeshImportSpec.defaultCollision`(null이면 기본값, 충돌 설정이라 재임포트는 보존 — `replaceSettingsOnReimport`면 명세 값)을 5.5.3절 2·6에 더했다(교환 UX 개정 34가 채운다).
- 개정 27(2026-12-01): BuildTargets BS2c의 EditorOnly 가드 검토 — 동기 마커 `track`을 EditorOnly로 바꿨다(UE `FAnimSyncMarker::TrackIndex`가 `WITH_EDITORONLY_DATA`, 이벤트 `track`은 UE처럼 저장 필드, 7.1절). `ValidateAnimationClip`은 에디터 데이터 빌드에만 둔다(BS2가 넣은 '원본 검사 없이 길이 상한 없는 검사' 분기를 없앰, 7.5절 11).
- 개정 28(2026-12-02): MA8 정점 입력 태그(5.6절) — 머티리얼 쿠킹의 사용 대상 유도(MaterialSystem 12.8절 MS3g)를 위해 `StaticMesh`·`SkeletalMesh`가 `VertexInputType` 태그(`StaticMesh`, `SkinnedMesh`, morph가 있으면 `SkinnedMeshMorph`도)를 낸다. 13절에 MA8을 더했다.
- 개정 29(2026-12-02): 물리 PH6e5a가 `RegisterMeshTypeHooks`에 더한 `StaticMesh` complex 충돌 메시 Build 의존 hook을 5.6절 5에 적었다(코드는 물리 세션 58085b0ee).
- 개정 30(2026-12-04): 물리 PH7b2b(코드는 물리 세션) — 5.5.2절 13: 쿠킹 삼각형이 섹션 머티리얼 슬롯을 삼각형 재질 index로 싣고 `StaticMeshCookedCollision::triangleSlots`(압축 번호 → 슬롯, 32개 이하)를 둔다. 너겟 머리 판 4(꼬리에 슬롯 수 u32·슬롯 u16), 쿠킹 schema 판 2. `ExtractStaticMeshCollisionTriangles`에 삼각형 슬롯 선택 출력. 5.6절 hook은 바뀌지 않았다.
- 개정 31(2026-12-08): AnimationRuntime AR5b — 7.1절 저장 필드·7.3절: `ClipEvent`에 `triggerWeightThreshold`·`filterType`(`ClipEventFilterType`)·`filterLod`, 검증 `ClipIssue::EventFilter`. 교환 내보내기·읽기도 싣는다(UnrealExchange 7.2절 3 — 옛 묶음은 기본값 + 경고 로그).
- 개정 32(2026-12-15): 천 CX1c(물리 세션) — 6.5절 18: 스킨 빌드는 UE처럼 묶음 안에서만 용접하고 렌더 정점을 섹션 순서·섹션 안 처음 쓰는 순서로 연속 배치한다(붕괴 삼각형만 쓴 정점은 버림). 천 렌더 매핑이 섹션 정점 연속·전용을 전제한다(ClothSimulation 7.7.3절). `SkinnedMeshBuildVersion` 2.
- 개정 33(2026-12-18): 천 CX9c(물리 세션 — 맡을 세션이 없어 물리가 한다, 사용자 2026-12-18) — 6.7.3절 6: `SkeletalMeshImportSpec::clothing`(`SkeletalMeshImportCloth{data, physicsAsset}`)·`SkeletalMeshImportLod::clothBindings`, 저장 전 천 검증(새 `ValidateClothBindings`), 천 쓰기(칠한 map 포함 깊은 복사·physics asset 참조), 재임포트 보존(옛 천·바인딩, `lodMap`을 새 LOD 수로 — 자르면 `ClothLodMapTrimmed`, 쓰는 본·기준 본 번호를 이름으로 다시 찾음 — UE `RefreshBoneMapping`, 리뷰 반영), 새 경고 코드 둘.
- 개정 35(2026-12-18): Ignis IG2b — 4.1절 라이트맵 설정 넷을 정적 빌드의 구현 필드로(스킨 빌드는 보존), 5.2절 6단계 lightmap UV 생성, 5.1절 lightmap 필드의 제약(Ignis 14.7.3절 — 임포트는 원본 경로로 에셋에, 쿠킹은 render 경로로 쿠킹 패키지에만, 교환 경로는 끔). 정적 메시 너겟 키에 `MeshLightmapUvLayoutVersion`, baked LOD·complex 충돌 빌드는 생성 끔, Interchange 새 임포트의 `dstLightmapIndex`·좌표 번호 = 첫 빈 채널. 기본 빌드 결과가 바뀌어 TestContent 재쿠킹.
- 개정 34(2026-12-18): MeshEditor MX3(물리 세션 — 천 "Remove From Mesh") — 4.4절·5.5.1절 쿠킹 섹션·5.5.2절 6: 섹션 정보와 `MeshRenderSection`에 `disabled`, LOD 0 대체로 물려받지 않음, 쿠킹 키·너겟 머리 섹션 항목에 flag 하나(정적 머리 형식 4 → 5, 스킨 2 → 3 — TestContent 재쿠킹).
- 개정 36(2026-12-22): MeshEditor MX2b2a(물리 세션) — 4.4절: 스킨 메시 섹션 값 `generateUpToLodIndex`·`recomputeTangent`·`recomputeTangentsVertexMaskChannel`, LOD 0 대체 규칙, 쿠킹 섹션 1 byte와 쿠킹 키(머리 형식 하나 올림). 구현은 MX2b2a에서 한다.
- 개정 37(2026-12-23): MeshEditor MX2d2a(물리 세션) — 5.5.3절 6·6.7.3절: 재임포트가 파일 LOD 뒤의 따로 넣은 LOD·생성 LOD, 파일에 없는 단순 충돌, 사용자가 슬롯에 넣은 머티리얼을 지킴. LOD 원본에 에디터 전용 필드 `importedWithBase`·`importFile`을 더함(쿠킹 키에는 넣지 않음). 규칙은 MeshEditor 10장 MXD19.
- 개정 38(2026-12-23): MeshEditor MX2d5a(물리 세션) — 스킨 메시에 에디터 전용 필드 `contentSources`(형상·스킨 가중치를 따로 읽은 파일과 마지막 내용 — 쿠킹 키에는 넣지 않음), `MeshSource::RemoveAttribute`. 메시 재임포트는 두 파일의 기록을 지키고 마지막 내용만 전체로 되돌린다. 규칙은 MeshEditor 11장 MXD22.
- 개정 39(2026-12-23): AnimationComposition ACM1 — `AnimSlotGroup`을 `AnimationSlotGroup`으로 개명(리플렉션 ID 유지), `ClipEvent`에 `immediate`, 진단 `InvalidAnimationComposition`(6.2·7.3·11절).
- 개정 40(2026-12-24): AnimationComposition ACM9a — 스켈레톤 임포트 명세에 슬롯 그룹(6.6절 2–4).
- 개정 41(2026-12-24): AnimationComposition ACM11a1 — 스켈레톤에 본별 블렌드 프로필 `blendProfiles`(6.2절), 새 임포트에서 비우고 재임포트에서 남김(6.6절).
- 개정 42(2026-12-24): AnimationComposition ACM11a3 — 스켈레톤 임포트 명세에 본별 블렌드 프로필(6.6절 2–4).
- 개정 43(2026-12-24): 스킨 메시 생성 LOD 판정(6.7.1절 4) — `baked`가 있는 inline 축소 LOD는 원본 정점·삼각형 수를 상한과 다시 견주지 않는다. UE는 쪼개진 렌더 정점으로 세므로 원본 수로는 "줄이지 않음"이 나와 `source`를 빌드하고, 천 바인딩의 섹션 번호(UnrealExchange 20.1절 3번)가 다른 묶음을 가리켰다. 축소를 끄면(비율 1) 전처럼 원본을 빌드한다. 임포트 명세에 메시 물리 에셋 칸 `physicsAsset`을 더했다(6.7.3절 5 — UnrealExchange 22.3절).
- 개정 44(2026-12-24): 경고 진단 `AnimationCompositionNotPlayable`(11장). 규칙을 어긴 컴포지션의 임포트가 오류 코드로 경고를 내려다 실패하던 것을 고쳤다.
- 개정 45(2026-12-24): 렌더 세션(Polyte PY1) — 5.7절: 정적 메시 LOD 축소(`ReduceStaticMeshLod`), 기준 LOD에서 만드는 LOD, 축소 오차로 정하는 자동 화면 크기, 정점 cache·fetch 순서. 너겟 머리 판 7, `StaticMeshBuildVersion` 2, 처리기 버전 9.
- 개정 50(2026-12-25): 빈 메시 쿠킹(물리 세션 — UI 세션 요청) — 5.5.2절 5·6.7.2절: 원본 LOD가 하나도 없는 정적·스킨 메시는 실패하지 않고 LOD 없이 쿠킹하며 새 경고 `EmptyMesh`(11절)를 낸다. 전에는 막 만든 메시를 에디터가 열 때마다 `InvalidSource` 오류가 셋씩 남았다. 런타임은 빈 메시를 오류로 보지 않는다(스켈레톤 없는 새 스킨 메시도 로드된다). LOD는 있는데 쓸 원본이 없으면 전처럼 실패다. 개정 44–49는 AnimationComposition 몫으로 비워 둔다.
- 개정 51(2026-12-25): MeshEditor MX9g1(물리 세션) — 스킨 메시에 커브 정보 `curves`를 더한다(6.7.1절 3). UE는 커브 정보를 스켈레톤과 메시에 저마다 둔다.
- 개정 52(2026-12-25): MeshEditor MX9g3(물리 세션) — 임포트 명세 `SkeletalMeshImportSpec::curves`(6.7.3절 5). 스켈레톤과 함께 쓰는 `InternCurveInfos`·`MergeCurveInfos`(`AnimationTools/CurveInfoImport.h`)를 더했다.
- 개정 53(2026-12-26): 애니메이션 블렌드 — 11장: 진단 `InvalidAnimationBlend`, `AnimationBlendNotPlayable`.
- 개정 54(2026-12-26): 후처리 그래프(AnimationGraph AG7c) — 6.3절: `SkeletalMesh::postProcessGraph`, `postProcessMaxLod`.
- 개정 55(2026-12-27): 스킨 메시 LOD 축소와 본 제거(물리 세션) — 6.8절·MA9. 생성 LOD를 축소 없이 빌드하거나 빼던 규칙(6.7.2절 7)을 기준 LOD를 줄이는 것으로 바꾼다. 섹션의 `generateUpToLodIndex`(4.4절)와 LOD의 `bonesToRemove`가 쿠킹 결과에 나타난다. 파일에서 넣은 스킨 메시 LOD는 줄이지 않게 기록한다(6.8.3절 8). 런타임은 LOD에서 뺀 본이라도 물리 body와 따라가는 천이 쓰면 계산한다(6.8.6절).
- 개정 56(2026-12-27): 이벤트의 설정(AnimationComposition ACM12c) — 7.3절: `ClipEvent::settings`(`InstancedStruct<ClipEventSettings>`). 이 필드 때문에 `ClipEvent`는 이동 전용이 되고, 복사는 `CloneClipEvent`로 한다.
- 개정 57(2026-12-26): Terrain TN15f2a — `useFullPrecisionUVs`인 LOD의 빌드는 `UvOutOfRange` 경고를 내지 않는다(3.3절, 11장). 경고는 half UV의 정밀도를 알리는 것이고, 지형 메시의 layer 좌표는 늘 1024를 넘는다.
- 개정 58(2026-12-28): 스킨 메시 LOD의 우선 섹션과 pose 굽기(물리 세션) — 6.8.7절·MA9e. `SkeletalMeshSourceLod`에 `sectionsToPrioritize`·`bakePose`·`bakePoseOverride`를 더한다. pose를 굽는 LOD가 있는 스킨 메시는 그 클립과 스켈레톤에 Build 의존을 건다(6.7.2절 3의 예외).
- 개정 59(2026-12-28): 빌드할 때 굽는 변위(Polyte PY12f2) — 5.1절: `StaticMesh::displacementMaps`, 5.5.3절: 임포트 명세의 `displacementMaps`.
- 개정 60(2026-12-28): LOD 설정 공유. 정적 메시 LOD 그룹(5.8절 — UE `FStaticMeshLODGroup`, 요구 MR9)과 스킨 메시 LOD 설정 에셋(6.9절 — UE `USkeletalMeshLODSettings`), 단계 MA10. 쿠킹 패키지의 `numStreamedLods`는 푼 수다(5.5.2절 9).
- 개정 61(2026-12-28): 스킨 메시 임포트 명세에 LOD 설정 에셋 참조 `SkeletalMeshImportSpec::lodSettings`(6.7.3절 5). Unreal 교환 UX14b가 쓴다.
- 개정 62(2026-12-29): 스킨 메시 표본 영역 `samplingRegions`와 LOD 표본 flag, 쿠킹 표본 표(Plume PU8g4a) — 6.7.1절 3·4·6, 6.7.3절 5.
- 개정 63(2026-12-28): 슬롯 UV 밀도를 쿠킹이 채운다(TextureStreaming TS2c1) — 4.3절·5.5.1절 4. 처리기 버전은 정적 메시 16, 스킨 메시 10이다(트렁크와 합치며 정한 번호). 개정 58·60·61은 물리 세션 몫이다.
- 개정 64(2026-12-29): 애니메이션 속성(AnimationRuntime AR7b) — 7.2절·7.4절: `ClipSourceData::attributes`와 `ClipPlaybackData::attributes`. 저장 형식이 바뀌어 클립의 쿠킹 처리기 버전을 3으로 올렸다.
- 개정 65(2026-12-29): 클립 임포트 명세가 애니메이션 속성을 받는다(AnimationRuntime AR7e) — 7.6.2절. 재임포트하면 모두 새것으로 바꾼다. 옮기지 못한 것은 수만 받아 경고한다.
- 개정 66(2026-12-31): 이음매나 극점이 계산 오차만큼 어긋난 메시를 아주 적게 줄이면 LOD 0의 사본이 쿠킹되던 결함을 고쳤다 — 5.7.1절 2·4. 같은 점으로 보는 거리 안의 위치는 늘 합친다(삼각형 9,024개인 구를 1%로 줄일 때 오차가 102 cm에서 4.8 cm가 된다). 접기로 닿을 수 없는 목표를 주어도 결과가 비지 않게 가장 큰 조각을 남긴다. 공용 축소기에 `MeshSimplifyInput::keepLargestPart`를 더했고, 정적 메시와 스킨 메시의 LOD 축소가 켠다. `StaticMeshReductionVersion` 2, `SkinnedMeshReductionVersion` 3이라 줄인 LOD를 다시 쿠킹한다. Polyte 대체 메시는 켜지 않는다(Polyte가 정한다).
- 개정 67(2026-12-31): 잎사귀 카드처럼 크기가 비슷한 조각이 많은 메시를 줄이면 앞 번호의 조각부터 없어져 한쪽에 몰려 남던 결함을 고쳤다 — 5.7.1절 4, Polyte 2.2절(PYD93). 이어진 메시의 결과는 달라지지 않는다. `StaticMeshReductionVersion` 3, `SkinnedMeshReductionVersion` 4라 줄인 LOD를 다시 쿠킹한다.
- 개정 68(2026-12-31): 너겟 키에만 있고 설정 키에는 없던 빌드 버전을 설정 키에 넣었다 — 5.5.2절 10, 6.7.2절 4. 그 버전만 올리면 이미 쿠킹한 패키지가 옛 결과로 남았다. 스킨 메시는 축소, 본 빼기, 천, 조립 메시, 정적 메시 축소이고, 정적 메시는 조립 메시, 거리장, 카드이며, 스플라인 메시의 충돌은 Polyte와 조립 메시다.
