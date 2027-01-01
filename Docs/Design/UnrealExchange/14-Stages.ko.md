## 14. 단계

ID는 이 문서가 부여한다(UX). 고정 구현 순서를 바꾸지 않으며 착수는 사용자가 정한다. 사용자 지시(2026-11-21 "진행 가능한거부터")에 따라 UX1의 Rocks 리더 부분을 UX1a로 떼어 먼저 한다. UE 플러그인은 소스 빌드 없이 Launcher 설치판을 C:에 받아 빌드한다(사용자 결정 2026-11-20). 사용자가 UE 5.8.4 설치판을 받았으므로(2026-11-22) UX1의 UE 쪽을 UX1b로, Rocks 임포트 연결을 UX1c로 나눈다. UX2 이후 단계도 UE 추출 쪽은 Rocks 리더 왕복으로 검증해 Rocks 임포트(에셋 시스템 A2f–A5·MA b 단계)보다 먼저 할 수 있다. 그래서 텍스처·정적 메시는 추출(UX2a·UX3a, UE)과 임포트(UX2b·UX3b, Rocks)로 나눈다(개정 10, 사용자 지시 "진행 가능한거부터"). 스켈레톤·스킨 메시도 같이 UX7a·UX7b로, 애니메이션 클립도 UX8a·UX8b로 나눈다(개정 12·13).

| 단계 | 쪽 | 내용 | 선행 |
|---|---|---|---|
| UX1a | Rocks | 묶음 형식 v1 리더·검증(JSON 스키마·blob SHA-256·크기), 경로 대응·이름 보정, 위상 정렬(SCC), 손으로 만든 묶음 fixture와 변조 시험 — 에셋 DB에 쓰지 않는 부분. **구현**(2026-11-21, 10.4절) | MA1(원본 메시 형태 확인용), 엔진 플러그인 빌드 지원(BuildTargets 3.6절) |
| UX1b | UE | 플러그인 골격(11절 — Editor 모듈, commandlet `-run=RocksExport`, 메뉴, 묶음 writer, 자체 SHA-256, 숫자 서식, UPROPERTY 덤프, 닫힘, redirector)과 에셋 JSON 공통부. 설치판 엔진에 대고 `RunUAT BuildPlugin`으로 빌드하고, 엔진 콘텐츠를 내보낸 묶음을 UX1a 리더로 읽어 왕복 검증한다(에셋 종류별 본문은 UX2 이후). **구현**(2026-11-22, 11.7절) | UX1a, UE 5.8 Launcher 설치판(C:) |
| UX1c | Rocks | 임포트 계획과 명령(10.5절): `--only` 닫힘, 기존 에셋 조회 `ExchangeIndexLookup`(태그 `UnrealExchange.ObjectPath`·`FormerPaths`), 재임포트 대상 경로, 종류별 임포터 표와 실행 순서·실패 전파, Commandlet 명령 `asset-import-unreal`(`--dry-run` 포함) 등록. 실제 에셋 쓰기(종류별 임포터)는 UX2b 이후이고 그 전제 프레임워크 보강은 UXR8–UXR11 | UX1b, A2f |
| UX2a | UE | 텍스처 추출(4절 — 원본 mip 사슬 blob, 형식·감마·손실 원본 표시, 설정 덤프). Rocks 리더 왕복(묶음·blob 검사)과 UE 자기 시험(blob과 `FTextureSource` 원본 대조)으로 검증한다. **구현**(2026-11-22, 4.5절) | UX1b |
| UX2b1 | Rocks | 종류별 임포트 공통 틀(10.6절 — 에셋 문서 byte 읽기·blob 검사·계획의 묶음 밖 대상 id·옵션 struct·설정 번역 틀)과 텍스처 순수 변환(4.6절 2·3번 — 원본 형식 대응, 설정 표), 새 진단 `UnsupportedSourceLayout`·`GammaMismatch`. **구현(2026-11-26)**: 묶음 리더 공용화(동작 불변), `ExternalTarget`, 플러그인 첫 리플렉션 타입(옵션 struct·`UnrealExchange.rocksids.json`), 설정 번역 틀·텍스처 표 73행, 원본 변환, 엔진 콘텐츠 설정 fixture(`Tests/Settings/EngineTextureSettings.json` — `AssetImportData` 본문을 뺀 사본), 시험 21개, 리뷰 반영(실패 때 view 비우기, 감마 번호를 UE `EGammaSpace` 순서로, Guid는 Core 서식, PerPlatform 형식 판정) | UX2a, UX1c, A5, UXR8·UXR9 |
| UX2b2 | Rocks | 텍스처 임포트(4.6절 — A2f 임포터 다섯, 종류별 임포터, 감마 대조, 제품 Commandlet 연결, 서비스·명령·C# 시험). **구현(2026-11-26)**: 선행 A2f5 태그 접두(AssetSystem 7.1절 21 — 교환 임포터들이 `UnrealExchange` 접두), `UnrealTextureImporter`(+Set)·`ExchangeTextureKind`, 명령의 상대 묶음 경로를 절대 경로로(공용 `AbsoluteCommandPath`), 제품 Commandlet 연결(호스트가 UnrealExchange 모듈을 시작해 옵션 타입 등록), Basic fixture 텍스처 둘을 4.5절 스키마로, 시험(명령 흐름·이름 바꾸기 세 번·차원 클래스·비ASCII·묶음 밖 참조·blob 교체·감마, A2f 임포터 거부·경고, C#), 리뷰 반영 — UX2b 완료 | UX2b1 |
| UX3a | UE | 정적 메시 추출(5절 — `source`·`prepared`·생성 LOD·충돌, 5.2절 `MeshSource` 기록). Rocks 리더 왕복과 MA1 `MeshSource` 적재·검증으로 확인한다. **구현**(2026-11-22, 5.4절) | UX1b |
| UX3b1 | Rocks | 정적 메시 순수 변환(5.5절 1–9번 — 기록 적재 `LoadExchangeMeshSource`·모드·LOD와 에셋 설정·슬롯·섹션·소켓·충돌 → `StaticMeshImportSpec`), 설정 번역 행의 `rocksKey`, 경고 `UnrealNameNormalized` | UX3a, UX2b, MeshAnimationAssets MA2b–MA3 |
| UX3b2 | Rocks | 정적 메시 임포트(5.5절 10–12번 — A2f 임포터 `unreal_static_mesh`, 종류별 임포터 일반화 `ExchangeServiceKind`, 옵션 `meshNormals`, 제품 연결, 명령·C# 시험) | UX3b1, UXR11(complex collision 메시 순환은 계획이 `HardCycle`로 막는다) |
| UX4a | UE | 머티리얼·인스턴스·함수·컬렉션 추출(8.1·8.2절 — 그래프·출력 핀·인스턴스 `resolved`·설정 덤프, Substrate 그래프도 그대로 덤프). Rocks 리더 왕복과 그래프 구조 불변식으로 확인한다. **구현**(2026-11-22, 8.6절) | UX1b |
| UX4b1a | Rocks | 머티리얼 설정 번역(8.7절 7번 "구현에서 정함" — `ExchangeMaterialSettingRows`, 행 묶음·`Flatten`·`EnumMap` 없는 값(10.6절 8번), `traits`·`usage`·`preview`). 그래프와 무관해 UXR·MS6 전에 먼저 한다(개정 32) | UX4a, MaterialSystem MS3b |
| UX4b1b1 | Rocks | 머티리얼 그래프 순수 변환(8.7절 14번 "UX4b1b 착수 세부" — 노드 찾기·id·속성·핀·연결·mask·상수·출력·파라미터 맞춤·잠정 구조 도달 판정·검증). **착수**(2026-12-01) | UX4b1a, UXR12(UXR13은 별칭 표, UXR18 전에는 속성 집합의 비DefaultLit 거부) |
| UX4b1b2 | Rocks | A2f 임포터 `unreal_material`(8.7절 14번 UX4b1b2 착수 세부 — 옵션 `substrate`, 참조·`PreviewMesh`, Material 쓰기, 스키마 진단, 재임포트, 명령). **착수**(2026-12-01) | UX4b1b1, UX2b |
| UX4b1b3a | Rocks | 함수 호출·컬렉션 노드, 함수 그래프, 함수·컬렉션 임포터(8.7절 14번 UX4b1b3a — 개정 47) | UX4b1b2, MaterialSystem MS6, UXR16 |
| UX4b1b3b1 | Rocks | 함수 인스턴스 임포터·override 키 펼치기(8.7절 14번 UX4b1b3b1 — 개정 51) | UX4b1b3a |
| UX4b1b3b2 | Rocks | 검증 번역(`MaterialTranslationFailed` — 함수 안 Substrate 한도 포함)·8번 함수 쪽 값 맞춤(8.7절 14번 UX4b1b3b2 — 개정 54) | UX4b1b3b1 |
| UX4b1b4a | Rocks | 하위 그래프(8.7절 14번 UX4b1b4a — `Composite`·`PinBase` → `Graph.Collapsed`, 핀 reroute → 경계 핀). **착수**(2026-12-01) | UX4b1b1, MaterialSystem 하위 그래프 평탄화(개정 56) |
| UX4b1b4b | Rocks | 결과 판정을 UXR14로 교체(8.7절 14번 8). **구현(2026-12-04, 개정 44 — 8.7절 14번 UX4b1b4b)** | UX4b1b4a, UXR14 |
| UX4b2 | Rocks | 머티리얼 인스턴스(8.7절 14번 UX4b2 착수 세부 — 개정 56, 11·12번 — 레이어는 MaterialSystem MS7a 뒤 11번 규칙 — override 키, trait override, 결과 따름, `resolved` 대조는 MS4 뒤). 물리 재질 override `bOverridePhysMaterial`·`PhysMaterial` → `overridePhysicalMaterial`·`physicalMaterial`(19.3절 3번 — `ImportReferenceField`, 개정 43) | UX4b1b3b1, MaterialSystem MS6(대조는 MS4), UX9c |
| UX5a | UE | 속성 집합 머티리얼의 `FrontMaterial` 핀 덤프, Substrate 시험 프로젝트 `HostSubstrate`, golden `M_GoldenSubstrate`·`M_GoldenSubstrateAttributes`·`GoldenSubstrate.rxbundle`, 자기 시험 `RocksExport.SubstrateExtraction`(8.8절 6번). **명세**(2026-11-27, 8.8절). **구현**(2026-11-27, 8.8절 6번 "구현" — 미확인 두 항목은 개정 29에서 원본으로 확인) | UX4a |
| UX5b1 | Rocks | Substrate 모드·출력·설정(8.8절 8번 1–5 — 모드 판정, 개별 핀 FrontMaterial → `Output.Surface`, 잇는 칸 표, 뿌리, ShadingModel 무시, `InactiveMaterialPin`) | UX5a, UX4b1b2, UXR17 |
| UX5b2 | Rocks | Substrate 나머지(8.8절 9번 — 속성 집합 FrontMaterial `SetAttributes` 삽입, 핀 별칭, `bUseSSSDiffusion`, 한도 경고 `SubstrateLimitExceeded`, Toon·Decal 시험) | UX5b1 |
| UX6a | UE | 굽기(8.9절 1·2번 — `-BakeMaterials`·`-BakeSize`, `FRocksMaterialBaker`, `data.baked`, `environment`, 자기 시험 `RocksExport.MaterialBaking`, Rocks 리더 구조 검사). **명세**(2026-11-27, 8.9절). **구현**(2026-11-27 — 8.9절 9번) | UX4a |
| UX6b | Rocks | 굽기 대체(8.9절 10번 — UX6b1 결과 3번·태그, UX6b2 결과 2번, UX6b3 재임포트 결과 변화; 8.9절 3–8번 — 결과 2번 구운 표면 그래프·보조 출력 텍스처·경로 충돌 계획 검사, 결과 3번 `MaterialSample` 그래프, 결과 태그, 인스턴스, 재임포트) | UX6a, UX4b2, UX2b, UXR15 |
| UX7a | UE | 스켈레톤·스킨 메시 추출(6절 — 본 계층·커브, 스킨 가중치·morph, 생성 LOD 복원). Rocks 리더 왕복과 MA4a 스켈레톤 검증·병합 판정, MA5a 스킨 빌드로 확인한다. **구현**(2026-11-22, 6.3절) | UX3a |
| UX7a2 | UE | 스킨 메시 머티리얼 슬롯 `data.materials`(6.3절 13번 — transient `Materials`), 자기 시험, golden 다시 내보내기 | UX7a |
| UX7b1 | Rocks | 스켈레톤·스킨 메시 순수 변환(6.4절 1–7번 — `ExchangeSkeleton`·`ExchangeSkeletalMesh`, 설정 행 `EnumMap`, 공용 `ExchangeMeshCommon`) | UX7a2, UX3b, MA4b–MA5 |
| UX7b2 | Rocks | 스켈레톤·스킨 메시 임포트(6.4절 8–10번 — A2f `unreal_skeleton`·`unreal_skeletal_mesh`, 종류별 임포터·제품 연결, 명령·C# 시험) | UX7b1, UXR8–UXR10 |
| UX8a | UE | 애니메이션 클립 추출(7절 — 본 트랙·커브·이벤트·동기 마커). Rocks 리더 왕복과 MA6a 원본 검증·샘플링·쿠킹 v1 변환으로 확인한다. **구현**(2026-11-22, 7.1절) | UX7a |
| UX8b | Rocks | 애니메이션 클립 임포트(7.2절 — `ExchangeAnimationClip`, 커브 열거·플래그 대응, 이벤트 속성 버림 경고, A2f `unreal_anim_sequence`) | UX8a, UX7b, MA6, UXR8–UXR10 |
| UX9a | UE | **구현(2026-12-02, 개정 41 — 19.1절)** 물리 재질 추출(개정 40 — 물리 세션 rocks-06 요청, PhysicsModule 7.1.32절): `UPhysicalMaterial`을 범위 안 종류로 내보낸다(설정 UPROPERTY 덤프, 의존). golden에 물리 재질 하나와 그것을 쓰는 머티리얼·인스턴스를 더하고 다시 내보낸다. UE 자기 시험 | UX1b |
| UX9b | Rocks | 물리 재질 임포트(개정 40): 종류별 임포터 `unreal_physical_material` → Rocks `PhysicalMaterial`(PhysicsAssets — 필드·기본값은 UE와 같다, 19d637085). 1:1 대응은 Friction·StaticFriction·Restitution·Density·RaiseMassToPower·FrictionCombineMode·RestitutionCombineMode·Sleep 문턱 셋·SurfaceType이다. Strength·DamageModifier·SoftCollision·BaseFrictionImpulse·override 표지 둘은 `UnsupportedSetting` 경고 뒤 버린다. 서비스·명령 시험. **구현(2026-12-02, 개정 42 — 19.2절)** | UX9a, UX2b1 |
| UX9c | Rocks | 머티리얼 물리 재질 참조(개정 40): 머티리얼 설정 표의 `PhysMaterial` 행을 `Material::physicalMaterial`(Hard ObjectRef) 참조 대입으로, 인스턴스 `bOverridePhysicalMaterial`·`PhysMaterial`을 `overridePhysicalMaterial`·`physicalMaterial`로 바꾼다. `PhysMaterialMask`(와 `PhysicalMaterialMap`·`RenderTracePhysicalMaterialOutputs`)는 `Unsupported` 행으로 남긴다. **구현(2026-12-02, 개정 43 — 19.3절: 머티리얼만, 인스턴스는 UX4b2, 마스크 계열은 `Unsupported` 행)** | UX9b, 물리 PH7b1a |
| UX10a | UE | **구현(2026-12-24, 개정 72)** 천 데이터 추출(20.1절 — 섹션 바인딩 `data.lods[i].clothBindings`, golden 도우미 `URocksExportGoldenLibrary`·묶음 `GoldenCloth.rxbundle`, 자기 시험 `RocksExport.ClothingExtraction`). 천 시뮬레이션 CXR5(CX9c) — 물리 세션 | UX7a |
| UX10b | Rocks | **구현(2026-12-18, 개정 62 — 합성 덤프 시험; golden 대조 2026-12-24, 개정 72)** 천 데이터 임포트(20.2절 — `MeshClothingAssets` 번역, 바인딩, 2.8절 정규화, 경고 `ClothPhysicsAssetMissing`·`ClothLodMapTrimmed`). 합성 천 덤프와 golden 천 묶음(12.3절)으로 시험한다 | UX7b, 천 CX1, MeshAnimationAssets 개정 33(서비스 천 칸) |
| UX11 | Rocks | 옛 루트를 결과 노드 고전 핀으로 바로 잇기(8.7절 6번 — 개정 71). 시험: 핀마다 연결·`UseConstant` 값이 `Material.Output`의 같은 핀에 놓임, 앞 모양과 같은 번역 결과, 상수만 있는 decal은 쓰는 속성 없음, 다섯 영역, 비활성 핀 아래 번역 못 한 노드는 닿지 않음, `MaterialSample`로 읽지 못함(머티리얼 쪽 시험 `MaterialFunctions_MoreCallErrors`) | UX4b, MaterialSystem MS11b |
| UX12a | UE | **구현(2026-12-24, 개정 80)** 물리 에셋 추출(22.1절 — 충돌 끔 쌍·constraint 기본 프로필을 `data`에, golden 천 묶음에 물리 에셋) | UX10a |
| UX12b | Rocks | **구현(2026-12-24, 개정 80)** 물리 에셋 임포트(22.2절 — `unreal_physics_asset`, 정적 메시와 형상 코드 공유) | UX12a, 물리 PH9b |
| UX12c | Rocks | **구현(2026-12-24, 개정 80)** 스킨 메시·천의 물리 에셋 참조(22.3절) | UX12b, MeshAnimationAssets 개정 43 |
| AB7a–AB7d | 양쪽 | **구현(2026-12-25, 개정 77)** 애니메이션 블렌드 추출, 임포트 서비스, 임포터, golden 비교(23.1절) | AnimationBlend AB6 |
| UX13a | UE | 지형 grass 종류 추출(24.1절 — `data.usesQualityLevels`, 자기 시험 `RocksExport.GrassTypeExtraction`, golden `GoldenGrass.rxbundle`) | UX9a |
| UX13b | Rocks | 지형 grass 종류 임포트(24.2절 — `unreal_grass_type`, 값 종류 `PerQualityFloat`·`ReferenceSlots`, Soft 참조, 메시가 없는 grass 종류) | UX13a, 지형 TN11a |
| UX14a | UE | **구현(2026-12-28)** 스킨 메시 LOD 설정 에셋 추출(27.1절)과 golden 묶음 `GoldenLods.rxbundle` | UX12a |
| UX14b | Rocks | **구현(2026-12-28, 개정 94)** 스킨 메시 LOD 설정 에셋 임포트와 메시의 참조(27.2·27.3절 — `unreal_skeletal_mesh_lod_settings`). golden 시험은 UX14a의 묶음을 쓴다 | MeshAnimationAssets MA10c |
| UX15a | UE | 물리 재질 마스크 추출(19.4절 — `PhysicalMaterialMask`, `data.mask`, 자기 시험 `RocksExport.PhysicalMaterialMaskExtraction`)과 golden 묶음 `GoldenMask.rxbundle` | UX9a |
| UX15b | Rocks | 물리 재질 마스크 임포트(19.5절 — `unreal_physical_material_mask`), 머티리얼·인스턴스의 두 칸과 정적 메시의 표지(19.6절) | UX15a, 물리 PH15c |
| UX16a | UE | 글꼴 추출: Offline `Font`의 글자 표·커닝·페이지 텍스처(이미 추출하는 `Texture2D`)와 Runtime 글꼴의 face 자료. 아직 설계 전 | UX2a |
| UX16b | Rocks | 글꼴 임포트: UE 글꼴 → Rocks `Font`, 페이지는 머티리얼이 읽는 `<글꼴>_Page<n>` 패키지로 만든다([MaterialSystem 6.15](../MaterialSystem/06-IR/FontSamples.ko.md)). 끝나면 글꼴 노드와 인스턴스 글꼴 override가 `MissingUnrealDependency` 없이 이어진다. 아직 설계 전 | UX16a, UX4b |
| IK7a, IK7b | 양쪽 | **구현(2026-12-28, 개정 91)** IK rig 추출, 설정 읽기 도구, 임포터 `unreal_ik_rig`(25.1절) | IkRig IK3 |
| RTG9a, RTG9b | 양쪽 | **구현(2026-12-28, 개정 92)** 리타기터 추출, 임포터 `unreal_ik_retargeter`(26.1절) | IK7a, IK7b, PoseRetarget RTG6d |
| IK7c | 양쪽 | **구현(2026-12-28, 개정 92)** golden 묶음 `GoldenRetarget.rxbundle`과 UE 자세 비교(12.3절, 26.7절) | IK7a, IK7b, RTG9a, RTG9b |
| CTR13a | UE | **구현(2026-12-30, 개정 111)** 추출과 노드 목록(28.3절) | ControlRig CTR10 |
| CTR13b | Rocks | **구현(2026-12-29, 개정 102)** 임포터 `unreal_control_rig`와 계층, 컨트롤, 커넥터, 변수(28.4절, 28.5절) | CTR13a의 형식 |
| CTR13c | Rocks | **구현(2026-12-29, 개정 105)** 그래프 변환의 뼈대: 식, 읽는 때, 이벤트와 흐름, 변수, 배열, 옮기지 못한 노드(28.6절–28.9절) | CTR13b |
| CTR13d–CTR13g | 양쪽 | **구현(2026-12-30, 개정 107–111)** 노드 표, 함수, 조립 rig, 재임포트 알림, golden(28.1절) | CTR13c |
