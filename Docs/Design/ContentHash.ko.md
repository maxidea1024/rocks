# 콘텐츠 해시 BLAKE3 전환 설계

기준일: 2026-12-02, 개정 9(개정 9: B3b3 이름 표 — 4.1.4절. 개정 8: B3b2 셰이더 도구 BLAKE3 세부 — 4.1.3절. 개정 7: B3b1이 교환 fixture 네 개의 blob 이름·참조를 BLAKE3로 다시 계산해 일괄 B와 CH-B3c 사이의 실패 구간을 없앰, CH-B3c는 플러그인 전환과 재내보내기 대조로 줄임, 노이즈 텍스처 대조 시험을 CH5에 더함. 개정 6: 일괄 B를 B3b1(알고리즘·형식 버전·골든)·B3b2(셰이더 도구 manifest blake3, CH11)·B3b3(필드 이름)으로 나눔, 4.1.2절 형식 버전 표. 개정 3: UE 교환 fixture 재생성 단계 CH-B3c, rocks-10 담당. 개정 4: CH-B2를 B2a·B2b·B2c로 나누고 4.1절 구현 세부를 더함. 개정 5: B2c를 일괄 A로 합침).

개정 1은 같은 날 사용자 지시로 썼다: "BLAKE3 전환 스펙으로 잡아둬", "왜 Encoding이라는 폴더에 있는거지". 개정 2는 교차 리뷰(막는 문제 3, 중요 9, 경미 7)를 모두 반영했다.

범위는 셋이다.
- 엔진이 파일·네트워크에 기록하는 내부 콘텐츠 해시를 SHA-256에서 BLAKE3로 바꾼다.
- 외부 무결성(upstream이 공개한 SHA-256과의 대조), 암호 프로토콜, 빌드 지문에는 SHA-256을 남긴다.
- 해시 소스는 `Core/Encoding/`에서 `Core/Hash/`로 옮긴다(H0).

기존 너겟·쿠킹 결과·패키지(소스 패키지 포함)는 모두 무효가 되어도 된다. 사용자 결정(2026-11-28)이다: "새로 만드는거니까 그냥 지나가는 과정일뿐", "제대로 쾌적한 상태로 적용하는게 맞음". 그래서 두 해시를 함께 읽는 과도기를 두지 않고 한 번에 바꾼다(CH7).

## 1. 배경과 근거

**측정.**
- Core `Sha256`은 Debug(/Od) 스칼라 구현이 28 MB/s였다. 셰이더 워커는 시작할 때마다 도구 파일 약 33 MB를 확인하느라 워커당 약 1.2 s를 썼다.
- 하드웨어 경로(SHA-NI·ARMv8 SHA2, [CoreDataFoundations](CoreDataFoundations.ko.md) 6절 C7)를 넣자 같은 22 MB가 /Od 40 ms, /O2 9 ms(2.4 GB/s)가 됐다.
- 이 병목은 C7이 푼다. 이 전환(BLAKE3)이 푸는 것이 아니다.
- 다만 SHA-NI가 없는 CPU(Intel Skylake–Comet Lake 데스크톱, 2015–2020)에서는 워커 도구 확인이 계속 스칼라 SHA-256이다. CH11이 이 부분을 BLAKE3로 바꾼다.

**BLAKE3.**
- 암호학적 해시다. 공개 수치로 단일 스레드 SIMD 3–7 GB/s(AVX2·AVX-512)이고, SHA 명령 없이도 빠르다. 트리 구조라 큰 입력을 여러 스레드로 나눌 수 있다.
- SIMD 이점은 1 KiB chunk 여러 개를 동시에 처리할 때 나온다. 그래서 64 B–1 KiB 입력(너겟 키·scope)에서는 SHA-NI와 비슷하거나 느릴 수 있다. 작은 값을 바꾸는 이유는 속도가 아니라 통일성이다(B1에서 작은 입력도 잰다).

**UE 5.8 대조.**
- `FIoHash`(Core/Public/IO/IoHash.h:18,20)는 BLAKE3-256의 앞 20 byte이고, 원문은 "selected for its high performance and its ability to parallelize"다. DDC의 `FBuildKey.Hash`(DerivedDataBuildKey.h:17), `FCacheKey.Hash`(DerivedDataCacheKey.h:95), build action·definition 입력(DerivedDataBuildAction.h:41,54, DerivedDataBuildDefinition.h:43,59)이 이것이다.
- 셰이더 job 키는 32 byte 전체인 `FBlake3Hash`다(RenderCore/Public/ShaderCompilerCore.h:203).
- 셰이더 라이브러리 해시는 비암호 XXH64다(Core/Public/Hash/ShaderHash.h:9-17).
- UE Core는 BLAKE3에 직접 의존한다(Runtime/Core/Core.Build.cs:42).
- 차이점은 2절 결정의 "UE와 다른 점"에 적는다.

**XXH3 같은 비암호 해시는 버린다.**
- 콘텐츠 주소는 Rockpile·SharedCompileStore처럼 여러 사용자·기계가 공유한다. 일부러 충돌을 만들 수 있는 해시를 키로 쓰면 저장소 오염을 막지 못한다.
- UE는 셰이더 라이브러리 해시에 XXH64를 쓴다. 이 부분은 UE와 다르게 간다.

## 2. 결정

| 번호 | 결정 | 이유 · 버린 대안 · UE와 다른 점 |
|---|---|---|
| CH1 | 내부 콘텐츠 해시는 **BLAKE3-256**이다(기본 출력 32 byte, keyed·derive_key 모드 없음) | UE 셰이더 job 키(`FBlake3Hash`, 32 byte)와 같다. UE `FIoHash`는 앞 20 byte로 자르는데, 우리는 자르지 않는다. 지금 형식의 32 byte 칸(`Digest256` wire 포함)을 그대로 쓸 수 있고 충돌 여유가 크다 |
| CH2 | 값 타입은 목적 이름 **`ContentHash`**다(32 byte, `ToHex`·`ParseHex`·`==`·`SeededHash<ContentHash>`). Core `Core/Hash/ContentHash.h`에 둔다. 계산기는 **`ContentHasher`**다(증분 `Update`·`Finish`, `Hash(bytes)`, 파일 해시 `HashFileContent`) | 값 타입에 알고리즘 이름(`Blake3Digest`)을 넣지 않는다. 알고리즘을 바꿀 때마다 형식·리플렉션 이름이 흔들리기 때문이다. UE `FIoHash`도 목적 이름이다 |
| CH3 | 계산기는 새 Runtime 모듈 **`ContentHashing`**(Core/Source/Runtime/ContentHashing)이 제공한다. 이 모듈은 제3자 모듈 **`Blake3`**(Core/Source/ThirdParty/Blake3, 공식 C 구현)를 감싼다. 값 타입만 Core에 있다 | Core는 외부 의존 없이 유지한다(Crypto D7). 리플렉션(ObjectRuntime)은 값 타입만 알면 된다. UE와 다른 점: UE Core는 BLAKE3에 직접 의존한다. 버린 대안: BLAKE3 자체 구현(SIMD 커널 넷과 트리라 [어려우면 외부 lib] 기준에 해당), Core 의존 예외 |
| CH4 | 제3자 모듈은 항상 최적화로 빌드된다(`ThirdPartyModuleRules` `CodeOptimization.Always`). SIMD 커널(SSE2·SSE4.1·AVX2·AVX-512, NEON)은 원본의 **intrinsics 판**을 쓴다. ISA별 target은 **libsodium 선례**대로 건다: `Rocks.patch`와 manifest `modifications`로 upstream 커널 파일(`blake3_sse2.c`·`_sse41.c`·`_avx2.c`·`_avx512.c`) 머리에 `#pragma clang attribute push(__attribute__((target("..."))), apply_to = function)`과 pop을 넣고, manifest `pragmaDirectives`에 기록한다 | upstream 디렉터리는 `NativeSources` 검사에서 빠지고 pragma는 manifest가 기록하므로, 정책 개정 없이 기존 기반으로 된다(Sodium/ThirdParty.json). 버린 대안 둘: 글루 TU에 pragma(글루는 라이브러리 폴더 바로 아래에만 둘 수 있고 외부 원본 검사에서 빠지지 않아 `target-attribute`에 걸림, PolicyChecks.ThirdParty.cs:225-228·PolicyChecks.cs:521-547), 파일별 `-m*` 인자(InputValidation.cs:765-766 결정 7·manifest `compileArguments` 허용 목록 ThirdPartyManifest.cs:220이 막음). 어셈블리 판은 MASM·GAS로 갈라져 버린다 |
| CH5 | **SHA-256을 남기는 곳**: (1) 제3자 manifest의 upstream 대조(`files`·archive·`licenseSource`의 `sha256`)와 bootstrap 검사. (2) Crypto(HMAC·HKDF 등 프로토콜 알고리즘)와 ContentSigning `MakeContentScope`(ContentSignature.h:82, 프로토콜 값), 서명 봉투 `MakeEnvelopeScope`(SignedEnvelope.h, 같은 프로토콜 값 — Sparks 모듈 묶음이 쓴다). (3) C# 도구끼리의 무결성(SDK manifest 파일 해시 SdkAssembly.cs:152·InstalledSdk.cs:643, 메타 캐시, BuildReuse 저장소 키). (4) 빌드 지문(CH9). (5) Metal system 도구의 정체 해시(MetalToolchain.h:44 — 셰이더 도구 지문의 일부이며, upstream 대조가 아니다). (6) 외부 모델이 SHA-256으로 계산한 기준과 대조하는 시험(`NoiseTexturesTests` — UE 알고리즘을 옮긴 Python 모델). (7) UE 교환 머티리얼 그래프의 노드·파라미터 id 유도(`ExchangeMaterialGraph.cpp` `Sha256Guid` — 인스턴스 override 키라 해시 일괄과 따로 정한다, `ContentGuid` 분리는 교환 세션) | (1)은 upstream이 공개한 값과 대조한다. (2)는 표준·프로토콜이다. (3)은 엔진 형식에 들어가지 않고, .NET `SHA256`이 OS 구현이라 하드웨어 가속이 된다. (5)는 셰이더 도구 표 지문과 같은 범주로 두되, 엔진 콘텐츠가 아니라 도구 정체다 |
| CH6 | **BLAKE3로 바꾸는 곳**은 엔진이 기록하는 콘텐츠 주소와 동일성 판정 전부다(3절 표). 표에 없는 새 콘텐츠 해시도 `ContentHash`를 쓴다 | 같은 목적에 두 해시를 섞지 않는다 |
| CH7 | 하위 호환은 두지 않는다. 바뀌는 형식은 모두 버전을 올리고, 옛 너겟·쿠킹 결과·패키지는 `UnsupportedVersion`이다. **소스 패키지도 무효**다(`BulkDataRef` 해시가 소스 패키지에 기록되고 읽을 때 대조한다 — BulkData.h:13-30, MeshSourceStorage.cpp:32). 원본 파일에서 다시 import한다. TestContent `.rasset` 20개도 다시 import한다 | [하위호환 없음] 규칙이다. 옛 패키지를 읽어 새 해시로 다시 쓰는 변환 도구는 만들지 않는다. CH-B0에서 에셋 세션이 "원본 파일 없이 Bulk에만 있는 데이터"가 있는지 확인한다. 있으면 그 원본을 먼저 저장소에 넣는다. 확인 결과(에셋 세션, 2026-11-28): 그런 데이터는 없다. TestContent `.rasset` 20개는 모두 `Programs/Sandbox/TestContent/Sources/`의 추적 원본(png 26개, Radiance.hdr)을 가리키고, 그 밖에 추적하는 패키지는 없다 |
| CH8 | Rockpile C# 서버와 Rocks.Build(프로토콜 구현을 같이 씀, Rockpile 407행)는 BLAKE3를 NuGet 패키지로 계산한다(후보 `Blake3`, xoofx — Rust `blake3` crate 바인딩, 네이티브 의존). 토큰·설치 경로 SHA-256(Rockpile 478·543행)은 CH5 (3)으로 남긴다 | C#은 패키지를 허용한다([C++ 편의 lib 금지, C# 허용]). .NET 10에는 BLAKE3가 없다. Rockpile 891행의 "공유 프레임워크만으로 SHA-256 해결" 결정은 바뀐다(네이티브 NuGet 의존이 생긴다). Rockpile 코드는 아직 없으므로, 지금 할 일은 Rockpile 문서 개정이다 |
| CH9 | **빌드 지문**은 별도 타입 **`BuildFingerprint`**(32 byte, Core `Core/Build/`)로 나누고 SHA-256으로 남긴다. 대상은 C# `ToolchainFingerprint`·`ToolBuildId`이고, Rocks.Build가 C++ 코드로 생성한다(BuildInfo.cs:360,376,688-697, Core/Build/BuildInfo.h:29,36). 너겟 키·AssetIndexCache·셰이더 워커 프로토콜·Trace build id·CookProject는 이 값을 불투명 식별자로 기록한다 | C#이 계산해 C++ 상수로 넣는 값이고, 엔진이 다시 계산하지 않는다. 타입을 나누면 전환 뒤 `Sha256Digest` 사용처를 CH5 목록으로 검사할 수 있다(CH-B5) |
| CH10 | BLAKE3 커널 선택은 **엔진 CPU 판별과 자가 시험**을 따른다. `blake3_dispatch.c`의 자체 CPUID(`get_cpu_features`, `static g_cpu_features`)를 `Rocks.patch`로 Rocks 공급 함수 `rocks_blake3_cpu_features()`로 바꾼다. `ContentHashing`이 첫 사용 때 다음을 한다: `platform::QueryCpuFeatures()`를 BLAKE3 기능 bit로 옮긴다 → 공개 커널 `blake3_hash_many_*`마다 알려진 답 자가 시험 → 실패한 커널의 bit를 끄고 stderr 진단 한 줄을 남긴다. 고른 최고 커널은 `ContentHashing::ActiveKernelName()`으로 보고한다. 시험은 기능 mask를 강제하는 시험 hook으로 커널마다 돈다. manifest `globalState`에 그 static을 기록한다 | 엔진 규칙(C7과 같은 감지·자가 시험·진단, [조용한 대체 금지])과 맞춘다. 버린 대안: upstream 감지를 그대로 쓰기(고른 커널을 보고·강제할 수 없고 `BLAKE3_TESTING` 밖에서는 static) |
| CH11 | 셰이더 도구 적재 검사도 BLAKE3로 바꾼다. 제3자 manifest의 tool 파일에 **`blake3`** 칸을 더한다. refresh 도구가 upstream SHA-256을 확인한 다음 그 파일의 BLAKE3를 기록하고, 이 값은 저장소에 커밋되는 신뢰 기준이다. bootstrap은 SHA-256으로, ShaderToolLoader는 `blake3`로 확인한다 | SHA-NI가 없는 CPU에서도 워커 시작 확인이 빨라진다(I3). 신뢰 기준은 계속 저장소 manifest다. 버린 대안: 크기·시각 도장으로 검사 생략(파일을 바꾼 뒤 mtime이 그대로이면 놓친다) |
| CH12 | 큰 입력의 병렬 해시(Task로 subtree를 나눠 계산)는 후속(CH-L1)이다. 공식 C API는 subtree 계산을 공개하지 않는다(TBB 판 `blake3_hasher_update_tbb`만 있다) | 첫 단계는 단일 스레드 SIMD만으로도 SHA-256 HW 이상이다. 병렬은 측정 뒤 정한다 |
| CH13 | 리플렉션은 `ValueKind::Digest256` wire를 그대로 두고 C++ 타입만 `Sha256Digest`에서 `ContentHash`로 바꾼다. 전환 뒤 `Sha256Digest`는 **반사할 수 없다**(GeneratedFieldAccess.h:261·GeneratedKeyedPathAccess.h:31·ArrayFieldCodec.h:290·RuntimeTypeOps.h:99·FieldValueParse.h:29·PathKey.h:39의 타입 분기, MetaCompiler SchemaValidator.cs:25 형식 표와 SchemaModel.cs:341,380,468 안내문, 시험 MetaTests.RejectedCells.cs:58). `sha256` 같은 필드 이름(`BulkDataRef::sha256` 등)은 `hash`·`contentHash`로 바꾸고 `.rocksids.json`에 이름 변경을 등록한다(RMC2100) | wire byte가 같으므로 직렬화 계층은 그대로다. 버린 대안: 두 타입 모두 반사(같은 wire에 두 C++ 타입이 생겨 경로 키·맵 키 분기가 두 배가 된다) |
| H0 | 해시 소스를 **`Core/Hash/`**로 옮긴다. 공개 헤더: `Sha256.h`·`Sha256File.h`·`Crc32.h`, 그리고 `Core/Hash.h`를 `Core/Hash/TypeHash.h`로(UE `Templates/TypeHash.h` 대응, 40곳). 비공개: `Sha256*.cpp`·`Sha256Kernels.h`, 시험. C# 경로 상수(PolicyChecks.TargetIntrinsics SHA 계열 디렉터리, PolicyChecks.ApiMacros.cs:28, SelfTests.Policy.cs:1318, MetaTests.RejectedCells.cs:87, ModuleMetaTests.Modules.cs:393)도 같이 바꾼다. `Base64`·`ByteReader`·`ByteWriter`는 `Encoding/`에 남는다 | 해시는 부호화가 아니다(UE `Core/Public/Hash/`). `Core/Hash/TypeHash.h` 파일과 `Core/Hash/` 폴더가 나란히 있으면 헷갈리므로 같이 옮긴다. 내용 변경 없는 이동 커밋이다(include 약 140곳) |

## 3. 바뀌는 곳(조사 2026-11-28, 시험 제외 엔진 코드의 `Sha256` 참조 수)

| 영역 | 모듈(참조 수) | 내용 |
|---|---|---|
| 에셋 | AssetRuntime(111), AssetNugget(109), AssetCooker(81), AssetDatabase(41), AssetCommandlets, AssetTestFixtures, MeshSource | 소스·쿠킹 패키지 해시와 `BulkDataRef`, 쿠킹 매니페스트(`ArtifactHash` 등), sidecar, 너겟 키·값(`NuggetKey` `WriteDigest`는 모든 쿠커가 같이 쓴다), cookKey, 원본 해시, AssetIndex(`AssetIndex::ContentHash()` 이름 정리) |
| 셰이더 | ShaderCore(57), ShaderCompiler(56), ShaderCompilerCommon(30), ShaderWorker, ShaderToolLoader(CH11), RenderBase(5) | job 키, 셰이더 집합 id(묶음 id = 앞 8 byte 규칙은 그대로), 라이브러리 형식, 형식 정의 digest, `TypeSetHash`, 도구 적재 검사 |
| 머티리얼 | MaterialCompiler(13), MaterialCook | 번역 너겟 키, layout 서명(MSR14), 셰이더 집합 id 입력 |
| 리플렉션 | ObjectRuntime(32), MetaSchema, ObjectSerialization, Rocks.MetaCompiler | CH13 |
| 서명 | ContentSigning, ContentSignCommandlet(Programs/Commandlet) | 서명 체인의 매니페스트 패키지 해시는 BLAKE3로 바꾸고, `MakeContentScope`는 남긴다(CH5). ContentSigning 문서 버전을 올린다 |
| UE 교환 | UnrealExchange(36), UE 플러그인 `Extras/UnrealExport/RocksExport` | 플러그인의 자체 `FRocksSha256`(RocksBundleWriter.cpp:230, RocksMeshDescriptionWriter.cpp:1132)을 UE `FBlake3`(Hash/Blake3.h:20, 32 byte)로 바꾸고, UnrealExchange 검증(ExchangeBlob.cpp:268, ExchangeBundle.cpp:564-596)과 교환 번들 형식 버전을 같이 바꾼다 |
| 도구 | MeshTools(16), TextureTools, AudioTools, CurveAtlasTools | 원본·중간 결과 해시 |
| 그 밖의 런타임 | Compression(사전 digest), Audio(플랫폼 데이터), NodeGraph(의미 해시·시드 id), SparksCompiler(IR dump) | 동일성 판정·식별 |
| 빌드 지문 | Core/Build/BuildInfo.h, Launch, TraceCapture, Rocks.Build BuildInfo.cs | CH9 `BuildFingerprint`(SHA-256 유지, 타입만 분리) |
| Rockpile | 문서(`Rockpile.ko.md` 3절 51행, 5.1·5.2(91-94·121), 6.7(285·670·750), 891행 결정), Record 필드 `ContentHash` 이름 정리 | CH8 |

남는 `Sha256` 사용처는 CH5 목록으로 한정한다. CH-B5에서 정책 검사 `sha256-usage`(허용 디렉터리 목록)를 더해, 새 사용이 생기면 실패하게 한다.

## 4. 단계

병합 순서: H0은 단독 push다. 그 뒤 **두 단계 일괄**로 간다. (A) 타입 이름만 바꾸는 기계적 일괄 커밋(`ContentHash`·`ContentHasher`를 쓰되 내부는 아직 SHA-256, 출력 byte 동일). (B) 한 커밋에서 알고리즘을 BLAKE3로 바꾸고 형식 버전·골든을 일괄 갱신. 너겟 키 작성 API와 셰이더 집합 id 같은 경계 값을 여러 세션이 같이 쓰기 때문에, 영역별로 따로 병합하지 않는다. A·B는 렌더 세션이 하고, 각 담당 세션은 push 직후 바로 병합한다(바꾸는 동안 해당 파일 편집 중지 공지).

| 순서 | 내용 | 완료 기준 |
|---|---|---|
| CH-B0(완료 2026-11-28 — 각 문서 머리에 전환 예고, Crypto 101행·D7 수정, ShaderSystem 개정 68. 본문 치환은 일괄 B와 같이) | 문서 일괄 개정(스펙 먼저): Crypto 101행·D7(1099행), ContentSigning, AssetSystem(패키지·매니페스트·너겟 형식), ShaderSystem(job 키·라이브러리·도구 검사), Rockpile(CH8 목록), UnrealExchange(번들 형식), 리플렉션 문서(타입 표). 에셋 세션의 원본 확인(CH7) | 문서 개정 번호, 원본 누락 없음 확인 |
| H0 | 해시 폴더 이동(2절 H0) | 빌드·format·policy, Sha256 시험 |
| CH-B1 | 제3자 `Blake3`: 공식 C 구현을 릴리스 태그와 archive SHA-256으로 고정한다. 라이선스(CC0-1.0 / Apache-2.0 계열)와 `test_vectors/test_vectors.json`(`c/` 밖이라 `files`에 포함)을 manifest에 넣고, `Rocks.patch`(CH4 pragma, CH10 감지)와 `pragmaDirectives`·`globalState`를 기록한다. 대상 매트릭스: Windows X64·Arm64, Android Arm64·X64, Mac Arm64(Mac은 미빌드라 확인은 그 플랫폼 빌드 때) | 공식 벡터 전체(길이 0–102,400, chunk 경계), 커널별 대조(시험 hook mask). 이 CPU에 없는 커널(예: AVX-512)은 건너뛰었다고 진단을 남긴다. 처리량을 작은 입력(64 B·1 KiB)과 큰 입력(1 MiB·22 MB)에서 Debug·Release로 재고, SHA-256 HW와 비교해 기록한다 |
| CH-B2a | Core `ContentHash`·`SeededHash<ContentHash>`, 모듈 `ContentHashing`(`ContentHasher`·`HashFileContent`·`Blake3Hasher`·`ActiveKernelName`, 커널 선택·자가 시험), 처리량 도구 `Programs/ContentHashBench`(4.1절). CH-B1과 한 커밋이다(B1 시험이 이 모듈을 쓴다) | API 시험, B1 완료 기준 |
| CH-B2b(완료 2026-12-02) | Core `BuildFingerprint`(CH9) — `ToolchainFingerprint`·`ToolBuildId`와 Rocks.Build 생성 코드, 그 값을 기록하는 곳의 타입 | 빌드 정보 시험, 생성 코드 |
| CH-B2c(일괄 A로 합침 2026-12-02) | 리플렉션 타입 교체(CH13)는 일괄 A에서 한다. 두 타입을 함께 반사하는 중간 단계를 두면 같은 분기를 두 번 고치므로, 일괄 A의 기계적 이름 교체에 넣는다 | — |
| CH-B3a | 일괄 A: 3절 모든 영역의 타입·이름 교체(출력 byte 동일), 리플렉션 타입 교체(CH13 — `Sha256Digest` 반사 제거·`ContentHash` 반사, MetaCompiler 형식 표·안내문), UE 플러그인 포함 | 전체 빌드·영역 시험(골든 변화 없음) |
| CH-B3b1 | 일괄 B: `ContentHasher`를 BLAKE3로 바꾸고, 4.1.2절 형식 버전과 골든을 갱신한다(편집 중지 공지) | 영역 시험, 형식 버전 시험(옛 버전 `UnsupportedVersion`) |
| CH-B3b2 | 셰이더 도구 적재 검사를 BLAKE3로(CH11): 제3자 manifest tool 파일의 `blake3` 칸, refresh 도구 기록(C# BLAKE3 패키지 — CH8), ShaderToolTable·ShaderToolLoader 대조 | 도구 표 시험, 적재 시험 |
| CH-B3b3 | 필드·함수 이름의 `sha256`을 목적 이름(`hash`·`contentHash`)으로 바꾸고 `.rocksids.json`에 이름 변경을 등록한다(CH13). stable id라 binary 형식은 그대로다 | 리플렉션 왕복, ids 검사 |
| CH-B3c(완료 2026-12-02 — 다시 내보낸 golden 세 묶음이 B3b1 fixture와 byte 단위로 같음) | UE 교환(rocks-43 담당, 일괄 B push 직후): 플러그인 `FRocksSha256` → UE `FBlake3` 전환과 묶음 형식 v2 쓰기, 플러그인 자기 시험, Golden·GoldenSubstrate·GoldenBaked를 UE 5.8 플러그인으로 다시 내보내 B3b1이 다시 계산한 fixture와 같은지 대조(GoldenBaked는 GPU 굽기라 UE 작업 환경 필요). Basic(손으로 만든 fixture)과 Rocks 리더는 B3b1에서 끝냈다 | UnrealExchange 시험, 플러그인 자기 시험. fixture는 B3b1에서 v2라 그 사이 실패 구간이 없다 |
| CH-B5 | 소스 에셋 다시 import(TestContent 20개 포함), 엔진·TestContent 재쿠킹, Sandbox self-test, 정책 `sha256-usage`. 진행(2026-12-02): TestContent 20개를 같은 id로 다시 임포트했고(4.1.5절) 정책 `sha256-usage`를 더했다. 재쿠킹·self-test는 엔진 기본 머티리얼 완결 검사 실패(B3b1 이전부터 — 머티리얼 세션에 보고) 해소를 기다린다 | 여덟 장치 self-test, 정책 통과 |
| CH-L1 | 큰 입력 병렬 해시(Task subtree) | 측정 뒤 |
| CH-L2 | Rockpile C#·Rocks.Build BLAKE3 구현(Rockpile R0 코드 단계에 포함) | C++ ↔ C# 골든 byte 일치(RT01) |

### 4.1 CH-B1·CH-B2a 구현 세부

- **값과 계산기.** 값 `ContentHash`는 Core `Core/Hash/ContentHash.h`다. 계산기는 `ContentHashing` 모듈에 둘이다.
  - `ContentHasher`(`ContentHashing/ContentHasher.h`)는 엔진 콘텐츠 해시다. 쓰는 쪽은 알고리즘을 가정하지 않는다. 일괄 A 동안은 안에서 SHA-256을 써서 기존 형식과 byte가 같고, 일괄 B에서 BLAKE3로 바뀐다(이 타입 하나만 고친다).
  - `Blake3Hasher`(`ContentHashing/Blake3Hasher.h`)는 BLAKE3-256 자체다. 공식 벡터 시험·처리량 도구와 일괄 B의 `ContentHasher`가 쓴다. 상태는 `blake3_hasher` 크기의 정렬된 byte 배열이고 `static_assert`로 크기를 맞춘다(공개 헤더에 `blake3.h`를 노출하지 않는다).
  - `HashFileContent(file, buffer, hash, bytes)`는 `HashFileSha256`과 같은 계약이다(일괄 A에서 사용처를 옮긴다).
- **커널 선택(CH10).** `Private/Blake3Kernels.cpp`가 `rocks_blake3_cpu_features()`를 공급한다.
  - 처음 쓸 때(함수 안 static) `platform::QueryCpuFeatures()`를 BLAKE3 기능 bit(blake3_dispatch.c `enum cpu_feature`)로 옮긴다. PlatformBase `CpuFeatures`에 `avx512f`·`avx512vl`을 더했다(XCR0 opmask·ZMM 상태 저장 bit 5·6·7까지 본다).
  - 커널마다(SSE2·SSE4.1·AVX2·AVX-512) 이식 판과 대조한다: `hash_many` 두 설정(16 + 8 + 4 + 1 = 29개 입력 — AVX-512의 16·8·4개 묶음과 hash_one, AVX2·SSE의 묶음과 나머지 경로 모두, 32 bit 카운터 올림 / 카운터 고정·keyed flag)과 compress 둘(`in_place`·`xof`, 꽉 찬 블록·33 byte 블록). 실패한 커널은 bit를 끄고 오류 로그 한 줄(`ContentHashing` 범주)을 남긴다.
  - AArch64 NEON은 컴파일 때 정해져 끌 수 없으므로 자가 시험 실패는 Fatal이다. `Blake3Hasher` 생성이 자가 시험을 먼저 마친다(NEON은 dispatch가 기능 bit를 묻지 않기 때문이다).
  - `xof_many`(AVX-512)는 자가 시험하지 않는다. Rocks는 32 byte 출력만 쓰므로 `blake3_hasher_finalize`가 64 byte 블록 수 0으로 불러 바로 돌아간다(blake3.c 108행). 64 byte 넘는 출력을 쓰게 되면 그때 더한다.
  - 자가 시험 중 로그(`Log::Error`·`Fatal`)는 콘텐츠 해시를 쓰지 않아야 한다(쓰면 함수 안 static 초기화가 재귀한다). 일괄 B에서 `ContentHasher`가 BLAKE3로 바뀔 때 로그·크래시 경로가 `ContentHasher`를 부르지 않는지 확인한다.
  - 제3자 `Blake3` 정적 라이브러리는 `rocks_blake3_cpu_features`를 외부 기호로 쓰므로 `ContentHashing`만 그 모듈에 의존한다(ThirdParty.json notes).
  - `content_hashing::ActiveKernelName()`은 dispatch가 `hash_many`에 쓰는 커널 이름이다("AVX-512"·"AVX2"·"SSE4.1"·"SSE2"·"NEON"·"Portable").
  - 시험 hook `detail::SetKernelMaskForTesting(mask)`가 dispatch에 주는 bit를 줄인다. 공식 벡터 시험이 커널마다 돈다.
- **시험.** `ContentHashing/Tests`:
  - 공식 벡터 35개(길이 0–102,400)를 한 번에·조각(1·63·1031 byte)으로, 커널마다 돌린다. 이 CPU에 없는 커널은 건너뛰었다고 출력한다.
  - 자가 시험은 실제 커널이 통과하고, 틀린 커널(hash_many·xof 각각)은 그 bit만 꺼지는지 본다.
  - 그 밖에 커널 이름 우선순위, Reset·복사·빈 입력을 본다.
  - `ContentHasher`는 일괄 A 동안 SHA-256과 byte가 같은지 보고, `HashFileContent`는 조각·읽던 위치·빈 파일·빈 buffer를 본다. Core `ContentHashTests`는 16진수 왕복·`SeededHash`를 본다.
- **빌드 지문(CH-B2b).** `BuildFingerprint`(`Core/Build/BuildFingerprint.h`, `ToHex`·`ParseHex`·`==`)다. Rocks.Build 생성 TU(BuildInfo 4)가 이 타입을 돌려준다. 값은 계속 SHA-256이고 일괄 B에서도 바뀌지 않는다(CH9). 기록하는 곳은 타입만 바꾸고 byte는 같다: 너겟 키 `NuggetKeyWriter::WriteBuildFingerprint`(Digest 표지 + 32 byte, 추적 표기도 `digest`), AssetIndex 캐시 header, 셰이더 워커 요청 머리 `toolchain`, Trace header build id.
- **처리량.** `Programs/ContentHashBench`(Release)는 64 B·1 KiB·1 MiB·22 MB에서 BLAKE3(지금 커널)와 Core SHA-256(SHA 확장 HW 커널)을 잰다. 결과는 4.2절에 적는다.

### 4.1.1 일괄 A 경계(CH-B3a, 2026-12-02)

- **바꾼 것.** `Sha256Digest` → `ContentHash`, 계산기 `Sha256` → `ContentHasher`(`Sha256::Hash` → `ContentHasher::Hash`), `HashFileSha256` → `HashFileContent`, include, 계산기를 쓰는 모듈의 `ContentHashing` 의존. 리플렉션은 `ContentHash`만 반사한다(CH13 — MetaCompiler 형식 표 `rocks::ContentHash` → Digest256, 안내문). 내부는 SHA-256이라 출력 byte는 같다.
- **남긴 것(CH5).** Core `Sha256`·`Sha256Digest`·`HashFileSha256` 자체, Crypto, ShaderToolTable·ShaderToolLoader(제3자 manifest 대조·Metal 도구 정체 — 도구 적재 검사는 일괄 B의 CH11), 콘텐츠 서명 scope(`MakeContentScope`·`ContentSignCommandlet`), UE 교환 `ExchangeMaterialGraph.cpp`(`FixedParameterId`는 해시 일괄과 상관없이 SHA-256 고정 — UnrealExchange 8.7절 14번 7. 같은 파일의 노드·그래프 id `ContentGuid`는 CH-B3c에서 `ContentHasher`로 옮겼다), UE 플러그인 `RocksExport`(CH-B3c), 외부 모델 대조 시험 `NoiseTexturesTests`(B3b1에서 되돌림 — 4.1.2절).
- **일괄 B로 미룬 것.** 필드·함수 이름의 `sha256`(`BulkDataRef::sha256`, `preprocessedHash` 등 — 텍스트 형식의 이름이 바뀌어 출력 byte가 달라지므로 형식 버전을 올리는 일괄 B에서 `.rocksids.json` 이름 변경 등록과 함께 한다).

### 4.1.2 일괄 B 형식 버전(CH-B3b1)

콘텐츠 해시를 기록하는 형식은 모두 버전을 올린다(CH7). 옛 판은 `UnsupportedVersion`이다.

| 형식 | 상수 | 판 |
|---|---|---|
| 패키지(소스·쿠킹, `BulkDataRef` 해시) | `PackageFormatVersion` | 3 → 4 |
| sidecar(.rbsb·.rbso) | `SidecarFormatVersion` | 1 → 2 |
| 쿠킹 매니페스트 | `CookedManifestFormatVersion` | 5 → 6 |
| 쿠커 cookKey | `CookerVersion` | 1 → 2 |
| AssetIndex 캐시 | `AssetIndexCacheFormatVersion` | 2 → 3 |
| import 기록 | `ImportRecordVersion` | 2 → 3 |
| 너겟 키(모든 쿠커 공통 머리) | `NuggetKeyFormatVersion` | 1 → 2 |
| 너겟 파일·기록 | `NuggetFileVersion`·`NuggetRecordSchemaVersion` | 2 → 3, 1 → 2 |
| 셰이더 라이브러리 | `ShaderLibraryVersion` | 3 → 4 |
| 셰이더 워커 메시지 | `ShaderWorkerMessageVersion` | 4 → 5 |
| 머티리얼 셰이더 집합·묶음 기록·IR 해시 | `MaterialShaderSetFormatVersion`·`MaterialShaderBundleRecordVersion`·`IrHashFormatVersion` | 2 → 3, 2 → 3, 3 → 4 |
| 오디오 플랫폼 데이터 | `AudioPlatformDataVersion` | 1 → 2 |
| UE 교환 번들 | `UnrealExchangeBundleFormatVersion` | 1 → 2(플러그인 쪽은 CH-B3c) |
| Sparks bytecode(`.sparkc` — 원문 content·interface 해시) | `BytecodeFormatVersion` | 6 → 7(B3b1 리뷰 반영) |

시험이 드러내는 나머지(골든·해시를 담는 값 형식)는 같은 커밋에서 올리고 이 표에 더한다. 전체 시험에서 더 드러난 형식은 없었고, 리뷰가 Sparks bytecode를 찾았다(위 표). 압축 사전 지문(사전 해시 앞 8 byte)은 블록 컨테이너 안에만 있고 컨테이너는 패키지·너겟 안에 있으므로 위 판으로 덮인다.

B3b1에서 함께 한 것:

- **골든.** 고정 값은 시험이 실패 문구로 남긴 실제 값으로 바꿨다: 패키지·sidecar·매니페스트 digest와 byte 배열, AssetIndex 명령 fixture(`AssetIndexCommandletFixtures.h`), ClassDefaults 지문 표(origin에서 빠져 있던 IF1b fixture 클래스 4줄 포함), 압축 사전 컨테이너 CRC, NodeGraph 의미 해시, 셰이더 작업 리터럴 키, 오디오 형식·디코드 digest(x64 값 — ARM64 값은 원래대로 그 기기 측정 뒤), Sparks 코퍼스 `.bc`의 content 줄. 다음 판을 거부하는 시험은 리터럴 판 대신 `버전 + 1`을 쓴다.
- **교환 fixture.** `Tests/Bundles`의 네 묶음은 blob byte를 그대로 두고 이름(`blobs/<2자>/<hex>.bin`)과 JSON의 `"blob"` 참조를 BLAKE3로 다시 계산했고 `formatVersion`을 2로 올렸다(시험 소스의 같은 hex도 바꿈). byte가 같으므로 플러그인이 다시 내보내도 이름이 같아야 한다 — CH-B3c가 그것을 대조한다.
- **실패 주입 루프.** 교환 시험의 `for (attempt = 1;; ++attempt)` 루프 11곳은 실패가 `OutOfMemory`가 아니면 `REQUIRE`로 멈춘다. 전에는 `CHECK` 뒤 `continue`라, 할당과 상관없는 오류(옛 판 fixture)에서 끝나지 않고 실패 문구를 계속 썼다.
- **엔진 기본 머티리얼.** 저장소의 `Engine/Content/Materials/M_DefaultSurface.rasset`은 패키지 v3라 읽히지 않으므로(하위 호환 없음 — v3의 해시는 SHA-256이라 옮길 수도 없다) 원본 `Engine/SourceArt/Materials/M_DefaultSurface.rmaterial`에서 `asset-import`로 새로 만들었다. 새 임포트는 새 id를 받으므로 고정 id `EngineDefaultSurfaceMaterialId`와 `Engine/Config/EngineContent.json5` 항목을 새 id(740a1bef-3301-4c55-bd57-1e11ac78a5f3)로 함께 바꿨다. Sandbox TestContent 패키지는 CH-B5에서 같은 방식으로 다시 만든다.
- **SHA-256으로 남긴 시험(CH5).** `RenderBase_NoiseTexturesMatchUeData`는 UE 알고리즘을 따로 옮긴 Python 모델이 계산한 SHA-256과 대조하는 외부 기준이라 Core `Sha256`으로 되돌렸다.

### 4.1.3 셰이더 도구 적재 검사(CH-B3b2)

CH11을 이렇게 구현한다.

1. **manifest 칸.** `kind: binary` manifest의 `hosts.<호스트>.files[]` 항목 가운데 `sha256`이 있는 것(출처 build·sdk·download·package)에 `blake3`(64자 소문자 hex — 파일 byte의 BLAKE3-256)를 둔다. system 출처 항목에는 없다. `sha256`은 그대로 둔다(bootstrap이 upstream 게시 archive와 대조하는 신뢰 사슬 — CH5 (1)).
2. **기록 도구.** `Rocks.Build.Cli record-blake3 [--root] [--library] [--store]`(본체 `ThirdPartyBlake3Record.Record`). 두 단계다. 먼저 모든 대상 라이브러리에서 현재 호스트의 저장소 디렉터리가 manifest의 파일 집합·크기·SHA-256과 맞는지 확인하고, 같은 읽기에서 각 파일의 BLAKE3를 구한다(`ThirdPartyStore.VerifyAndHash`). 고친 원문(`"sha256": "<hex>"` 줄 다음에 `"blake3": "<hex>"` 줄을 넣거나 바꿈)은 다시 읽어 모든 파일의 blake3가 계산값과 같은지 본다. 어느 라이브러리에서든 문제가 있으면 어떤 manifest도 쓰지 않고 실패한다(B3b2 리뷰 반영 — 처음 구현은 앞 라이브러리를 이미 쓴 뒤 실패할 수 있었다). 모두 맞으면 바뀐 파일만 임시 파일에 쓰고 이름을 바꾼다. `--library`로 고른 라이브러리가 대상이 아니면 실패다. 다른 줄과 들여쓰기는 그대로다(JSON 재직렬화를 하지 않아 notes 등 다른 칸의 표기가 바뀌지 않는다). C# BLAKE3는 NuGet `Blake3` 3.0.2(xoofx Blake3.NET, BSD-2-Clause)이고 `Rocks.Build.Cli`만 쓴다. 3.x는 SIMD를 쓰는 완전 managed 구현이라 네이티브 의존이 없다(CH8이 예상한 Rust 바인딩은 `Blake3.Native` 패키지로 갈라졌다). 패키지 라이선스는 `Programs/Rocks.Build.Cli/Licenses/Blake3/LICENSE.txt`로 출력 폴더에 함께 간다. 도구 빌드 스크립트(`Build/ThirdPartyTools/ToolBuild.ps1`)가 만든 새 호스트 항목에는 `blake3`가 없으므로, 게시·bootstrap 뒤 이 명령을 돌려 커밋한다.
3. **파서와 저장소 검사.** `ThirdPartyHostFile.Blake3`(선택 칸 — 기록 도구가 없는 manifest를 읽어야 하므로). 형식은 64자 소문자 hex이고, system 항목에 있으면 오류다. `ThirdPartyStore.Verify`(bootstrap·빌드가 쓰는 C# 저장소 검사)는 blake3가 있는 파일의 BLAKE3도 같은 읽기에서 대조한다. SHA-256은 맞는데 blake3가 다르면 manifest의 두 값이 어긋난 것이라(손 편집·병합 충돌) `record-blake3`를 안내한다. 그래서 어긋남이 엔진 적재의 `DigestMismatch`까지 늦어지지 않는다.
4. **도구 표.** 생성 TU의 `ShaderToolFile`은 `sha256` 대신 `ContentHash hash`(manifest `blake3`)를 가진다. build·sdk 파일에 `blake3`가 없으면 생성이 실패한다(`FormatException` — `record-blake3`를 안내). 그래서 엔진 C++ 쪽 도구 표는 SHA-256을 갖지 않는다. `storeKey`(저장소 디렉터리 이름 = archive SHA-256)는 bootstrap의 저장소 주소라 그대로다.
5. **적재 검사.** `ShaderToolLoader`는 파일 크기와 `ContentHasher`(BLAKE3)로 `hash`를 대조한다(불일치 `DigestMismatch`). job 키의 도구 지문(`ShaderJobKey` — 출력에 영향을 주는 파일)과 워커 머리의 도구 표 해시(`ShaderToolTableHash`, 옛 이름 `ShaderToolTableSha256`)도 `hash`를 쓴다. 값만 바뀌고 형식은 같으므로 판을 올리지 않는다(job 키·표 해시는 메인과 워커가 같은 생성 표에서 계산한다 — 옛 job 키는 새 키와 맞지 않아 다시 컴파일된다).
6. **Metal system 도구.** `MetalToolchain`의 실행 파일 정체 해시는 CH5 (5)대로 SHA-256으로 둔다.
7. **시험.** C#: 파서(`blake3` 형식·system 거부), 표 생성(누락 시 실패, `ContentHash` 초기화식), 기록 도구(삽입·교체·다른 줄 보존·저장소 불일치 시 실패). C++: `ShaderToolLoaderTests`의 불일치 판정, `ShaderJobKeyTests`의 도구 지문 변화.

### 4.1.4 이름 바꾸기(CH-B3b3)

`ContentHash`(BLAKE3) 값을 담는 C++ 이름에서 `sha256`을 뺀다. 값·형식·byte는 바뀌지 않고, 이름만 바뀐다.

| 옛 이름 | 새 이름 | 곳 |
|---|---|---|
| 멤버 `sha256`(ContentHash 값) | `hash` | `BulkDataRef`(리플렉션), 패키지 bulk·sidecar 항목, 쿠킹 매니페스트 artifact, ImportRecord 원본, CookRun·CookProject 결과, 셰이더 전처리 include·소스 캐시·형식 정의, 도구 표(B3b2). 같은 값의 다른 표기도 포함: `CookReportArtifact::sha256`(String hex, 리플렉션 — 쿠킹 보고서 JSON 키도 `hash`), 오디오 청크 `sha256[AudioChunkHashBytes]`(앞부분 byte) |
| `packageSha256`·`sidecarSha256`·`optionalSidecarSha256` | `packageHash`·`sidecarHash`·`optionalSidecarHash` | 쿠킹 매니페스트·PackageWriter·CookRun |
| `preprocessedSha256`·`fileSha256`·`formatDefinitionSha256`·`typeSetSha256`(뒤 `_` 포함) | `preprocessedHash`·`fileHash`·`formatDefinitionHash`·`typeSetHash` | 셰이더 job 입력·라이브러리 쿠킹·`ShaderLibrary` |
| `sourceBulkSha256`·`optionalSha256` | `sourceBulkHash`·`optionalHash` | 너겟 키 예, 시험 |
| `FormatDefinitionSha256()`·`TypeSetSha256()`·`FileSha256()`·`CodeSha256()` | `FormatDefinitionHash()`·`TypeSetHash()`·`FileHash()`·`CodeHash()` | `ShaderLibrary` 접근자 |
| 불일치 코드 `PackageSha256`·`SidecarSha256`·`OptionalSidecarSha256`·`ArtifactSha256` | `PackageHash`·`SidecarHash`·`OptionalSidecarHash`·`ArtifactHash` | 쿠킹 매니페스트 대조 진단(이름 문자열도) |
| `ImportSourceSha256Field` | `ImportSourceHashField` | ImportRecord Record 필드 Guid(값 그대로) |

- **리플렉션.** `rocks::BulkDataRef::sha256` → `rocks::BulkDataRef::hash`와 `rocks::CookReportArtifact::sha256` → `rocks::CookReportArtifact::hash`는 `meta ids rename --kind field`로 같은 안정 id를 지킨다(binary 패키지 그대로, 옛 이름은 aliases). 텍스트 경로·출력(`asset-info`·`asset-set`의 필드 이름)은 `hash`가 된다.
- **남기는 이름.** `Sha256Digest` 타입의 멤버(`MetalToolchain::sha256[]` — CH5 (5)), Core `Sha256`·`Sha256Digest`·`HashFileSha256`과 그 시험, Crypto, 콘텐츠 서명 scope, C# 제3자 manifest의 `sha256` 칸(CH5 (1)).
- **실행 메시지.** 콘텐츠 해시를 "SHA-256"이라 부르는 오류 문구(셰이더 라이브러리 검사, 도구 적재 불일치, 셰이더 집합 id 충돌)는 "hash"로 고친다.
- **문서.** 설계 문서에 쓴 위 식별자는 새 이름으로 바꾼다. 콘텐츠 해시를 "SHA-256"이라 쓴 본문 서술은 각 문서 담당 세션이 개정 때 고친다(CH-B0 머리 예고가 이미 있다).
- **방법.** 이 문서는 치환 대상에서 뺀다(표가 옛 이름을 기록한다). 선언을 바꾸고 단어 경계 치환(경계는 ASCII 단어 문자 — 한글 조사가 붙은 이름도 잡는다)으로 쓰는 곳을 바꾼 뒤, 컴파일러가 남은 곳·지나친 곳(`Sha256Digest` 멤버)을 찾게 한다. 편집 중지를 공지한다.

### 4.1.5 콘텐츠 다시 만들기(CH-B5)

- **TestContent.** `Programs/Sandbox/TestContent`의 텍스처 20개는 패키지 v3라 새 리더가 읽지 못한다. 옛 id는 `asset-index-verify`가 판 검사 전에 읽은 헤더 id(줄 끝 ` asset <id>`)에서, 설정은 B3b1 직전 커밋(2685b1fca)으로 빌드한 Commandlet의 `asset-info`에서 얻었다. 원본은 옛 패키지의 원본 bulk SHA-256과 원본 파일을 풀어 구한 SHA-256을 맞춰 정했다(8 bit PNG — `TCA_Cubes`는 Face 큐브 다음 FaceGray 큐브, `TC_Faces`는 Face 면 여섯). 16 bit PNG(`T_Mask16`)와 HDR(`T_Hdr*` 넷)은 후보가 하나뿐인 원본이다(`Mask16.png`·`Radiance.hdr`). 옛 파일을 지우고 `asset-import <경로> <원본> --asset-id=<옛 id>`(AssetSystem 7.1절 22항)로 만든 뒤, 원본 정보·파생 데이터·bulk 정체를 뺀 설정 줄을 옛 출력과 비교해 다른 값만 `asset-set`으로 맞췄고 다시 비교해 같음을 확인했다. 맞춘 설정은 RenderBase 18장 기록과 같다(Alpha·BC7·Nearest+Clamp·CPU·Displacementmap·Grayscale·HalfFloat·HDR·HDR_F32·Masks·Normalmap·sRGB 끔).
- **엔진 기본 머티리얼.** B3b1에서 새 id(740a1bef-…)로 만들었다. 앞으로 판을 올릴 때는 같은 id로 다시 임포트한다(`--asset-id`, MaterialSystem 11.3절 EC4b 개정 62).
- **정책 `sha256-usage`.** `PolicyChecks.Sha256Usage`는 Core SHA-256 API(`Sha256`·`Sha256Digest`·`Sha256File`·`HashFileSha256`)를 쓰는 C++ 파일이 CH5 목록(`Sha256Users`) 안에 있는지 본다(주석·문자열 리터럴 제외). 목록 밖에서 쓰면 실패하고, 목록에 더할 때 CH5의 이유를 함께 적는다.
- **남은 것.** 엔진·TestContent 재쿠킹과 Sandbox self-test(여덟 장치). 엔진 쿠킹이 기본 머티리얼 완결 검사에서 실패한다. 원인은 두 규칙의 충돌이다: 렌더러 머티리얼 pass 거르기(`MaterialPassShouldCompile` — StaticMesh 정점 입력만)와 EC3 완결 검사(머티리얼 셰이더 타입 × 등록 정점 입력 전부 — RenderBase fallback 전용 `BuiltinVertexInput` 포함). B3b1 이전 빌드에서도 같으므로 이 전환과 무관하다. UE처럼 정점 입력 단계 거르기를 통과한 조합만 요구하도록 고친다(정점 입력 desc의 "머티리얼 정점 입력 아님" 표지 — 렌더·머티리얼 세션 분담, rocks-55와 협의 중).

### 4.2 처리량(2026-12-02, Windows x64 i5-13600KF, clang-cl, 단일 스레드)

`ContentHashBench` 결과다. 크기마다 256 MiB를 처리하고, 9회 중 최고값을 두 번 쟀다(MB/s, 두 번의 범위). BLAKE3 커널은 AVX2다(이 CPU에는 AVX-512가 없다). SHA-256은 Core SHA 확장 HW 커널이다.

| 입력 | BLAKE3 Release | SHA-256 Release | BLAKE3 / SHA-256 | BLAKE3 Debug | SHA-256 Debug |
|---|---|---|---|---|---|
| 64 B | 1,316–1,322 | 656–780 | 1.7–2.0 | 749 | 147 |
| 1 KiB | 1,163–1,200 | 1,635–1,946 | 0.6–0.7 | 1,131 | 341 |
| 1 MiB | 4,413–4,602 | 1,841–1,988 | 2.2–2.5 | 3,734 | 542 |
| 22 MB | 2,355–3,327 | 1,665–2,004 | 1.4–1.7 | 4,053 | 412 |

- 1 KiB는 chunk 하나라 SIMD 병렬(`hash_many`)이 없고 블록 16개를 차례로 compress(SSE4.1)한다. 그래서 SHA 확장 HW보다 느리다. 1 KiB 크기의 해시가 많은 곳(작은 너겟 값)은 이 차이를 안다. 그래도 전체 판정은 큰 입력이 좌우하므로 CH1을 유지한다.
- 22 MB는 L3를 넘어 메모리 대역에 따라 흔들린다(범위가 넓다).
- 제3자 모듈은 Debug에서도 최적화로 빌드되므로(CH4) Debug BLAKE3는 Release와 비슷하다. Debug SHA-256(Core, 최적화 없음)과의 차이는 5–10배다.
- 5절 "CH4 pragma 방식" 리스크: AVX2 1 MiB 4.4–4.6 GB/s로, pragma 범위 안 inline 함수도 같은 target을 받아 inline이 막히지 않았다(`apply_to = function`이 범위 안 static inline 함수에도 걸린다).

## 5. 리스크

- **일괄 B의 충돌.** 경계 값을 한 커밋에서 바꾸므로 그동안 다른 세션의 편집과 충돌한다. 공지 → 편집 중지 → push → 즉시 병합 순서를 지킨다.
- **CH4 pragma 방식.** libsodium 선례와 같지만, BLAKE3 커널 파일이 target 함수 안에서 다른 target 없는 inline 함수를 부르면 inline이 막혀 느려질 수 있다. B1 처리량 측정으로 확인한다.
- **소스 재import.** 원본 파일이 저장소 밖에 있는 에셋은 CH-B0 확인에서 드러난다. 없으면 CH-B3b 전에 원본을 넣는다.
- **이름 겹침.** Rockpile Record 필드 `ContentHash`와 `AssetIndex::ContentHash()`는 새 타입 이름과 같다. CH-B0·B3a에서 각각 `StoredHash`·`ContentDigest()` 같은 이름으로 정리한다(담당 문서에서 확정).
