## 41. 편집 거르기·알림·모달과 UI 머티리얼(UW4u — 15장 G4–G6, 9장 UW4u)

- 상태: 개정 40(2027-01-03 — 41.1절 3: 필터 추가 메뉴의 하위 메뉴 모양, 한 필터의 여러 범주, 아이콘과 툴팁). 개정 39(2026-12-27 — 41.3절 1: 물리 픽셀로 자리와 크기를 함께 맞추는 `Window::SetClientArea`). 개정 38(2026-12-26 — 41.16절 5·7: 다시 저장한 텍스처·머티리얼을 UI 에셋 brush가 따라감, `UpdateExternalTexture`). 개정 37(2026-12-24 — 41.2·41.6절: 알림은 자리를 먼저 열고 온전한 크기로 나타남, 펼쳐지는 동안 글자가 잘려 보이던 것). 개정 36(2026-12-19 — 41.18절: UI가 스스로 올린 글리프·SVG atlas 페이지는 UI 밖 변경에서 뺌, 거리장 시험 둘이 그 다음 Step에 다시 제출하던 결함). 개정 35(2026-12-18 — 41.18절: UI 밖에서 바뀐 텍스처 내용(장면 viewport 렌더 타깃)을 그리는 창은 목록이 같아도 다시 제출, Strata 레벨 viewport 카메라·크기 조절 갱신 결함). 개정 34(2026-12-11 — 41.17절: UI 머티리얼 pass가 noise LUT 시스템 텍스처를 내장 팩에서 공급, 머티리얼 세션 요청). 개정 33(2026-12-11 — AB4 리뷰 반영: ImageWidget 동적 인스턴스 lease, GalleryMaterials 종료 순서·배경 Tick 기다림 — 41.16절). 개정 32(2026-12-11 — 41.1절 검색 콤보 바깥 onOpening·SetOptions, Inspector 객체 참조 칸이 씀). 개정 31(2026-12-09 — 41.16절 AB4b 구현: 갤러리 Asset Brush 묶음, GalleryMaterials Tick·SettleAssets, self-test 247·갤러리 단계 294, 캡처 다시 배치). 개정 30(2026-12-09 — 41.16절 AB4b 갤러리 세부: T_UiSample 네 사분면, GalleryMaterials가 T_UiSample을 미리 상주시켜 Tick 반복이 lane 표지로 결정적으로 끝남, SettleAssets 상한, 준비 callback, 캡처는 배치 → SettleAssets → 다시 배치). 개정 29(2026-12-09 — 41.16절 AB4 위젯 세부: ImageWidget이 보관한 동적 머티리얼은 만든 에셋을 기억해 요소를 다시 만들 때 다시 넣고, resource를 바꿔 요소가 놓으면 위젯도 놓음, 요소 없으면 NotReady). 개정 28(2026-12-09 — 41.16절 AB3 세부: 머티리얼 에셋은 WorldIntegration MaterialRenderCache를 재사용해 Material·MaterialInstance를 받고(UE UMaterialInterface), MaterialRenderInfo에 칸별 텍스처 에셋 id를 더하며, MakeUiMaterialDesc는 Material·RenderMaterialDesc 두 입구). 개정 27(2026-12-08 — 41.16절 설계 교차 검증 반영: lease는 소멸·키 변경까지(UE), 해석기 생존 표지, 해석기는 UiFramework(동적 머티리얼), PrepareLayout 앞 Revision 다시 측정, 늦게 단 해석기·창 집합, Texture2D·자리표시 거부, 매니페스트 종류 판정, handle 교체 제외, 호스트 Tick 순서). 개정 26(2026-12-08 — 에셋 brush 설계 41.16절: b5 3항이 미룬 머티리얼·텍스처 에셋 brush와 쿠킹 텍스처를 바깥 UI 텍스처로 잇는 길, 단계 AB1–AB4). 개정 25(2026-12-08 — b7b2 세부, 41.15절: 머티리얼 진단 API·판정 형식, 로그 수 sink, 기본 머티리얼·텍스처 실패 대체, tint·모르는 id 로그 한 번, GPU 캐시 정리, 모양별 파이프라인, 쿠킹 없는 코드 desc tint). 개정 24(2026-12-08 — b7b를 b7b1(갤러리 묶음·픽셀 self-test·스냅샷)과 b7b2(렌더러 머티리얼 진단·기본 머티리얼·대체 경로·b3b 미룬 시험)로 나눔, 41.15절). 개정 23(2026-12-08 — b7a 구현 기록, 41.15절: 엔진 문맥 이중 초기화 없음, RendererShaders 시작 비용 측정, GalleryContent README). 개정 22(2026-12-07 — b7 설계 교차 검증 반영, 41.15절: 머티리얼 시간은 프레임당 하나·원점 기준, 이름 pool, 엔진 문맥 수명·Release, 낡은 쿠킹 FAIL, self-test 판정 보강). 개정 21(2026-12-07 — b7 세부 설계, 41.15절: b7a 콘텐츠·적재·호스트 머티리얼 시간, b7b 갤러리·self-test, 자리표시 텍스처, RendererShaders 모든 구성). 개정 20(2026-12-07 — b6 구현·리뷰 반영, 41.14절 8항: 연결 실패 Warning은 그리기 때, 보내기 실패 문구 분리, SurfaceRecorder 경로 시험). 개정 19(2026-12-07 — b6 설계 교차 검증 반영, 41.14절: GetBlendMode·artifact 블렌드 일치, 같은 값 setter no-op, 요소 소멸·효과 교체 때 우리 표면 id만 비움, 보내기 오류는 연결 성공, 정점 색은 셰이더가 곱함·UE 알파 제곱 차이, 진단 열쇠). 개정 18(2026-12-07 — b6 세부 설계, 41.14절: MaterialBrush 블렌드, OffscreenLayer effect material·텍스처 파라미터(None이면 유일한 Texture 파라미터), 연결 실패·블렌드·죽은 렌더러 Warning 한 번, premultiplied 정점 색, OffscreenLayerWidget AnimatedMaterial). 개정 17(2026-12-07 — b5 설계 교차 검증 반영, 41.13절: 이름 pool WrongContext, restore best-effort·mask 칸만, 처음 값은 첫 적용 때, Scalar·Vector 혼합 TypeMismatch, UE restore는 머티리얼 객체 단위). 개정 16(2026-12-07 — b5 세부 설계, 41.13절: ImageWidget MaterialBrush, Widget::AnimatedMaterial, 머티리얼 파라미터 트랙 채널(Scalar·Vector R/G/B/A + 파라미터 이름), 트랙 검사 공용화, 재생 중 brush 교체 재해석). 개정 15(2026-12-07 — b4 세부 설계, 41.12절: DynamicMaterialInstance, 공용 파라미터 복사·값 묶음, 갱신 묶기는 렌더러(RecordWindows가 Flush), 보류 갱신은 다시 그리기, MaterialBrush 수명 표지·런타임 텍스처 칸, 렌더 표 공간 부모, Image::SetMaterialBrush — DynamicMaterial은 asset brush 때). 개정 14(2026-12-07 — b3b 구현 세부, 41.11절: 첫 AddPasses가 문맥 설치, 프레임 정리 순서, 명령별 미리 풀기, Tint 그리기, 시간은 대상마다 복사). 개정 13은 b3a 구현·리뷰 반영(41.11절: 표 Create가 놓친 해제를 대체, 발급자 소멸 때 표 Clear). 개정 12는 b3 설계 교차 검증 반영(41.11절 — 텍스처 칸 값 셋·오프스크린 블렌드 표·프레임은 id만), 개정 11은 b2 리뷰 반영(41.10절 — 머티리얼 칸은 부르는 동안만 빌리고 렌더러가 복사), 개정 10은 b3 세부 설계(41.11절), 개정 9는 b1·b2 구현과 리뷰 반영(41.10절), 개정 8은 b 설계 교차 검증 반영(41.9절), 개정 7은 b 설계(41.4절), 개정 6은 a3b 구현(41.8절), 개정 5는 a3b 설계 구체화(41.3절 a3b), 개정 4는 a3a 구현(41.7절), 개정 3은 a2(41.6절), 개정 2는 a1(41.5절), 개정 1은 설계. 이 장이 UW4u의 기준이다.
- 범위: 15장 빈칸 G4(필터 식·필터 칩·검색 콤보)·G5(알림 toast)·G6(모달·대화상자)와 9장 UW4u(UI 머티리얼 연결)다.
- 나눔:
  - UW4u-a는 머티리얼이 필요 없는 편집 부품이다(ToolElements). a1 거르기, a2 알림, a3 모달·대화상자.
  - UW4u-b는 머티리얼 연결이다. 머티리얼 `UserInterface` 영역 번역·쿠킹은 MaterialSystem MS2·MS3에서 끝났다(15장 MS7 행). b는 UI 그리기 쪽이고 설계는 41.4절이다(b1–b7).

## 절 목차

- [41.1 UW4u-a1 거르기(G4)](41.01-A1Filtering.ko.md)
- [41.2 UW4u-a2 알림(G5)](41.02-A2Notifications.ko.md)
- [41.3 UW4u-a3 모달·대화상자(G6)](41.03-A3ModalDialogs.ko.md)
- [41.4 UW4u-b UI 머티리얼(9장 UW4u)](41.04-UiMaterial.ko.md)
- [41.5 a1 구현 중 정한 것(개정 2)](41.05-A1Decisions.ko.md)
- [41.6 a2 구현 중 정한 것(개정 3)](41.06-A2Decisions.ko.md)
- [41.7 a3a 구현 중 정한 것(개정 4)](41.07-A3aDecisions.ko.md)
- [41.8 a3b 구현 중 정한 것(개정 6)](41.08-A3bDecisions.ko.md)
- [41.9 b 설계 교차 검증 반영(개정 8)](41.09-MaterialDesignReview.ko.md)
- [41.10 b1·b2 구현 중 정한 것(개정 9·11)](41.10-B1B2Decisions.ko.md)
- [41.11 b3 세부 설계(개정 10·11·12·13·14)](41.11-B3Design.ko.md)
- [41.12 b4 세부 설계(개정 15)](41.12-B4Design.ko.md)
- [41.13 b5 세부 설계(개정 16·17)](41.13-B5Design.ko.md)
- [41.14 b6 세부 설계(개정 18·19·20)](41.14-B6Design.ko.md)
- [41.15 b7 세부 설계(개정 21·22)](41.15-B7Design.ko.md)
- [41.16 에셋 brush 설계(b5 3항 후속, 개정 26–31)](41.16-AssetBrushDesign.ko.md)
- [41.17 UI 머티리얼 noise 시스템 텍스처(개정 34)](41.17-NoiseSystemTextures.ko.md)
- [41.18 UI 밖에서 바뀐 텍스처 내용의 다시 그리기(개정 35, 36)](41.18-TextureContentRepaint.ko.md)
