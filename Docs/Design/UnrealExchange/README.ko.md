# Unreal 교환 형식과 추출 플러그인 설계

기준일: 2027-01-03, 개정 118(IK Retargeter의 미리 보기 값 — 26.4절). 개정 117(파생 AnimMontage 임포트 — 21.9절). 개정 116(글꼴 노드 번역과 남은 글꼴 에셋 교환 UX16 — 14절). 개정 115(grass 종류의 WPO 끄기 거리 — 24.2절). 개정 114(RenderTrace 물리 재질 출력 노드 — 8.7절 15번, 19.3절). 개정 113(마스크 시험에 여러 층·UDIM 그림의 거부 — 19.7절). 개정 112(머티리얼과 인스턴스의 Polyte 대체 머티리얼 — 8.7절). 개정 111(Control Rig와 애니메이션 속성의 golden, RBF 노드 — 12.3절, 28.10절, 28.13절). 개정 110(Control Rig의 재임포트 알림과 보고 — 10.2절, 28.5절). 개정 109(Control Rig의 모듈과 조립 rig — 28.3절, 28.12절). 개정 108(Control Rig의 함수와 접은 그래프 — 28.5절, 28.9절, 28.11절). 개정 107(Control Rig 노드 표의 문법과 옮기지 않는 노드 — 28.7절, 28.8절, 28.10절, 28.14절). 개정 106(Control Rig 그래프 변환의 리뷰 반영: 베끼는 때, 반복이 끝난 뒤의 값, 오차 안의 비교 — 28.6절–28.8절). 개정 105(Control Rig 그래프 변환의 뼈대 — 28.5절–28.9절). 개정 104(그래프의 타입 맞추기 — 28.8절). 개정 103(Control Rig 임포터의 리뷰 반영 — 28.3절, 28.4절). 개정 102(Control Rig 임포터의 계층, 컨트롤, 커넥터, 변수 — 28.4절, 28.5절). 개정 101(UE Control Rig 설계 — 28장). 개정 100(애니메이션 속성 — 7.1절 10번, 7.2절 9번, UE 자기 시험 전). 개정 99(물리 재질 마스크 golden — 19.7절). 개정 98(스킨 메시 샘플링 영역과 LOD 균등 샘플링 flag — 6.4절 3번·4번, 스킨 메시 임포터 버전 2). 개정 97(물리 재질 마스크 — 19.4–19.7절). 개정 96(정적 메시의 변위 텍스처 — 5.5절 4번). 개정 95(변위 설정 — 8.7절 7번). 개정 94(스킨 메시 LOD 설정 에셋 — 27장). 개정 93(스킨 메시 LOD의 우선 섹션과 Bake Pose — 6.4절). 개정 92(UE IK Retargeter — 26장). 개정 91(UE IK Rig — 25장). 개정 90(`GrassVarieties`의 Rocks 필드 이름 — 24.2절). 개정 89(지형 grass 노드의 `GrassType` 참조 — 8.7절 15번). 개정 88(grass 종류 리뷰 반영 — 0과 음수 배율, 24.2절, 미빌드). 개정 87(지형 grass 종류 UX13 — 24장, 미빌드). 개정 86(블렌드 모드 `TranslucentColoredTransmittance` — 8.8절). 개정 85(애니메이션 블렌드의 편집기 전용 값 — 23장). 개정 84(섹션·이벤트의 연결 방법 — 21.4절). 개정 83(AnimMontage의 동기 그룹 — 21장). 개정 82(스킨 메시의 커브 정보 `data.curves` — 6.3절 3번, 6.4절 2번). 개정 81(천의 시뮬레이션 정점 색 — 20.2절 2번). 개정 77(애니메이션 블렌드 구현 — 23장, golden 묶음 `GoldenBlend` — 12.3절). 개정 76(애니메이션 블렌드 설계 — 23장, `BlendMask` 프로필 임포트 — 21.8절). 개정 80(물리 에셋 UX12 — 22장). 개정 75(AnimMontage가 든 golden 묶음과 UE 위치 비교 — 12.3절). 개정 74(컴포지션 임포트 경고 코드 — 21.5절). 개정 73(시간 늘이기 커브 임포트 — 21.6절). 개정 72(천 추출 UX10a와 golden 천 묶음 — 20.1절·12.3절). 개정 71(옛 핀 모드 출력을 결과 노드 고전 핀에 바로 잇기 UX11 — 8.7절 6번). 개정 70(본별 블렌드 프로필과 관성 블렌드 임포트 ACM11a3 — 21.8절). 개정 68(ACM9 리뷰 반영 — 9.3절·21장). 개정 67(애니메이션 컴포지션 — 21장, `CurveFloat`·AnimMontage 추출과 임포트 ACM9b–ACM9d). 개정 66(슬롯 그룹 임포트 ACM9a). 개정 65(재임포트 결과 변화 UX6b3 — 8.9절 10번). 개정 64(지형 머티리얼 노드 — 8.7절 15번). 개정 63(옛 루트를 결과 노드 고전 핀에 바로 잇는 후속 UX11 — 8.7절 6번). 개정 62(천 데이터 — 20장, UX10a·UX10b, 천 시뮬레이션 CXR5). 개정 61(UX6b2 리뷰 반영 — 8.9절 10번). 개정 60(UX6b2 착수 — 8.9절 10번). 개정 59(UX6b1 리뷰 반영 — 8.9절 10번). 개정 58(UX6b1 착수 — 8.9절 10번). 개정 57(UX4b2 리뷰 반영 — 8.7절 14번). 개정 56(UX4b2 착수 — 8.7절 14번). 개정 55(UX4b1b3b2 리뷰 반영 — 8.7절 14번). 개정 54(UX4b1b3b2 착수 — 8.7절 14번). 개정 53(Substrate 한도 실패·UXR13 충족 — 8.8절 9번). 개정 52(UX4b1b3b1 리뷰 반영 — 8.7절 14번). 개정 51(UX4b1b3b1 착수 — 8.7절 14번). 개정 50(함수 표시 문구의 LZ5 규칙 — 8.7절 14번). 개정 49(UX4b1b3a 리뷰 반영·추출기 함수 갱신 — 8.6절 12번). 개정 48(충돌 상자 크기 하한 — 5.5절 9번). 개정 47(UX4b1b3a 착수 — 8.7절 14번). 개정 46(UX5b2 착수 — 8.8절 9번). 개정 45(UX5b1 착수 — 8.8절 8번). 개정 44(UX4b1b4b — UXR14 판정, 8.7절 14번). 개정 43(머티리얼 물리 재질 참조 UX9c — 19.3절). 개정 42(물리 재질 임포트 UX9b — 19.2절). 개정 41(물리 재질 추출 UX9a — 19장). 개정 40(물리 재질 단계 UX9a–c). 개정 39(콘텐츠 해시 BLAKE3 전환 — 묶음 형식 v2, Rocks 리더·fixture는 CH-B3b1, 플러그인 쓰기·재내보내기·머티리얼 노드 id는 CH-B3c). 개정 25(UX4b 명세 — 8.7절). 개정 24(UX8b 명세 — 7.2절). 개정 23(UX7a2·UX7b 명세 — 6.3절 13번·6.4절). 개정 22(UX3b 명세 — 5.5절). 개정 21(10.3절 오류 값 — `CorruptData` 이전). 개정 20(UX2b2 구현 — 텍스처 임포트 완료). 개정 19(UX2b1 구현 — 10.6절·4.6절). 개정 18(UX2b 명세 — 10.6절 종류별 임포트 공통, 4.6절 텍스처 임포트, UX2b1·UX2b2로 나눔). 개정 17(10.4절 14번 SCC를 Core 공용 `algo::ForEachStrongComponent`로 — 중복 유틸리티 제거, 동작 같음). 개정 16(UX1c 설계 — 임포트 계획·`--only` 닫힘·기존 에셋 조회·종류별 임포터 표·`asset-import-unreal`, 10.5절; A2f 프레임워크에 없는 네 가지를 요구 UXR8–UXR11로 넘김, 13절). 개정 15(UX 묶음 리뷰 반영 — 퇴화 다각형 자기 변, 옛 경로 soft 참조, 원본 복제 실패·스킨 inline reduction·영향 12개 초과, golden 묶음 12.3절, 리더 상한·일반 파일·플러그인 error). 개정 14(UX4를 UX4a·UX4b로 나눔, UX4a 머티리얼 계열 추출 — 8.6절). 개정 13(UX8을 UX8a·UX8b로 나눔, UX8a 애니메이션 클립 추출 — 7.1절). 개정 12(UX7을 UX7a·UX7b로 나눔, UX7a 스켈레톤·스킨 메시 추출 — 6.3절). 개정 11(UX3a 정적 메시 추출 — 5.4절). 개정 10(UX2·UX3을 추출 UX2a·UX3a와 임포트 UX2b·UX3b로 나눔, UX2a 텍스처 추출 — 4.5절). 개정 9(UX1b UE 플러그인 골격 구현 — 11.7절). 개정 8(UX1b를 UE 플러그인 골격 UX1b와 Rocks 임포트 연결 UX1c로 나눔). 개정 7(UX1a coverage 100% — 10.4절 끝 시험과 coverage 문단). 개정 6(UX1a 리더·경로 대응·임포트 순서 구현 — 10.4절, 3.4·3.5절 정렬·의존 `class`). 개정 5(UX1을 UX1a·UX1b로 나눔). 개정 4(UXR5 경계 정책 검사 구현 — 11.1절). 개정 3(13절 요구를 다른 문서에 반영하고 상태 열을 더함, 태그 키 이름). 개정 2(교차 검증 반영 — 18절). UE 에디터에서 텍스처·정적 메시·스켈레톤·스킨 메시·애니메이션 클립·머티리얼을 꺼내 Rocks 에셋으로 가져오는 경로를 정한다. 경로는 세 부분이다. UE 쪽 추출 플러그인 `RocksExport`, 둘 사이의 교환 형식 **Unreal 교환 묶음**, Rocks 쪽 임포터 플러그인 `UnrealExchange`다.

> **콘텐츠 해시 전환([ContentHash](../ContentHash.ko.md), 2026-12-02).** 콘텐츠 주소·동일성 판정 해시(교환 묶음 blob 이름·해시, 경로 해시 접미, MeshDescription digest)는 `ContentHash`(BLAKE3-256, 32 byte)다. 묶음 형식은 v2다(v1은 SHA-256 blob 이름 — 하위 호환 없음). Rocks 리더·경로 대응·시험 fixture 4개는 CH-B3b1에서 바꿨고(fixture는 blob 이름·참조만 다시 계산), 플러그인이 UE `FBlake3`로 v2를 쓰는 것(11.3절)과 플러그인 자기 시험, golden 세 묶음 재내보내기, 머티리얼 그래프 노드·그래프 id(8.7절 14번 2 — `ContentHasher`)는 CH-B3c에서 바꿨다. 외부 무결성·프로토콜 SHA-256(CH5)과 충돌을 피해 고정 유도하는 파라미터 id(8.7절 14번 7 — 인스턴스 override 키)는 SHA-256으로 남는다.

- 배경: 사용자 지시(2026-11-19). 엔진 시험을 위해 UE에서 쓰던 콘텐츠를 Rocks로 가져온다. `.uasset`을 직접 해석하는 방식은 어려움이 많으므로 UE 플러그인이 Rocks가 읽을 수 있는 형태로 추출한다.
- 받는 쪽 자료구조: 텍스처는 [에셋 시스템](../AssetSystem/12-Textures/README.ko.md) 12절, 머티리얼은 [머티리얼 시스템](../MaterialSystem/README.ko.md) 4절, 메시·스켈레톤·애니메이션은 [메시·스켈레톤·애니메이션 에셋](../MeshAnimationAssets/README.ko.md)이 정한다. 이 문서는 추출과 대응만 다룬다.
- UE 근거: UE 5.8.4(`release`, commit `f45729c0b6f0`, 로컬 클론 `C:\github\UnrealEngine`). 경로 약어: `E/` = `Engine/Source/Runtime/Engine`, `EP/` = `E/Public`, `RT/` = `Engine/Source/Runtime`, `Ed/` = `Engine/Source/Editor/UnrealEd`, `Dev/` = `Engine/Source/Developer`.
- 좌표·단위는 UE와 Rocks가 같다(왼손, +Z 위, cm, 도). 교환 경로 어디에도 좌표 변환을 두지 않는다.
- 착수 시점은 사용자가 정한다. Rocks 쪽 임포트는 받는 에셋 타입의 단계(A5 텍스처, MA 메시·애니메이션, MaterialSystem MS3·MS6)가 끝나야 가능하다(14절). UE 플러그인은 Rocks 구현 순서와 무관한 별도 코드다.

## 목차

- [1. 결정 요약](01-Summary.ko.md)
- [2. 범위](02-Scope.ko.md)
- [3. 교환 묶음 형식](03-BundleFormat.ko.md)
- [4. 텍스처](04-Textures.ko.md)
- [5. 정적 메시](05-StaticMesh.ko.md)
- [6. 스켈레톤·스킨 메시](06-SkeletonSkinned.ko.md)
- [7. 애니메이션 클립](07-AnimationClip.ko.md)
- [8. 머티리얼](08-Material.ko.md)
- [9. 식별·경로·의존](09-IdentityPaths.ko.md)
- [10. Rocks 쪽 임포터 `UnrealExchange`](10-RocksImporter.ko.md)
- [11. UE 플러그인 `RocksExport`](11-UePlugin.ko.md)
- [12. 시험](12-Tests.ko.md)
- [13. 다른 문서에 반영할 요구](13-Requirements.ko.md)
- [14. 단계](14-Stages.ko.md)
- [15. 결정 사항](15-Decisions.ko.md)
- [16. 미확인 항목](16-Unverified.ko.md)
- [17. 개정 이력](17-Revisions.ko.md)
- [18. 교차 검증 기록(개정 2)](18-CrossValidation.ko.md)
- [19. 물리 재질과 마스크(개정 40–41, 95)](19-PhysicalMaterial.ko.md)
- [20. 천 데이터(개정 62)](20-Clothing.ko.md)
- [21. 애니메이션 컴포지션(개정 66–73)](21-AnimationComposition.ko.md)
- [22. 물리 에셋(개정 80)](22-PhysicsAsset.ko.md)
- [23. 애니메이션 블렌드(개정 76)](23-AnimationBlend.ko.md)
- [24. 지형 grass 종류(개정 87)](24-GrassType.ko.md)
- [25. IK Rig(개정 91)](25-IkRig.ko.md)
- [26. 포즈 리타깃(개정 92)](26-PoseRetarget.ko.md)
- [27. 스킨 메시 LOD 설정 에셋(개정 94)](27-SkeletalMeshLodSettings.ko.md)
- [28. Control Rig(개정 111)](28-ControlRig/README.ko.md)
