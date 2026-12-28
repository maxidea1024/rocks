# 머티리얼 시스템(MaterialSystem) 설계 — 6.14 MS12 구현 세부(sparse volume texture)

[목차](../README.ko.md) · [6장](README.ko.md)

### 6.14 MS12 구현 세부(sparse volume texture — `MPQ-SparseVolumeTexture` 해소, 개정 152–155·182)

UE 근거:
- lowering은 HT:15906–16167(`SparseVolumeTexture`·`…Parameter`·`…SamplePageTable`·`…SamplePhysicalTileData`·`…Sample`)이다.
- 노드는 ME:21935–22370(Object·ObjectParameter·Sample·SampleParameter)이다.
- 인스턴스 값은 MI:1171(`SparseVolumeTextureParameterValues`), 함수 인스턴스 값은 ME:14993이다.
- 첫 SVT 파라미터는 `HeterogeneousVolumeComponent.cpp:428–458`이다. `GetSparseVolumeTexture`는 `GetAllSparseVolumeTextureParameterInfo` 뒤 `[0]`의 값을 쓴다.

렌더 몫(Renderer 48.10절 — 렌더가 정의하고 push한다):
- `MaterialTextureKind::SparseVolumeTexture` = 7과 검증의 종류 7 받기
- binding 이름 함수 `MaterialTextureName(k, suffix, out)`
- include `SparseVolumeTextureCommon.rsh`
- `RenderMaterialDesc`·`RenderMaterialUpdate`의 `sparseVolumeTextures`, 렌더러 묶기와 없음 binding

에셋 클래스는 Texture 모듈 `SparseVolumeTexture`(추상)·`StaticSparseVolumeTexture`·`AnimatedSparseVolumeTexture`다(48.7절 3). 참조는 추상 기반으로 한다.

| 단계 | 내용 | 선행 |
|---|---|---|
| MS12a1 | 참조 역할 `SparseVolumeTexture`(8)와 SVT 노드 넷의 참조 선언(1항) | 없음 |
| MS12a2 | 끝(1–3항, 10항 a2 몫): `Material::referencedSparseVolumeTextures`, 레이어 표, 인스턴스 override 형, 동기화와 대조, 파라미터 표 번호, 인스턴스 해석, 첫 SVT 파라미터 함수 | 렌더 SVT1 push(에셋 클래스) |
| MS12b | 4–7항, 10항 b 몫: IR 종류 7, IR 연산 넷, 노드 넷 lowering, SVT 사실과 번역 키, 선행 해제, HLSL 생성, 샘플러 셈 | MS12a2, 렌더 SVT4a push(종류 7·include) |
| MS12c | 8–9항, 10항 c 몫: artifact slot 번호, 머티리얼 render cache의 SVT 표, 장면 연결의 SVT 사용자·id, DynamicMaterialInstance, UI 머티리얼 거부 | MS12b |

렌더 SVT1–SVT4b·HV8a는 engine-runtime에 들어왔다(렌더 묶음 512, 2b80a985f — 2026-12-20). MS12a1은 58bdb12dc다. HLSL 생성은 개정 154에서 MS12c에서 MS12b로 옮겼다. lowering만 있고 원문을 못 쓰는 중간 상태를 두지 않기 위해서다. MS12b와 MS12c는 함께 push한다(개정 155). MS12b만 있으면 SVT 머티리얼 쿠킹이 slot 번호를 못 찾아 실패하기 때문이다.

#### 1. 참조(MS12a1·a2)

- **역할.** `MaterialAssetReferenceRole::SparseVolumeTexture` = 8을 더하고 `LastMaterialAssetReferenceRole`을 옮긴다. SVT 노드 넷(Object·ObjectParameter·Sample·SampleParameter)의 `sparseVolumeTexture` 속성을 이 역할로 선언한다(19.4.3절 `AssetReferences`). 이 선언 하나로 Build 의존 hook·쿠킹 참조 동기화·번역 입력 모으기가 노드 이름 없이 SVT를 본다.
- **머티리얼 표.** `Material::referencedSparseVolumeTextures : ObjectRefArray<SparseVolumeTexture>`(Hard)를 둔다. UE `ReferencedTextures`의 SVT 몫이다. UE는 한 배열이지만, Rocks는 slot `texture` 번호 공간이 종류마다 따로라 표를 나눈다(48.10절 2). 채우는 규칙은 `referencedTextures`(12.8절 MS3c)와 같다.
  - 그래프와 함수·레이어 닫힘의 역할 SparseVolumeTexture 참조, 함수 인스턴스 SVT override 대상(3항)을 모은다.
  - AssetId 순이고 중복이 없다. `SyncMaterialReferences`가 채운다.
  - SparseVolumeTexture 파생이 아닌 에셋은 넣지 않는다(Texture 역할의 클래스 규칙과 같다 — 번역이 6항 진단을 낸다).
- **쿠킹의 표.** 쿠킹은 이 표를 그래프에서 다시 만든다(12.8절 개정 184 — 텍스처와 같다). 번역 결과의 SVT slot 에셋(Asset 출처의 id, Parameter 출처의 기본 에셋)은 다시 만든 표의 번호를 쓰므로, 저장된 표가 뒤처져도 쿠킹이 실패하지 않는다.
- **레이어 표.** 레이어 스택 override 인스턴스는 `MaterialInstance::layerSparseVolumeTextures : ObjectRefArray<SparseVolumeTexture>`(Hard)를 둔다. `layerTextures`·`layerSubsurfaceProfiles`와 같은 규칙으로 `SyncMaterialInstanceReferences`가 채운다. `ResolveMaterialReferenceTables`에 `MaterialReferenceTables::sparseVolumeTextures`를 더한다. 이 표는 루트 표 ++ 사슬 레이어 표이고, **SVT 번호 공간은 늘 이 표다**: artifact slot·파라미터 번호·SVT 사실·render desc(8항) 모두 이 표를 쓴다(12.10절 MS7a 5항).
- **stable ID.** 새 `ROCKS_PROPERTY`(Material·MaterialInstance 필드)는 `ids add --field`로, 새 struct `SparseVolumeTextureParameterOverride`는 `ids add --type`으로 등록한다.

#### 2. 파라미터 표(MS12a2)

- `MaterialParameterInfo`의 기본 텍스처 번호는 종류가 정한다. SparseVolumeTexture면 SVT 번호 공간(1항)이고 Texture면 텍스처 번호 공간이다.
- 이름 있는 SVT 파라미터 노드는 표에 든다. 메타데이터는 이미 `SparseVolumeTextureParameterValue`가 낸다. 기본값이 null인 항목은 생기지 않는다(개정 155 정정): 표 항목은 번역에 닿은 파라미터에서만 생기고, null 기본값은 번역 오류(5항)라 쿠킹이 끝나지 않는다. UE는 닿지 않은 파라미터도 목록에 넣는다(편차 — 모든 파라미터 종류가 같다). 손으로 만든 표의 `NoMaterialReference`는 없음으로 읽는다(3항).
- **번호 대조(개정 153).** SVT 파라미터 번호는 텍스처 파라미터 번호와 같은 곳에서 대조한다. `ResolveMaterialInstanceParameters`와 첫 SVT 파라미터 함수(3항)가 주인 SVT 번호 공간 크기로 본다. `NoMaterialReference`도 아니고 크기 이상이면 CorruptData(Error Log)다.
  - 로드 검증(`ValidateMaterialParameterTable`·`ValidateCookedMaterial`)은 이 번호를 보지 않는다. 텍스처 파라미터 번호도 보지 않는다. 파라미터 번호를 쓰는 곳이 해석뿐이기 때문이다(개정 152의 "로드 검증이 SVT 표 크기를 받는다"를 고친다).
  - `ValidateCookedMaterial`의 SVT 표 크기 인자는 렌더가 SVT4a에서 더했다. 종류 7 slot 번호를 대조하는 데 쓴다(8항).
- **쿠킹 표.** 쿠킹 파라미터 표는 기본 에셋 번호를 종류의 주인 번호 공간으로 매긴다. SVT면 SVT 표다. 함수 인스턴스 SVT override가 있으면 그 대상이 기본 에셋이다. 표 항목은 번역 출처에서만 생긴다. 그래서 SVT 항목은 노드가 lowering되는 MS12b부터 생기고, 그 시험도 MS12b에 둔다.

#### 3. 인스턴스 값(MS12a2)

- **override 형.** `MaterialInstance::sparseVolumeTextureOverrides`를 `StructRefArray<SparseVolumeTextureParameterOverride>`로 바꾼다. 항목은 `key : ParameterKey`, `value : ObjectRef<SparseVolumeTexture>`(Hard)이고 `TextureParameterOverride`와 같은 결이다. 지금의 `AssetParameterOverride`는 값이 AssetId뿐이라 쿠킹 Hard 간선이 없다. `MaterialFunctionInstance`의 같은 필드도 같은 형으로 바꾼다(EditorOnly는 그대로). 하위 호환은 두지 않는다(클래스가 없어 저장된 SVT override가 없다).
- **선행 검사.** `CollectUsedPrerequisites`(MaterialPrerequisiteCheck.cpp)의 `sparseVolumeTextureOverrides` 두 줄을 지운다. 그 시험(MaterialAssetTests)도 고친다.
- **해석.** `ResolveMaterialInstanceParameters`의 `textures`는 SVT 파라미터면 다음 값이다. 렌더 표는 8항이 만든다.
  - 잎에 가장 가까운 null 아닌 override(UE `IsValidParameterValue`)
  - 그것이 없으면 주인 SVT 표의 [번호](`NoMaterialReference`면 null)
  - "아직 적용하지 않는 종류" Warning 목록에서 SparseVolumeTexture를 뺀다.
- **임포터(개정 153).** UnrealExchange는 UE `SparseVolumeTextureParameterValues`를 텍스처와 같은 ObjectRef 경로 값으로 쓴다. 값 모양 이름은 `TextureReference`에서 `ObjectReference`로 바꾼다. SVT 임포터는 아직 없다. 그래서 대상 SVT는 지금 늘 이번 임포트에 없고, MissingUnrealDependency 경고 뒤 그 override를 버린다(텍스처와 같은 규칙).
- **함수 인스턴스 override.** 12.9절 MS6c 1항의 모으기는 지금 SVT override를 "not applied yet" Warning으로 버린다. 이것을 Texture처럼 합친다(null 아닌 값). 대상은 `pending`에 SparseVolumeTexture 역할 참조로 열어 머티리얼 표에 넣는다. 한계는 Texture 6항과 같다(FI를 고치면 머티리얼을 다시 저장해야 한다). 번역의 함수 기본값 덮기(UE `GetParameterOverrideValueForCurrentFunction`)는 이 표를 쓴다.
- **첫 SVT 파라미터(HV8b — Renderer 47.5g절 6).** Material 모듈 `Material/MaterialSparseVolumeTextureParameter.h`에 `FindFirstSparseVolumeTextureParameter(registry, access, material) → Result<ObjectHandle>`를 둔다.
  - material은 Material 또는 MaterialInstance다.
  - 주인 파라미터 표(`ResolveMaterialInstanceParameters`와 같은 주인)를 `ParameterKey` 순으로 보고, 처음 SparseVolumeTexture 종류 항목의 유효 값(위 해석)을 돌려준다.
  - SVT 파라미터가 없거나 첫 항목의 유효 값이 null이면 null handle이다. 파라미터가 아닌 SVT 노드는 보지 않는다(UE도 파라미터 정보만 본다).
  - handle을 돌려주는 까닭: HV가 해상도·프레임·변환을 에셋에서 읽는다. AssetId는 handle의 에셋에서 얻는다.
  - 오류 종류는 `ResolveMaterialInstanceParameters`와 같다. 범위는 좁다: 번호는 첫 SVT 항목만, 그것도 override가 없을 때만 대조한다(해석은 모든 항목을 본다). 표 사본을 만들지 않고 사슬만 걷는다(HV는 머티리얼이 바뀔 때 부른다).
  - 사슬 걷기(artifact 주인 찾기)는 `ResolveMaterialInstanceParameters`와 한 함수를 쓴다. 그래서 정의는 `MaterialInstanceParameters.cpp`에 있다.
  - **편차.** UE의 "첫째"는 `ParameterInfoSet` 삽입 순(MaterialCachedData.cpp:188)이고, Rocks는 `ParameterKey` 순이다(결정적). SVT 파라미터가 둘 이상일 때만 다를 수 있다.

#### 4. IR(MS12b)

- **종류.** `IrTextureKind::SparseVolumeTexture` = 7이다. `MaterialTextureKind`와 값이 같음을 static_assert로 고정한다(쿠킹 변환 규칙). 핀 형 `SparseVolumeTexture`(28)가 이 IR 텍스처 형이다. 다른 텍스처 형과는 잇지 않는다(5.2절 표 — 같은 타입끼리만).
- **slot.** SVT slot은 샘플러 출처가 늘 None이다(tile 샘플러 둘은 렌더가 고정한 bilinear·clamp — 48.10절 2). 한 SVT는 slot 하나다.
- **빌더 검사.** 네 연산은 피연산자 형·주소 모드·속성이 아래 표와 다르면 InvalidArgument다. `TextureSample`은 SVT를 받지 않는다. 텍스처 노드(TextureSample 계열·ParticleSubUv 등)는 SVT 값을 V1로 먼저 거부한다. TextureSample 문구는 UE와 같은 "Sampling unknown texture type: SparseVolumeTexture"다. Custom 입력의 SVT는 지금의 "Bad type" 오류다.
- **연산 넷.** UE 코드 조각과 1:1이다. 생성 원문은 7항이다.

| 연산 | 피연산자 → 결과 | 즉시값 | UE |
|---|---|---|---|
| `SparseVolumeMipLevel` | (SVT, ddx Float3, ddy Float3, extra Float4) → Float1. extra = (mip bias, SvPosition.x, SvPosition.y, float(StateFrameIndexMod8)) | 없음 | HT:16134–16141 `SparseVolumeTextureCalculateMipLevel` — 피연산자 상한이 4라 넷째부터 Float4 하나로 묶는다(0–7은 float로 정확하다) |
| `SparseVolumePageTable` | (SVT, uvw Float3, mip Float1) → Float3(tile uvw) | [0] 주소 모드 X·Y·Z(2 bit씩 — Clamp 0·Wrap 1·Mirror 2), [1] 두 번째 mip이면 1 | HT:15960–16040 |
| `SparseVolumeTileData` | (SVT, tile uvw Float3) → Float4 | [0] 속성 0(A)·1(B), [1] 두 번째 mip이면 1 | HT:16042–16085 |
| `SparseVolumeCombine` | (아래 mip Float4, 위 mip Float4, 비율 Float1) → Float4 | 없음 | HT:16163–16166 |

- **SvPosition·프레임 번호.** 기본 `SPARSE_VOLUME_TEXTURE_SOFTWARE_LINEAR_MIP_FILTERING` 1에서는 include가 이 두 값을 쓰지 않는다(확률 mip 경로에서만 쓴다). 그래도 UE처럼 늘 넘기므로 문맥 값 사용과 V4가 UE와 같다. 정점 셰이더에는 SvPosition이 없어 UE도 실패한다.
- **빈도와 단계.** 넷 모두 텍스처 읽기 규칙(6.10절)을 따른다. `SparseVolumeCombine`은 피연산자 빈도를 따른다. 상수로 접지 않는다.
- **다른 IR 소비자.** CPU 굽기·ray profile 등(6.7절)은 이 연산을 그 소비자의 텍스처 읽기 규칙으로 다룬다.

#### 5. 노드 lowering(MS12b)

| 노드 | lowering | UE |
|---|---|---|
| SparseVolumeTextureObject | `sparseVolumeTexture` 속성이 null이면 "Requires valid SparseVolumeTexture"(노드 위치 오류). 값은 SVT 값(Asset 출처) | ME:21972–21981 |
| SparseVolumeTextureObjectParameter | 기본값이 null이면 같은 오류. 값은 SVT 값(Parameter 출처 — parameterId). 기본 에셋은 함수 override(3항)가 있으면 그것, 없으면 속성 | ME:22021–22030, HT:15915–15934 |
| SparseVolumeTextureSample·SampleParameter | 아래 순서. 출력 "Attributes A"(0)·"Attributes B"(1)는 속성 번호만 다르다 | ME:22212–22296, HT:16087–16167 |

Sample 순서(UE 그대로):
1. **텍스처.**
   - TextureObject가 연결되어 있으면 그 값이다. SVT 형이 아니면 V1 "Tex input requires a sparse volume texture value, not <형>"이다.
   - 아니면 속성이다. SampleParameter이고 parameterName이 비지 않으면 파라미터, 아니면 Asset이다(UE `bIsParameter`).
   - 연결도 속성도 없으면 "Missing input texture"다.
2. **좌표.** Coordinates가 연결되어 있으면 핀 형 Float3 강제 변환(스칼라 splat, 넘치면 자르고 Info)을 쓴다. Float2는 V1 오류다. UE `ForceCast(MCT_Float3)`는 Float2에 0을 채운다(편차 — Rocks 핀 규칙을 모든 노드에서 같게 둔다). 연결이 없으면 기본 좌표다.
   - 기본 좌표는 (로컬 위치 − ObjectLocalBounds Min) ÷ ObjectLocalBounds Full이다.
   - 로컬 위치는 WorldPosition(Default)을 TransformPosition(World → Local)으로 옮기고 Float3로 낮춘 값이다(UE `ValidCast` — Double을 낮춘다).
   - 그 길에서 진단(예: 영역 밖 ObjectLocalBounds — V6)이 나면 노드 위치에 "Failed to generate fallback UVW input for sparse volume texture"를 함께 낸다.
3. **mip 값.**
   - None: MipValue를 보지 않는다(UE HT:16110–16113 — 형 검사도 없다).
   - Derivative:
     - CoordinatesDX·DY 연결이 없으면 "Missing DDX(UVs) parameter"·"Missing DDY(UVs) parameter"다.
     - float 수가 아니면 "Invalid DDX(UVs) parameter"·"Invalid DDY(UVs) parameter"다.
     - Float3 맞추기는 HLSL 암묵 변환과 같다: 스칼라는 splat, Float4는 자른다. Float2는 UE에서 HLSL 컴파일 실패라 같은 "Invalid …" 오류다(조용히 0을 채우지 않는다).
   - MipBias·MipLevel:
     - MipValue가 연결되어 있으면 그 값이다. float 수가 아니면 "Invalid mip map parameter"다.
     - 연결이 없으면 `constMipValue` 상수다.
     - Float1 맞추기는 첫 성분이다(UE `ForceCast(MCT_Float1)`·HLSL 자름과 같다).
4. **mip 수준.**
   - None·MipBias: `SparseVolumeMipLevel(SVT, Ddx(uvw), Ddy(uvw), extra)`다. bias는 None이면 0, MipBias면 3의 값이다.
   - Derivative: ddx·ddy는 3의 값이고 bias는 0이다.
   - MipLevel: 3의 값이다.
   - Ddx·Ddy와 SvPosition의 단계 규칙(V4)은 기존 그대로다. 정점 진입점에서는 MipLevel 모드만 쓸 수 있다.
5. **표본.**
   - 아래 mip은 `Floor(mip)`, 위 mip은 `Ceil(mip)`이다. 각각 PageTable → TileData(속성 = 출력 번호)다. 위 mip에는 두 번째 mip 표시를 단다.
   - 결과는 `SparseVolumeCombine(아래, 위, Frac(mip))`이다.
   - 두 출력은 PageTable·mip 값을 같은 IR 값으로 공유한다(값 해시).

#### 6. 주소 모드·번역 키·선행 해제(MS12b)

- **주소 모드.** `samplerSource`가 정한다(UE HT:15995–16024):
  - FromTextureAsset: SVT 사실의 addressX·Y·Z
  - Wrap_WorldGroupSettings: Wrap
  - Clamp_WorldGroupSettings: Clamp. Rocks `SamplerSourceMode`는 이 셋뿐이다(지형 weightmap 그룹 값은 없다). 범위 밖 저장 값은 InvalidProperty다.
  - Parameter 출처는 기본 에셋의 사실을 쓴다. 인스턴스가 SVT를 바꿔도 주소 모드는 기본 에셋 값이다(UE 주석의 한계 그대로).
  - 사실에 Border가 오면 "sparse volume texture '<id>' has an unsupported address mode" 오류다(빌더가 Border를 거부하므로 손상이다).
- **SVT 사실.** SVT 번호 공간 표(1항 — 레이어 표 포함)마다 `MaterialSparseVolumeTextureFacts`(addressX·Y·Z)를 모은다(12.8절 MS3c 텍스처 사실과 같은 자리). 사실은 번역 키에 든다(주소 모드가 생성 상수를 바꾼다). AssetId는 텍스처와 같은 규칙으로 키에 든다(파라미터 기본값 필드가 아니면 — 12.8절 번역 키 정정). 그래서 SVT도 의존 역할 목록에서 빼고 참조 위치 목록에만 쓴다. 이름 있는 파라미터의 기본 SVT를 주소 모드가 같은 다른 SVT로 바꾸면 키가 그대로다(다시 번역하지 않는다).
- **에셋을 찾지 못함.** 속성 AssetId의 에셋이 SVT가 아니거나 열리지 않으면 "Requires valid SparseVolumeTexture"다(null과 같은 진단 — UE는 형이 같은 객체만 속성에 담는다).
- **TextureProperty.** SVT에 대한 TextureProperty는 지금처럼 V1 오류다. UE 문구는 SVT를 허용한다고 적지만 UE 텍스처 속성 uniform은 SVT 값을 정의하지 않는다(편차로 둔다).
- **선행 해제.** 이전 MPQ 해소(개정 88·94·95)와 같은 정리를 한다.
  - 노드 넷의 `.Missing(MaterialPrerequisite::SparseVolumeTexture)`를 지우고 `LoweringVersion(2)`로 올린다. 캐시된 PrerequisiteMissing 결과를 버리기 위해서다.
  - 노드 카탈로그(`MaterialNodeCatalog.json`·19.6절 표)의 네 행을 "구현"으로 바꾼다.
  - 19.4.1절에서 `MPQ-SparseVolumeTexture` 행을 지운다. `MaterialPrerequisite` 값이 하나씩 당겨지고 수가 13 → 12가 된다(하위 호환 없음 — Pending 즉시값만 바뀐다). 시험(MaterialSchemaTests)도 고친다.
  - 남은 `MPQ-SparseVolumeTexture` 표기를 정리한다. `MaterialParameterInfo.h`의 표기는 지운다. `MaterialConstantOp.h`의 UE 전용 `SparseVolumeTextureUniform` 표기는 "Rocks는 packed 값을 slot 상수 블록으로 둔다(48.10절 2)"로 바꾼다. 노드 속성 주석의 TODO는 MS12b에서 지운다. policy material-todo가 남은 ID를 잡는다.

#### 7. HLSL 생성(MS12b)

- SVT slot k마다 다음을 선언한다:
  - `Texture3D<uint> MaterialTexture<k>`
  - `Texture3D<float4> MaterialTexture<k>TileA`·`…TileB`
  - `SamplerState MaterialTexture<k>TileASampler`·`…TileBSampler`
  - `cbuffer MaterialTexture<k>Uniforms { uint4 MaterialTexture<k>Packed0; uint4 MaterialTexture<k>Packed1; }`
- 샘플러가 둘인 까닭: 셰이더 시스템 7.2절 9항은 텍스처 X를 XSampler하고만 짝짓는다. tile 텍스처 둘이 샘플러 하나를 나누면 이 규칙을 어긴다. UE와 include 함수도 샘플러 인자가 둘이다. 렌더 48.10절 2·4도 같은 이름으로 고친다(개정 154에서 합의).
- 이름은 `MaterialTextureName(k, suffix, out)`과 `MaterialBindingNames.h`의 접미 상수를 쓴다(원문에 문자열을 따로 쓰지 않는다). `SparseVolumeTileASamplerSuffix`·`SparseVolumeTileBSamplerSuffix`는 MS12b가 더한다.
- SVT slot이 하나라도 있으면 `/Engine/Private/SparseVolumeTexture/SparseVolumeTextureCommon.rsh`를 include한다. 없으면 include하지 않는다.
- 연산 원문:
  - `SparseVolumeMipLevel`: `SparseVolumeTextureCalculateMipLevel(SparseVolumeTextureUnpackUniforms(P0, P1), ddx, ddy, e.x, e.yz, uint(e.w))`
  - `SparseVolumePageTable`: `SparseVolumeTextureSamplePageTable[SecondMipWrapper](MaterialTexture<k>, U, uvw, ax, ay, az, int(mip))`(U = 같은 unpack, 주소 모드는 정수 리터럴)
  - `SparseVolumeTileData`: `SparseVolumeTextureSamplePhysicalTileData[SecondMipWrapper](TileA, TileB, TileASampler, TileBSampler, tileUvw, 속성)`
  - `SparseVolumeCombine`: `SparseVolumeTextureCombineMipSamples(a, b, t)`
- **slot 상한(개정 155).** SVT slot 하나는 실제 binding 수대로 센다: 텍스처 셋(page table·tile 둘), 샘플러 둘, 상수 블록 하나.
  - 샘플러: 번역의 자기 샘플러 예산(V9 — 6.10절)이 SVT slot을 둘로 센다. 표본 노드가 처음 쓸 때 센다. 문구는 지금과 같다("Material uses too many samplers (<n>, limit <m>)").
  - 텍스처·상수 블록: 형식별 상한 검사(12.8절 MS3f2)는 컴파일된 셰이더의 실제 SRV·상수 버퍼 수를 본다. 그래서 따로 더하는 코드가 없다.

#### 8. 쿠킹·렌더 다리(MS12c)

- **artifact.** SVT slot은 `MaterialTextureSlot.kind` = 7이고 `texture`는 SVT 번호 공간(1항) 번호다. 파라미터면 `parameter` 번호를 가진다. `logicalSize`·`wholeResident`는 쓰지 않는다(0·거짓).
- **번호.** 쿠킹이 slot 종류로 번호 공간을 고른다(SVT면 주인 SVT 표). 표에 없으면 지금 텍스처처럼 쿠킹 실패다.
- **변환.** `MakeMaterialArtifact`가 IR 종류 7을 그대로 옮긴다. `ValidateCookedMaterial`·`MaterialArtifactTables`는 SVT 표 크기를 받고, 종류 7 slot의 번호를 이 크기로 대조한다(범위 밖 CorruptData).
- **SVT 표(render cache).** WorldIntegration `BuildMaterialSparseVolumeTextureTable`(`MaterialTextureTable.h`, `BuildMaterialTextureTable`과 같은 규칙 — UE `FMaterialRenderProxy::GetTextureValue`)을 둔다.
  - 표 = 주인 SVT 번호 공간(`MaterialReferenceTables::sparseVolumeTextures`) 순 handle이고, 그 뒤에 override SVT를 하나씩 덧붙인다.
  - override된 SVT 파라미터(유효 값이 기본과 다름)만 `parameters[i].texture`를 덧붙인 번호로 고친다. 루트 자리를 바꾸지 않는 까닭: 쿠킹이 같은 에셋을 한 자리로 합치므로 다른 파라미터·Asset slot까지 바뀐다.
  - 그래서 인스턴스마다 자기 desc 표를 가진다(머티리얼 render cache는 에셋마다 desc 하나다). 렌더 계약 "갱신의 수는 추가 때와 같다"는 그대로 지킨다.
- **render cache.** `MaterialRenderCache`가 이 표를 풀어 `MaterialRenderInfo::sparseVolumeTextureAssets`(칸마다 AssetId, null이면 없음)와 `desc.referencedSparseVolumeTextureCount`를 채운다. `desc.sparseVolumeTextures`는 비워 둔다. 렌더러 id는 장면 연결이 매기기 때문이다(subsurface profile과 같다 — Renderer 32.6.12절). 캐시의 Ready는 SVT를 기다리지 않는다(개정 155 — 개정 152의 "Ready 조건"을 연결의 추가 조건으로 옮긴다).
- **장면 연결.** `RenderSceneConnection`이 머티리얼마다 SVT 사용자를 쥔다.
  - 머티리얼 desc가 처음 준비된 BuildFrame에서 칸마다 `UseSparseVolumeTexture`를 부르고 목록을 기록한다. 받아들여지지 않아도 다시 잡지 않는다. 한 칸이 실패하면 그 칸만 null이고 Warning 하나를 남긴다(그 SVT 없이 0 표본으로 그린다 — 텍스처 요청 실패와 같다). 목록은 사용자를 놓을 때까지 바뀌지 않는다. 연결에 머티리얼 갱신 경로가 없어, 머티리얼이 다시 해석되어 SVT 표가 바뀌어도 다음 추가 전에는 옛 목록이다(subsurface profile과 같은 한계).
  - 머티리얼 추가는 모든 칸이 정해진 뒤에 싣는다. 정해짐 = 렌더러에 갔거나 이번 packet에 실림, 또는 SVT 캐시 항목이 Failed(id null)다. 그 전에는 머티리얼이 아직 준비되지 않은 것과 같다(인스턴스도 기다린다). 렌더러는 packet 안에서 SVT 추가를 머티리얼 추가보다 먼저 적용한다(Renderer 48.8절 2).
  - 추가 desc 복사본의 `sparseVolumeTextures`를 연결 id로 채운다(packet arena).
  - 머티리얼의 마지막 Unuse에서 기록한 목록으로 놓는다. SVT 제거는 머티리얼 제거와 같은 packet이거나 그 뒤다(렌더러는 머티리얼 제거를 먼저 적용한다).
- **UI 머티리얼(개정 155).** UI 머티리얼 렌더러는 SVT를 묶지 않는다. `UiMaterialDesc::referencedSparseVolumeTextureCount`로 표 크기를 넘겨 쿠킹 데이터 검증은 통과시키고, 고른 artifact에 종류 7 slot이 있으면 Failed("a UI material cannot sample a sparse volume texture")다. 조용히 0으로 그리지 않는다. UE Slate는 그릴 수 있다(편차 — 요청이 생기면 UI 렌더러에 SVT 묶기를 더한다).

#### 9. DynamicMaterialInstance(MS12c)

- `TryCreate(parent, textureCount, sparseVolumeTextureCount, allocator)`가 SVT 표 크기를 받는다. SVT 파라미터 번호가 그 크기 이상이면 CorruptData다(텍스처와 같다). 크기는 뒤에 바뀌지 않는다.
- `SetSparseVolumeTexture(slot, reference)`(UE `SetSparseVolumeTextureParameterValue`)는 8항 표의 번호 또는 `NoMaterialReference`(없음 — 렌더의 없음 binding, 0 표본)를 넣는다. 지금의 Unsupported를 푼다.
- 오류는 `SetTexture`와 같다: slot 범위 밖 InvalidArgument, 종류가 다르면 TypeMismatch, 번호가 표 크기 이상이면 InvalidArgument다.
- `ParentTexture`는 종류의 표 번호를 돌려준다.
- **편차.** UE는 아무 SVT나 받지만 Rocks는 표 안의 SVT만 고를 수 있다(렌더 갱신의 수가 고정이다 — `SetTexture`와 같은 한계).

#### 10. 시험

- MS12a1:
  - 등록 검사(역할 범위·필드 이름)
  - 그래프 참조 수집(`CollectMaterialGraphReferences`)이 역할 8 참조를 낸다.
  - Build 의존 hook은 이 참조를 내지 않는다(Hard — Texture와 같다).
  - 번역 키는 역할 이름 "SparseVolumeTexture"와 AssetId를 쓴다(MS12b가 참조 위치 목록으로 바꾼다 — 6항).
  - 쿠킹 모으기는 클래스가 생기기 전까지 이 참조를 표에 넣지 않는다(노드는 아직 PrerequisiteMissing이다).
- MS12a2:
  - 동기화: 그래프·함수·FI override SVT가 표에 들고 AssetId 순이다. 클래스가 다른 에셋은 빠진다.
  - 쿠킹: 저장된 표에서 빠져도 다시 만든 표로 쿠킹된다(개정 184).
  - 레이어 표 번호 공간
  - 해석: override, null override 건너뜀, 기본값, Warning 없음
  - 첫 SVT 파라미터: 없으면 null, 여럿이면 키 순 첫째, 인스턴스 override, null 기본값 항목, 사슬 끝 루트
  - 파라미터 표: 범위 밖 번호는 해석과 첫 SVT 함수 모두 CorruptData다.
  - 선행 검사가 SVT override를 더는 잡지 않는다.
  - 함수 인스턴스 override: SVT 항목이 생기고, null 값 override는 건너뛴다.
  - 레이어 동기화: 레이어 함수의 SVT는 `layerSparseVolumeTextures`에 들어 루트 표 뒤 번호가 된다.
  - DynamicMaterialInstance의 텍스처 칸 수 검사는 Texture 파라미터 번호만 본다(SVT 번호는 다른 번호 공간 — SVT 칸은 9항 MS12c).
- MS12b:
  - 노드 넷 오류 문구 일곱과 V1, Derivative Float2 오류
  - 모드 넷의 IR 모양(mip 연산 유무·bias 값·Floor/Ceil/Frac·None은 MipValue를 보지 않음)
  - 기본 좌표 IR
  - 주소 모드(에셋 Wrap·Clamp·Mirror, 강제 Wrap·Clamp, Border 오류)
  - 두 출력의 값 공유
  - 정점 진입점: None은 V4, MipLevel은 허용
  - 번역 키가 주소 모드로 바뀐다. Asset 출처는 AssetId로도 바뀌고, 이름 있는 파라미터의 기본값은 사실이 같으면 그대로다.
  - 샘플러 예산: SVT slot은 둘이고 같은 slot은 한 번 센다.
  - 함수 인스턴스 override가 기본 SVT를 바꾼다.
  - 선행 수 12와 카탈로그 대조(MS-T12)
  - 빌더의 네 연산 형 검사, 텍스처 노드와 Custom의 SVT 거부
  - 생성 원문 golden(선언·include 유무·호출 모양)
  - 7.8절 손 모음 셰이더 컴파일(SVT 하나를 표본하는 머티리얼 — 렌더 include와 함께)
- MS12c:
  - 쿠킹: 파라미터 표의 SVT 번호와 종류 7 slot(Asset·Parameter 출처)의 번호, 검증 범위
  - SVT 표: override 덧붙임, 같은 SVT를 쓰는 다른 slot은 그대로, 레이어 번호 공간
  - render cache: 칸 AssetId와 수, desc의 id 비움
  - 장면 연결: 같은 packet의 SVT·머티리얼 추가와 id, 준비 전 SVT를 기다림, Failed SVT는 null id, 거부 뒤 다시 싣기, 두 머티리얼의 공유, 놓기 순서
  - UI 머티리얼: 종류 7 slot은 Failed다.
  - DynamicMaterialInstance SVT 설정·오류·없음
- **값 대조.** 그린 값이 SVT voxel과 같은지는 렌더 SVT4b Sandbox GPU 시험(48.10절 6)과 11항의 장면 자체 시험이 본다.

#### 11. 장면 자체 시험(MS12d, 개정 183)

`.vdb` 파일에서 시작해 화면 픽셀까지 한 번에 보는 시험이다: 임포트 → 쿠킹 → 로드 → 스트리밍 → 이 lowering이 만든 셰이더 → 이종 볼륨(HV) 그리기. 지금까지의 시험은 SVT 데이터(SVT4b — 시험이 만든 볼륨)와 셰이더 컴파일을 따로 봤고, 실제 에셋을 머티리얼로 그린 적은 없다.

1. **원본 파일.** `Programs/Sandbox/TestContent/Sources/Volumes/SceneBlocks_0001.vdb`–`_0003.vdb`다. 공식 라이브러리로 쓴다(`Tools/VdbGolden` — Renderer 48.11절 1의 고정 자료와 같은 도구, 출력 자리만 다르다).
   - grid 둘: `density`(float)와 `emission`(Vec3s). 자동 배정은 density → A.x Unorm8이라 값이 반올림되므로, 임포트 옵션으로 둘 다 Float16을 고른다.
   - 값은 half로 정확히 담기는 식이다. density = 1 + x/64, emission = ((x + 1)/64, (y + 1)/64, (z + 1)/64). 축마다 값이 달라서 축이 바뀌거나 한 voxel 밀리면 드러난다.
   - 프레임 1: 64³이고, page (x + y + z)가 짝수인 16³ 칸만 채운다. 나머지 page는 없다.
   - 프레임 2: active voxel이 없다(mip 하나, page 없음).
   - 프레임 3: 원점 쪽 16³만 채운다(page 하나 — mip 수가 볼륨보다 적다).
2. **에셋.** `/Game/Volumes/SVT_SceneBlocks`(세 파일의 시퀀스)와 `/Game/Volumes/SVT_SceneBlocksStatic`(프레임 1만 — `--importer=sparse_volume`)이다. 주소 모드는 임포터 기본값 Clamp다.
3. **머티리얼.** Volume 영역 셋이다. Extinction = A.x × 상수, Emissive = B.rgb × 상수, Albedo 0이다(빛과 그림자에 상관없는 값만 남긴다). Coordinates는 잇지 않는다(5항 2의 기본 좌표를 함께 본다).
   - `M_SparseVolume`: 시퀀스, MipLevel 0
   - `M_SparseVolumeMip`: 시퀀스, MipLevel 0.5(두 mip의 보간)
   - `M_SparseVolumeParameter`: SVT 파라미터(기본값은 정적 에셋), MipLevel 0
4. **장면.** Sandbox `--renderer-self-test`의 새 장면(장면 SVT)이다. 실행은 `MaterialSceneSparseVolume.h/.cpp`, 배치·CPU 참조·대조는 `MaterialSceneSparseVolumeCheck.h/.cpp`다. 카메라·볼륨 배치는 장면 HV와 같고 HV 해상도만 64³이다. 광원·안개·후처리는 끈다.
   - 볼륨의 `stepFactor`는 0.93이다. 1이면 +X 광선의 표본이 page 경계(voxel 16의 배수)에 정확히 놓여, GPU와 CPU의 반올림 차이로 표본 하나가 0이 되거나 값을 가진다. 시험은 고른 모든 광선의 표본이 경계에서 2e-3 voxel 넘게 떨어져 있는지도 확인한다.
   - 장면은 `MaterialSceneSelfTest.cpp`의 시험 머티리얼 목록에 들지 않고 자기 에셋을 고정 id로 읽는다. 머티리얼마다 SVT 참조가 기대한 에셋 하나인지도 본다.

   | run | 머티리얼 | 프레임 | 기대 |
   |---|---|---|---|
   | 1 | 볼륨 없음 | — | 기준(배경) |
   | 2 | `M_SparseVolume` | 0 | CPU 참조(원본 프레임 1) |
   | 3 | `M_SparseVolume` | 1 | run 1과 같다(빈 프레임) |
   | 4 | `M_SparseVolume` | 2 | CPU 참조(원본 프레임 3) |
   | 5 | `M_SparseVolume` | 3 | run 1과 같다(프레임 범위 밖 — 없음 binding) |
   | 6 | `M_SparseVolumeMip` | 0 | CPU 참조(mip 0과 1의 평균) |
   | 7 | `M_SparseVolumeParameter` | 0 | run 2와 같다 |
   | 8 | `M_SparseVolume`, 스트리밍 요청 없음 | 0 | CPU 참조(root mip만) |

5. **SVT 싣기.** 쿠킹 에셋을 `SparseVolumeTextureRenderCache`로 읽어 게임과 같은 desc(RootOnly와 sidecar 소스)를 쓴다. run 2–7은 `RenderSparseVolumeTextureRequestBlocking` 요청을 싣고 필요한 tile이 모두 올라온 프레임에서 그린다. 기다림은 시간이 아니라 상주 상태로 끝내고, 정한 프레임 수 안에 끝나지 않으면 실패다. 요청 mip은 run 6도 0이다. 소수 mip 요청은 mip 0 page의 일부만 읽는다(Renderer 48.9절 2). 상주는 그 프레임의 모든 mip에서 본다. page table은 조상 page까지 상주해야 그 page를 가리킨다. run 8은 요청을 싣지 않고 root mip만 상주함을 확인한다.
6. **CPU 참조.** 1항의 식에서 바로 계산하고 쿠킹 데이터를 읽지 않는다(쿠킹의 잘못이 참조에 섞이지 않게).
   - 표본: uvw → voxel 좌표, 표본이 든 page가 없으면 0, 있으면 삼선형(없는 이웃 page의 voxel은 0). 위 mip의 voxel은 아래 여덟의 평균이다(빌더 규칙 — 48.7절 4).
   - 적분: HV 참조와 같은 step과 식(`HeterogeneousVolumeStepCount`, 휘도 += 발광 × step × T, T ×= exp(−소멸 × step)). `EvaluateHeterogeneousVolumeBox`는 상수 매질용이라 이 장면이 표본 함수를 받는 행진을 따로 둔다.
   - 비교 픽셀: 화면의 볼륨 위에서 격자로 고른 픽셀 64개다. 가운데 하나만 보면 대칭인 잘못을 놓치므로, 가운데에 대해 대칭이 아닌 자리를 고르고 일부 광선은 볼륨 안에서 page 경계를 건너게 한다. 허용 오차는 상대 1e-2다(하드웨어 보간 가중이 축마다 8 bit).
   - 참조 자체의 시험: 축 둘을 바꾼 참조(세 쌍)와 한 voxel 민 참조(세 축)가 run 2의 참조와, mip 0만 쓴 참조가 run 6·8의 참조와 여러 픽셀에서 허용 오차 밖임을 같은 자리에서 확인한다. 오차가 너무 커서 아무것도 못 잡는 시험이 되지 않게 하려는 것이다. 하한은 64개 가운데 절반이고, mip 0과 1은 page 경계 근처에서만 다르므로 그 대조만 1/8이다.
7. **실행 범위.** D3D12에서만 돈다. 이종 볼륨 머티리얼 CS가 typed UAV load가 있는 형식(D3D12_SM6)에만 있기 때문이다(Renderer 47.5b절 — 장면 HV와 같다). 다른 장치는 실행하지 않았다고 찍는다.
