## 21. 선택 payload(선택 sidecar)와 텍스처 선택 mip — OP(2026-12-01, 설계 교차 검증 반영 개정 1)

사용자 지시(2026-12-01): 텍스처 스트리밍의 남은 쿠킹 항목인 선택 mip 패키지(`OptionalLODBias`·`OptionalMaxLODSize`·`DuplicateNonOptionalMips` — 12.4절)를 렌더 런타임보다 먼저 한다. 바탕은 20절 sidecar다.

개정 1(설계 교차 검증 높음 3·중간 5·낮음 5 반영): 렌더 경로 보호(H1 — OP3 병합 전 렌더 변경), 품질 등급 상한 계산 옮김(H2), `DuplicateNonOptionalMips`는 칸·경고만(H3), 가용 상태 셋(M1), 대체 배치의 메타(M2), 판 유지 근거 정정(M3), 바꿀 위치 목록과 일반화(M4), 렌더 개정 요청(M5), 경계·등록·UE 차이(L1–L5).

**UE 5.8 대응.**
- 선택 payload는 패키지와 따로 설치할 수 있는 파일(`.uptnl`)에 둔다. bulk flag `BULKDATA_OptionalPayload`다. 파일이 없으면 그 payload가 없을 뿐 패키지는 정상이다(`FBulkData::DoesExist`). 스트리밍은 선택 mip이 없거나 필수 mip이 아직 다 상주하지 않았으면 상한을 `NumNonOptionalLODs`로 묶는다(StreamingTexture.cpp 225–230). 가용 여부는 에셋마다 비동기로 확인해 캐시하고 mount 때 무효화한다(StreamingTexture.cpp 125–166, AsyncTextureStreaming.cpp 421–424).
- 텍스처는 쿠킹 때 상위 스트리밍 mip 일부를 선택 payload로 둔다(TextureDerivedData.cpp 3020–3038·3370–3390). 수는 `UTextureLODSettings::CalculateNumOptionalMips`(TextureLODSettings.cpp 336–368)다:
  - NoMipmaps면 0.
  - OptionalMaxLODSize = 그룹 `OptionalMaxLODSize`. 프로필 `TextureGroupOptionalQualityLevel`이 0–3이면 `ComputeMaxSizesForQualityLevels`(149–175)의 그 등급 값으로 바꾼다(−1이면 바꾸지 않는다).
  - OptionalLOD = min(CeilLog2(OptionalMaxLODSize) + 1, N). 선택 mip 수 O = min(N − (OptionalLOD − 그룹 `OptionalLODBias`), 스트리밍 mip 수). N은 쿠킹 편향 뒤 mip 수다. 선택 mip은 늘 스트리밍 mip이다(`check(OptionalMips <= FirstInlineMip)`) — 비스트리밍 텍스처는 0이다.
- `DuplicateNonOptionalMips`: 스트리밍 mip이 별도 파일(`.ubulk`)에 있을 때 그 사본을 선택 파일에도 두고, 로드 때 선택 청크가 있으면 bulk 위치를 선택 파일로 바꿔 한 파일에서 읽는다(LinkerSave.cpp 702–718, AsyncLoading2.cpp 3314–3326). O = 0이어도 사본만 든 선택 파일을 만든다(TextureDerivedData.cpp 3380–3385).

### 21.1 결정

1. **배치 셋째 — `Optional`.** `PackageBulkPlacement::Optional`은 entry를 패키지 옆 **선택 sidecar** 파일에 둔다. 쿠킹 패키지만, codec None(범위 읽기 — 20.1 3과 같다). 한 패키지는 sidecar(필수) 하나와 선택 sidecar 하나를 가질 수 있다. 같은 sidecar에 entry별 선택 비트만 두는 안은 따로 설치할 수 없어 UE 뜻과 다르므로 버렸다.
2. **파일.** 형식은 sidecar와 같고 magic만 `RBSO`다(머리 기대값에 파일 종류가 들어가 바꿔 끼우면 `CorruptData`). 머리 64 byte·entry 정렬·블록 해시 규칙이 같다. 경로는 내용 주소 `Packages/<a>/<A>-<선택 sidecar SHA-256 앞 16 hex>.rbso`다.
3. **패키지 형식.**
   - BulkIndex flag `Optional`(bit 2 = 4, `BulkEntryFlagsMask` 7). `Sidecar`와 함께 켜면 `CorruptPackage`다. offset은 선택 sidecar 파일 안 위치이고 offset 증가·정렬은 세 공간(Bulk 섹션·sidecar·선택 sidecar)마다 따로다.
   - 새 섹션 `OptionalSidecar(11)`(`PackageKnownSectionKinds` 11, Required — Optional entry가 있으면 필수, 없으면 생략). 내용은 `Sidecar` 섹션과 같다. 패키지 SHA(매니페스트 서명)가 이 섹션을 덮어 서명 사슬이 선택 파일까지 이어진다.
   - 섹션 존재: BulkIndex는 Bulk·Sidecar·OptionalSidecar 가운데 하나라도 있을 때만 있다. 에디터 패키지에 `Optional` flag·섹션이 있으면 `CorruptPackage`, 에디터 저장에 Optional 배치를 요청하면 InvalidArgument다. rawBytes 0인 bulk는 패키지 안에 둔다(20.1 4와 같다).
   - `PackageFormatVersion`은 3 그대로다(그 뒤 BLAKE3 일괄 B에서 4 — 5.3절). 옛 reader가 새 쿠킹 패키지를 받으면 모르는 섹션 11에서 `UnsupportedVersion`이다(쿠킹 패키지의 모르는 섹션 — PackageReader.cpp 1588–1593) — 5.3절이 쿠킹에 요구하는 "다시 쿠킹" 신호와 같다. 에디터 패키지는 이 칸을 쓰지 않아 byte가 같고, 기존 v3 쿠킹 패키지는 Optional이 없어 그대로 유효하다(쿠킹 키의 판 값도 같다 — CookKeys.cpp 362). 판을 올리면 지금 구현이 낮은 판 에디터 패키지를 kind와 상관없이 거부해서(PackageReader.cpp 1340–1343 — 5.3절의 "에디터는 낮은 판을 읽으며 마이그레이션"과 다른 점, 따로 기록) Sandbox TestContent를 다시 써야 하는데 얻는 것이 없다.
4. **매니페스트 판 5(BLAKE3 일괄 B에서 6 — 5.3절).** 항목에 `optionalSidecarBytes u64 | optionalSidecarHash (32)`를 sidecar 칸 뒤에 더한다(0 byte면 SHA도 0 — 아니면 `CorruptPackage`). 진단 칸 `OptionalSidecarBytes`·`OptionalSidecarHash`. 패키지 `OptionalSidecar` 섹션의 fileBytes·sha256이 매니페스트와 다르면 `CorruptPackage`다(`CheckCookedPackageContents`). 판 4 reader는 두지 않는다 — 쿠킹 루트는 모두 다시 쿠킹된다.
5. **런타임 로드 — 가용 상태 셋.**
   - `Prepare`·`DecodePackageBulk`·로더 예산·`bulkRawBytes`·`EstimatePrimaryAsset`은 Optional entry를 Sidecar처럼 뺀다(`EstimatePrimaryAsset`은 `optionalSidecarBytes`를 따로 낸다). 패키지 밖 판정은 helper 하나(`IsBulkOutsidePackage(flags)`)로 모은다.
   - `CookedPackageRead`에 선택 sidecar 경로를 더하고 IO 스레드에서 Stat한다(결과 `optionalSidecarError`·`optionalSidecarFileBytes`). 로더가 패키지에 **가용 상태**를 적는다(`OptionalPayloadState`): `Available`(크기 = 매니페스트), `Absent`(파일 없음 — 정상), `Corrupt`(크기 다름 — Error 로그 범주 `AssetLoader`, 패키지 로드는 성공). 그 밖의 Stat IO 오류는 패키지 로드 실패다(지금 sidecar와 같다). 상태는 로더 job → `PackageLoadState` → `Package`로 옮긴다(`Package::OptionalPayload()`).
   - 따로 설치하는 파일이 깨졌다고 기본 에셋을 실패시키지 않는다(UE도 그 청크만 없다). 조용한 대체가 아니라 상태를 드러낸다: Absent는 "선택 mip 없음", Corrupt는 오류다.
   - `Package` bulk 조회는 Optional entry에 `Streamed`를 알린다(`BulkBytes`는 Unsupported — Sidecar와 같다).
   - 범위 읽기(`AssetManager::OpenStreamedBulk`·`StreamedBulk`): Optional entry면 선택 sidecar를 연다. 패키지 상태가 Absent면 IO 없이 `NotFound`, Corrupt면 `CorruptData`다. Available이면 sidecar와 같은 검증(머리 magic `RBSO`·크기·블록 해시)이다. `StreamedBulkIo` 인터페이스는 그대로다.
   - UE와 다른 점: 가용 상태는 패키지 로드 때 한 번 정한다(UE는 에셋마다 비동기 확인·mount 때 무효화). 설치 감지 재확인은 후속이다. 열기에 실패한 `SidecarFile`은 마지막 계수가 놓일 때까지 남는다(20.6 5) — 재확인을 넣을 때 함께 다룬다.
6. **쿠킹.**
   - `CookContext::optionalSidecar`(`PackageSink*`) — 기본 `WriteCookedPackage`가 `PackageWriteOptions::optionalSidecar`로 넘긴다. 배치 대체(지금 `PackagePlacementOnly` — CookProcessor.cpp 49–53)를 표로 넓힌다: 선택 출력이 null이면 Optional → Sidecar, Sidecar 출력도 null이면 → Package(서버 프로필).
   - 실행기가 선택 sidecar 메모리 sink를 대상마다 비우고, byte에서 크기·SHA-256을 재 매니페스트에 넣는다. 게시는 선택 sidecar → sidecar → 패키지 → 매니페스트 순이다(중간 실패에서 게시본 매니페스트가 새 파일을 가리키지 않는다). 병합 복사·재사용 칸 복사도 옮긴다.
   - 부분 쿠킹 재사용은 선택 sidecar 파일 크기·SHA-256도 대조한다(쿠킹 루트는 만드는 쪽이라 없으면 다시 쿠킹). 정리(전체 쿠킹)는 매니페스트가 가리키는 `.rbso`를 남기고 낡은 것만 지운다. staging 고아 정리도 같다. 패키징 복사(10.3절)는 구현할 때 `.rbso`를 선택 설치 묶음으로 나눌 수 있게 경로 규칙만 정해 둔다.
   - 배치는 너겟 키·값에 들어가지 않는다(20.1 6과 같다).
   - `asset-load-cooked --verify-sidecars`는 선택 sidecar도 같은 규칙으로 본다(쿠킹 결과 검증이라 없으면 실패, 실패 줄에 `(optional sidecar)`).
7. **텍스처 선택 mip.**
   - TargetProfile 그룹 칸: `optionalLodBias`(0), `optionalMaxLodSize`(4096), `duplicateNonOptionalMips`(false) — UE `FTextureLODGroup` 기본값(TextureLODSettings.h 98–116). 프로필 칸 `textureGroupOptionalQualityLevel`(−1 = 없음, 0–3). 검증: optionalLodBias ≥ 0, optionalMaxLodSize ≥ 0, 그룹 품질 등급 상한 `maxLodSizeLow·Medium·High·Epic`은 −1(없음) 또는 0 이상(밖이면 `InvalidSetting` — UE는 −1 밖의 음수를 uint32로 읽어 뜻 없는 값이 되므로 조용히 다르게 풀지 않고 거부한다, OP3 리뷰 반영). 품질 등급은 UE처럼 0–3 밖이면 쓰지 않는다(검증하지 않음 — 구현에서 정함). 새 칸은 `ids add --field`로 등록한다.
   - 품질 등급 상한(UE `ComputeMaxSizesForQualityLevels`): 그룹 `maxLodSizeLow·Medium·High·Epic`이 모두 −1이면 넷 다 −1이다(대체하지 않음). 아니면 Low = Low가 −1이면 `optionalMaxLodSize`(그것도 −1이면 128), Medium·High = −1이면 앞 등급의 2배(int32를 넘으면 int32 최댓값으로 자른다 — UE는 넘침, 그 뒤 Epic으로 자르므로 결과는 같다), Epic = −1이면 그룹 `maxLodSize`, 아니면 min(Epic, `maxLodSize`), 그 뒤 High = min(High, Epic), Medium = min(Medium, High), Low = min(Low, Medium)이다(UE 순서 그대로 옮긴다 — 구현 때 원본 줄로 확인).
   - 선택 mip 수 O = UE 식. N·스트리밍 mip 수 N − R은 12.5.1절 2·7번 뒤 값이다(OnlyFirstMip이면 N = 1이라 0). CeilLog2(0) = 0(optionalMaxLodSize 0이면 스트리밍 mip 전부가 선택), 2의 거듭제곱이 아닌 값은 올림이다. 검증(≥ 0)으로 결과가 음수가 되지 않는다.
   - 배치: mip [0, O)는 Optional, [O, N − R)는 sidecar다(처리기 버전 6 전에는 패키지 안이었다). 처리기는 선택 출력이 없으면(`context.optionalSidecar == nullptr` — 서버·대체) O = 0으로 쓴다(메타가 늘 읽을 수 있는 mip을 선택으로 알리지 않게).
   - `DuplicateNonOptionalMips`: 지금 [O, N − R)는 패키지 안이라 Prepare가 이미 메모리에 올리므로 사본을 아무도 읽지 않는다. 그래서 칸은 저장·검증만 하고 사본은 만들지 않는다. 켜져 있고 남는 스트리밍 mip [O, N − R)이 있으면 쿠킹 경고 `NonOptionalMipsNotDuplicated`(새 진단 코드 — 조용히 무시하지 않는다)다. 남는 mip이 없으면 사본 대상이 없어 경고하지 않는다(UE도 [O, FirstInlineMip)에만 표시한다). 스트리밍 mip을 sidecar로 옮기는 렌더 단계(20.1 10)에서 UE처럼 켠다.
   - 메타: `TextureStreamingMeta::numOptionalMips`(uint32 = O). 렌더는 패키지 가용 상태가 Available이 아니면 mip [0, O)를 쓸 수 없는 것으로 본다(UE `NumNonOptionalMips`).
   - 쿠킹 처리기 버전을 올린다(플랫폼 데이터 배치가 바뀐다). `TextureBuildVersion`·너겟은 그대로다.
8. **렌더 경로 보호(H1).** 지금 렌더 업로드(`MakePlatformTextureSource` — PlatformTextureSource.cpp 149–170)는 스트리밍 mip을 모두 `Package::BulkBytes`로 읽는다(TextureRenderCache.cpp 25). O > 0인 텍스처(기본값으로도 8K는 O = 1)는 Optional entry에서 Unsupported라 변환이 실패한다. 그래서 OP3는 렌더가 위 mip O개를 건너뛰고 mip O부터 만드는 처리(논리 크기 — TextureStreaming 5.3절 logicalExtent — 는 렌더가 정한다)를 넣은 뒤에 병합한다. OP1·OP2는 지금 엔진 처리기가 Optional을 고르지 않아 먼저 병합해도 출력이 같다.
9. **렌더 개정 요청(TextureStreaming).** 4.3절 `maxMips`: 가용 상태가 Available이 아니거나 필수 mip(N − O)이 아직 다 상주하지 않았으면 maxMips ≤ N − O(UE `NumNonOptionalLODs`). 5.4절: `NotFound`(Absent)는 "선택 mip 없음", `CorruptData`는 실패 상한. 10절 "optional mip" 행. 8번의 업로드 처리.
10. **UE와 다른 점.** UE는 선택 payload를 IoStore·pak 단위로도 묶는다(패키징 몫) — Rocks는 패키지마다 선택 sidecar 하나다. 가용 재확인은 후속이다. `DuplicateNonOptionalMips` 사본은 만들지 않는다. mip마다 따로 읽으므로 한 파일에 이어 둘 까닭이 없다.

### 21.2 바꿀 위치(교차 검증 M4 — 함수를 복제하지 않고 파일 종류 인자로 일반화)

- 형식·reader(AssetRuntime): `PackageFormat.h`(섹션 종류·알려진 수·flag mask·Required 표·`PackageBulkSlot`에 파일 종류 칸), `PackageReader.cpp`(`ValidateBulkLayout`·`ValidateBulk`·`DecodePackageBulk`·검증 스트림·`ExpectedSidecarHeader`(파일마다 entryCount)·`ReadSidecarHeader`(magic 종류)·`VerifySidecarFile`(파일 종류 인자)·섹션 존재 규칙·dispatch). `PackageContents`에 선택 sidecar 칸을 따로 두고 `SidecarPresent`·`SidecarInfo(contents, kind)` helper로 고른다(구현에서 정함 — 배열로 바꾸면 sidecar 시험 전부를 고쳐야 해서).
- writer: `PackageWriter.cpp`(SidecarWriter 둘·배치 0/1/2·섹션 쓰기·결과), `PackageWriter.h`(`optionalSidecar` 쓰기 옵션·결과 칸).
- 로드: `PackageLoad.cpp`·`Package.h`(가용 상태), `AssetLoaderInternal.h`·`AssetLoaderStages.cpp`(경로·두 번째 Stat·판정), `CookedPackageIo.h`·`CookedPackageIo.cpp`(요청·결과 칸)와 시험 `TestPackageIo`(LoaderTestSupport.h).
- 범위 읽기: `AssetManager.cpp` `OpenStreamedBulk`(슬롯의 파일 종류로 경로·상태 선택), `StreamedBulk.cpp` `Acquire`(머리 기대값의 magic 종류).
- 매니페스트: `CookedManifest.cpp`(0이면 SHA 0·쓰기·읽기·bulkRawBytes 제외·섹션 대조·`AppendCookedOptionalSidecarPath`), `CookedManifest.h`(칸·Field enum), `AssetManagerPrimary.cpp`·`AssetManager.h`(footprint 칸).
- 쿠킹: `CookRun.cpp`·`CookRun.h`(선택 sink·bulkRawBytes·칸 측정), `CookPublish.cpp`(병합 복사·게시 순서·Reuse·`RemoveUnreferenced` 보존·`PlanCookReuse`·staging 고아 정리), `CookProcessor.cpp`(배치 대체 표), 시험 `MemoryOutput`(CookRunTests.cpp).
- 명령: `AssetLoadCookedCommandlet.cpp`(검증 루프).
- C# 시험 `Rocks.Commandlet.Tests`의 빈 매니페스트 byte(판 4 → 5 — 리뷰 반영, 처음엔 바꾸지 않는다고 적었다).
- 바꾸지 않음(확인): 그 밖의 C# 도구, ContentSign 명령(매니페스트 파싱만 — 판 5를 읽는다), EngineAssets, MaterialCook, Sandbox, AudioTools(Sidecar만), EngineAudio `GateStreamedIo`.
- 문서: 05-PackageFormat 섹션 표, 10절 정리·패키징, 11.6절 4 Stat, 13절 명령, 12.4절(선택 mip 행), 12.5.1절 7번("이 단계 밖" 문장).

### 21.3 단계

| 단계 | 내용 | 모듈 |
|---|---|---|
| OP1 | 형식(BulkIndex `Optional`·`OptionalSidecar` 섹션·`RBSO` 머리), writer·reader·검증, 매니페스트 판 5·`CheckCookedPackageContents`, 로더 Stat·가용 상태 셋, Prepare·예산·Decode 제외, 범위 읽기의 선택 sidecar 열기(Absent `NotFound`·Corrupt `CorruptData`), 시험 | AssetRuntime |
| OP2 | 쿠킹: Optional 배치·`CookContext` 선택 sink·대체 표, 게시 순서·재사용·정리, `--verify-sidecars`, 시험 | AssetCooker·AssetCommandlets |
| OP3 | 텍스처: 프로필 칸·검증·품질 등급 상한, 선택 mip 수·배치·`numOptionalMips`, `NonOptionalMipsNotDuplicated` 경고, 쿠킹 처리기 버전, 시험 — **렌더 8번 처리 뒤 병합** | TargetProfiles·TextureTools·Texture |

**진행**: OP3 구현 완료(2026-12-02 — 대조표 [14.1.149](14-Verification/14.1-TestFixtures/14.1.149-OP3OptionalMips.ko.md), 렌더 건너뛰기 ce4348b4e 뒤). 공개 함수 `TextureQualityMaxSizes`·`TextureOptionalMipCount`(표 시험), 쿠킹 처리기 버전 5, 새 경고 `NonOptionalMipsNotDuplicated`(나머지 스트리밍 mip이 있을 때만). 렌더 계약(TextureStreaming 개정 8 4.3절): 선택 mip은 스트리밍 텍스처에만(비스트리밍이면 O = 0), O ≤ 스트리밍 mip 수 — BC 상주 꼬리 규칙(12.5.1절 2번)이 mip O의 블록 정렬을 보장한다.
OP1·OP2 구현 완료(2026-12-01 — 대조표 [14.1.147](14-Verification/14.1-TestFixtures/14.1.147-OP12OptionalPayload.ko.md)). 렌더 요청(rocks-23)에 따라 `TextureStreamingMeta::numOptionalMips` 칸(기본 0 — OP3가 채운다)을 OP1·OP2와 함께 넣었다. 구현에서 정한 점: 로더 밖 직접 로드(PackageLoadState를 바로 쓰는 경로)는 가용 상태가 `Unchecked`이고 범위 읽기가 열 때 머리·크기·블록 해시로 검증한다(상태 다섯 — None·Unchecked·Available·Absent·Corrupt). 매니페스트 최소 항목 byte가 선택 칸만큼 늘었다(개수 칸 묶음). OP3는 렌더 처리 뒤다.

### 21.4 시험(완료 조건 — 과하게)

- 형식: Optional만·Sidecar와 섞임·셋 다, flag 둘 다 켬 `CorruptPackage`, 섹션 존재 규칙, 에디터 저장 Optional 요청 거부·에디터 패키지의 Optional `CorruptPackage`, 세 공간 정렬, golden byte, 두 번 쓰면 같은 byte, fuzz의 flag·섹션 확장, 옛 reader 대응(모르는 섹션 → `UnsupportedVersion` 그대로).
- 머리: `RBSC`·`RBSO` 바꿔 끼움 `CorruptData`.
- 매니페스트 판 5: optional 칸 0인데 SHA 0 아님, 섹션과 불일치 `CorruptPackage`, 판 4 `UnsupportedVersion`.
- 로드: 선택 파일 없음 → 성공·Absent, 크기 다름 → 성공·Corrupt·Error 로그, 같음 → Available, 다른 Stat 오류 → 실패, 필수 sidecar 검사는 그대로, 로더가 선택 byte를 읽지 않음, 예산에서 뺌.
- 범위 읽기: Optional entry 열기·읽기·블록 해시, Absent `NotFound`(IO 없음), Corrupt `CorruptData`, 같은 크기 byte 바뀜 검출.
- 쿠킹: 게시 순서(중간 실패), 재사용(선택 파일만 바뀜·지워짐 → 다시 쿠킹), 정리·staging 고아, 선택 출력 null → Sidecar, 둘 다 null → 패키지, 병합 복사, `--verify-sidecars`(선택 파일 없음 → 실패).
- 텍스처: 선택 mip 수 표(N·R·OptionalMaxLODSize 0·비 2의 거듭제곱·OptionalLODBias·품질 등급(모두 −1·Epic만·Low 없음 → OptionalMaxLODSize)·NoMipmaps·비스트리밍·OnlyFirstMip), 선택 출력 없음 → O = 0, duplicate 켬 → 경고·사본 없음, BC 쿠킹(O = N − R일 때 mip O가 블록 정렬·로드 검증 통과), 너겟 적중에서 프로필 선택 칸만 바꾸면 O만 바뀜, 프로필 검증(품질 상한 −1 밖 음수 거부), 선택 파일 없이 로드한 플랫폼 데이터와 가용 상태.
