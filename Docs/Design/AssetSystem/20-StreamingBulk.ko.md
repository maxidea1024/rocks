## 20. 스트리밍 bulk(sidecar)와 범위 읽기 — PR12(2026-11-28, 설계 교차 검증 반영 개정 1, PR12a 구현 리뷰 반영 개정 2, `OpenStreamedBulk` 접근 문맥 개정 3)

오디오 AU6b(AudioSystem 3.12·3.40절)는 3분 곡의 첫 음을 내기 전에 플랫폼 데이터 전체를 읽지 않아야 한다. 그러려면 쿠킹된 압축 청크가 패키지 밖에 있고, 재생 중에 필요한 범위만 비동기로 읽을 수 있어야 한다. 지금 런타임은 쿠킹 패키지를 통째로 읽고 `Prepare`가 모든 bulk를 풀어 `Package`가 갖는다(`PackageBulkMode::Decode` — 5절 10번·11절). 이 절이 그 기반(PR12 — AudioSystem 06-Phases 표의 선행)을 정한다.

기준은 UE 5.8이다:
- 별도 파일 payload `BULKDATA_PayloadInSeparateFile`(5.7부터 옛 철자 `…Seperate…`는 deprecated 별칭 — Runtime/CoreUObject/Public/Serialization/BulkData.h 122–123)와 쿠킹 `.ubulk`(IoStore에서는 package 청크와 따로인 `EIoChunkType::BulkData`).
- 범위 읽기 `FBulkData::CreateStreamingRequest(offset, bytes, priority, callback, userBuffer)` → `IBulkDataIORequest`(BulkData.h 84–95·905–923 — callback은 아무 스레드에서 늘 불리고, 요청은 늘 취소·대기한 뒤 지운다. 구현 Private/Serialization/BulkDataStreaming.cpp 83–86은 소멸에서 `DoneEvent.Wait()`). UE 5.8 오디오 캐시는 `FBulkDataBatchRequest::NewBatch(1)`·`Read`·`Issue`를 쓰고(AudioStreamingCache.cpp 2053–2056), 대기·삭제를 막지 않으려고 백그라운드 task로 넘긴다(`FClearAudioChunkCacheReadRequestTask` — 1825–1853), 굶으면 우선순위를 올린다(`UpdatePriority(AIOP_MAX)` — 2132–2139).
- 오디오 청크: 청크 0은 늘 인라인(`ForceInlinePayload`), 나머지는 `Force_NOT_InlinePayload`(SoundWave.cpp 882·893–900). 청크마다 bulk 하나다(`FStreamedAudioChunk` — SoundWave.h).
- 무결성: UE는 `.ubulk`를 로드 때 해시하지 않지만, 서명된 IoStore 컨테이너는 읽을 때 블록마다 해시를 대조한다(PakFile/Private/IoDispatcherFileBackend.cpp 1723–1740·2230–2235).

개정 1(설계 교차 검증 높음 6·중간 11·낮음 4 반영): 너겟 서술 정정(H1), `bulkRawBytes`·Prepare·예산에서 sidecar 제외(H2), sidecar 블록 해시 표로 서명 사슬 유지(H3), callback 스레드 규칙과 막지 않는 해제(H4), 손잡이는 lease가 아니라 계수된 sidecar 파일을 쥔다·IO 경계·종료 순서(H5), 오디오 배치를 3.30절 위치 불변 규칙에 맞춤(H6), 형식·경로·머리·로더 IO·우선순위·취소·API·모듈·명령 정정(M1–M11), UE 인용·서버·준비 티켓 이관·주석(L1–L4), 단계 재배치.

### 20.1 결정

1. **배치**(UE 별도 파일 payload): bulk 하나는 패키지 안(Bulk 섹션 — 지금) 또는 sidecar에 있다. sidecar는 **쿠킹 패키지에만** 있다(에디터 패키지는 지금처럼 Defer 저장소로 지연 읽기 — 7.1절 15). 에디터 저장에 sidecar 배치가 있으면 InvalidArgument, 에디터 패키지에 `Sidecar` flag·섹션이 있으면 `CorruptPackage`다. 쿠킹 처리기가 bulk마다 배치를 고른다(기본 패키지 안). 서버 프로필은 sidecar를 만들지 않는다(오디오 서버 payload 제외는 BS7 — AudioSystem 3.39.5), sidecar 없는 쿠킹 패키지는 정상이다.
2. **오디오 배치**(AudioSystem 3.30.1 위치 불변 규칙): sidecar entry = payload 영역 byte 그대로(청크 0 포함 — 위치 기준이 나누기 전과 같다), 패키지 bulk = 메타 + 선택으로 payload 앞부분 [0, 청크 0 끝)(청크 0이 두 곳에 있다 — UE 청크 0 인라인과 같은 효과, byte를 다시 쓰지 않는다). 그래서 `SoundClip`은 bulk ref가 둘이 된다(메타·인라인 청크 + 스트리밍 payload — 오디오 세션 몫, 알림). UE처럼 청크마다 bulk를 두지 않고 payload 하나를 범위로 읽는 까닭: 청크 표·SHA가 이미 오디오 플랫폼 데이터 안에 있고(3.30절), 청크마다 BulkIndex 항목을 두면 패키지 표가 수천 항목이 된다.
3. **sidecar 파일**: 패키지 하나에 sidecar 하나다. 머리 64 byte(magic `RBSC`·formatVersion 1·bulkAlignment·entryCount·fileBytes·패키지 대표 AssetId·crc32 — 머리 무결성) 뒤에 entry 본문을 bulkAlignment(패키지와 같은 값) 정렬로 BulkIndex 순서대로 잇는다. entry 사이 정렬 여백은 0이고 머리 읽기와 블록 해시가 덮는다(아래 5). 범위 읽기를 하므로 sidecar entry의 codec은 None만이다(Zstd 블록 컨테이너는 entry 전체를 풀어야 한다 — 5.7절 6). 경로는 내용 주소다: `Packages/<a>/<A>-<sidecar SHA-256 앞 16 hex>.rbsc`(`AppendCookedSidecarPath` — 패키지 경로 4절 17과 같은 디렉터리 규칙, 셰이더 artifact와 같은 내용 주소). 다시 쿠킹하면 새 경로다. 쿠킹 정리(10.2절 — 매니페스트가 가리키는 파일만 남긴다)와 패키징 복사(10.3절)는 `.rbsc`를 함께 다룬다. 실행 중 프로세스가 이미 연 이전 sidecar는 지워져도 계속 읽힌다(Windows `AsyncReadFile`은 `FILE_SHARE_DELETE`로 연다 — PlatformBase Win64 AsyncFile.cpp 108, POSIX unlink도 같다). 그래서 AudioSystem 3.11.5의 "기존 revision은 참조가 끝날 때까지 둔다"는 열린 파일 의미로 충족되고, 열지 않은 이전 revision은 정리된다(그 문장을 고치도록 알린다).
4. **패키지 포맷**(5절 — `formatVersion` 올림, 옛 판은 `UnsupportedVersion`): 
   - BulkIndex 항목 flag `Sidecar`(bit 1). Sidecar 항목의 offset은 sidecar 파일 안 위치(머리 뒤 bulkAlignment 정렬), storedBytes = rawBytes(codec None), crc32·sha256은 지금 뜻 그대로다. offset 증가·정렬 규칙은 두 공간(패키지 Bulk 섹션·sidecar)마다 따로 적용한다.
   - 새 섹션 `Sidecar(10)`(Required — Sidecar 항목이 있으면 필수, 없으면 생략): `{ fileBytes u64, sha256 (32), hashBlockBytes u32, hashCount u32, blockSha256 × hashCount }`. 블록 해시는 sidecar 파일 전체를 hashBlockBytes(64 KiB — UE IoStore 압축 블록과 같은 크기) 단위로 나눈 SHA-256이다(마지막 블록은 짧다). 패키지 SHA(매니페스트)가 이 섹션을 덮으므로 서명 사슬(ContentSigning — 매니페스트 서명이 패키지 byte를 모두 묶는다)이 sidecar byte까지 이어진다.
   - 섹션 존재: BulkIndex는 Bulk 또는 Sidecar 섹션이 있을 때만 있다(둘 다 없는 BulkIndex는 `CorruptPackage` — 부분 읽기도 표 단계에서 거부), 에디터 패키지는 Sidecar 섹션이 없고 Bulk ⇔ BulkIndex다. rawBytes 0인 bulk는 Sidecar를 골라도 패키지 안에 둔다(읽을 byte가 없다 — sidecar fileBytes > 머리 규칙을 정렬과 무관하게 지킨다, 구현 리뷰 반영).
   - 모든 bulk가 Sidecar면 Bulk 섹션은 없고 BulkIndex만 있다(5절 53행 "Bulk와 함께 생략" 규칙을 고친다). `PackageKnownSectionKinds`는 10이 된다.
   - `bulkRawBytes`(10.1절 28)는 **패키지 안 entry의 rawBytes 합**으로 뜻을 바꾼다. sidecar 크기는 매니페스트 `sidecarBytes`로 따로 센다.
5. **매니페스트 v3**(10.3절 4의 v2를 대체 — v2 reader는 두지 않는다): 항목에 `sidecarBytes u64 | sidecarHash (32)`를 더한다. 0 byte면 SHA도 0이어야 한다(아니면 `CorruptPackage`). 진단 칸 `SidecarBytes`·`SidecarHash`. 패키지 `Sidecar` 섹션의 fileBytes·sha256이 매니페스트와 다르면 `CorruptPackage`다(`CheckCookedPackageContents`).
6. **쿠킹**: bulk 배치는 `PackageBulkSource::Placement(ref)`(새 가상 함수 — 기본 Package, writer가 저장 전 id로 묻는다)로 정한다. writer는 패키지와 sidecar를 같은 staging에 쓰고(sidecar를 먼저, 블록 해시를 계산해 패키지 `Sidecar` 섹션에 넣는다), 실행기가 sidecar byte에서 크기·SHA-256을 재 매니페스트에 넣는다(20.5 3 — 패키지처럼 메모리 byte에서 잰다). 게시는 sidecar → 패키지 → 매니페스트 순이다. 부분 쿠킹 재사용(10.2절 8)은 패키지 대조에 sidecar 파일 크기·SHA-256 대조를 더한다(sidecar만 지워져도 다시 쿠킹). **배치는 너겟 키·값에 들어가지 않는다**: 너겟 값은 처리기의 가공 결과(오디오는 플랫폼 데이터 byte — AudioSystem 3.37절)이고 패키지가 아니며, 배치는 패키지를 쓸 때 정한다(위치·SHA가 나누기 전후로 같다).
7. **런타임 로드**: `Prepare`는 sidecar를 읽지 않고, `DecodePackageBulk`·Prepare SHA 확인·bulk 할당·로더 예산(11절 52·63 — 파일 크기 + bulkRawBytes)·`EstimatePrimaryAsset`(11절 107)에서 Sidecar entry를 뺀다(`EstimatePrimaryAsset`은 sidecarBytes 합을 따로 낸다). sidecar 파일 크기 대조는 로더 IO 경계 안에서 한다: `CookedPackageRead`에 sidecar 경로·기대 크기를 더하고 IO 구현이 IO 스레드에서 Stat한다(다르거나 없으면 `CorruptPackage` — Game 스레드 동기 IO 없음, 시험은 지금처럼 gate 구현을 끼운다). `Package`의 bulk 조회는 Sidecar 항목에 `Streamed`를 알린다(`BulkBytes` → `Unsupported` — 메모리에 없다).
8. **범위 읽기**: 20.2 3. 읽은 byte는 덮는 블록 해시로 늘 검증한다(블록 단위로 읽어 대조한 뒤 요청 범위를 복사 — 서명 사슬). 그래서 소비자가 자기 해시를 따로 볼 필요가 없다(오디오 `VerifyAudioChunk`는 남겨도 되고 빼도 된다 — 오디오 세션 결정).
9. **준비 티켓은 오디오 몫**: "frame N부터 낼 수 있다"(AudioSystem 3.12.4 `PreparePlayback`)는 청크 캐시·디코드를 아는 오디오가 범위 읽기 위에 만든다. 에셋 쪽은 읽기 요청 하나의 상태만 준다. AudioSystem 06-Phases의 PR12 행("준비 티켓·sidecar 범위 읽기")과 3.12.4를 고치도록 알린다(준비 티켓은 AU6b).
10. **텍스처**: 스트리밍 mip은 sidecar에 있다(처리기 버전 6 — [TextureStreaming 5.7.3절](../TextureStreaming/05-MipTransfer.ko.md)). 상주 꼬리와 스트리밍하지 않는 텍스처는 패키지 안이다(12.14절 A5j3).

### 20.2 API

1. **AssetRuntime 형식**(`PackageFormat.h`·`PackageReader.h`·`PackageWriter.h`·`CookedManifest.h`):
   - `BulkEntryFlags::Sidecar`, `PackageSection::Sidecar`, `PackageSidecarInfo{ fileBytes, hash, hashBlockBytes, blockHashes }`.
   - writer: `PackageBulkSource::Placement(ref)`로 Sidecar 항목을 고르고, sidecar 출력(staging 파일)을 쓰기 옵션으로 받는다(쿠킹만).
   - reader: Sidecar 항목은 Bulk 섹션 범위 대신 `Sidecar` 섹션 fileBytes 안인지·정렬·증가를 본다. `Sidecar` 섹션 크기 = 48 + 32 × hashCount, hashCount = ceil(fileBytes / hashBlockBytes), hashBlockBytes는 2의 거듭제곱(4 KiB–1 MiB).
   - sidecar 머리: `ReadSidecarHeader`(magic·판·정렬·entryCount·fileBytes·대표 AssetId·crc32 — 다르면 `CorruptData`). 런타임은 첫 열기 때 머리 64 byte를 비동기로 읽어 본다(첫 Read 앞에).
   - 매니페스트 v3 reader·검증·쓰기(판 상수 3 — `CookedManifest.h`).
2. **AssetCooker**: `CookContext`에 sidecar sink(staging 파일 — 실행기가 패키지 sink와 함께 준다), 처리기는 `PackageBulkSource::Placement`를 구현하는 쿠킹 bulk 원본(`CookChainedBulkSource` — CookBulkSource.h 36)에 배치를 표시한다(`Add(raw, PackageBulkPlacement::Sidecar)` — 20.5 1). 실행기가 staging sidecar의 크기·SHA를 매니페스트에 넣는다.
3. **런타임 손잡이**(AssetRuntime — `AssetManagerConfig`에 범위 IO 인터페이스를 더한다, 기본 구현은 EngineAssets의 `AsyncIoContext`(EngineAssetsSubsystem `io_`)를 쓴다):
   ```cpp
   // lease가 가리키는 에셋 패키지의 스트리밍 bulk를 연다(Game 스레드 — lease는 그대로 호출자에게 있다).
   // 손잡이는 패키지가 아니라 계수된 sidecar 파일(경로·크기·블록 해시 표·열린 AsyncReadFile)을 쥔다.
   Result<StreamedBulk> AssetManager::OpenStreamedBulk(const AssetLease& lease, const BulkDataRef& ref) noexcept;
   class StreamedBulk {  // move-only. Read·소멸은 아무 스레드(AudioRT 제외 — 할당이 있다)
       uint64 Bytes() const noexcept;
       Result<BulkReadHandle> Read(uint64 offset, Span<uint8> destination, BulkReadPriority priority,
                                   BulkReadCallback callback, void* context) noexcept;
   };
   using BulkReadCallback = void (*)(void* context, const BulkReadResult& result) noexcept;  // result: error(None·
                                                                                            // CorruptData·IoError·Cancelled)
   class BulkReadHandle {  // move-only
       BulkReadState State() const noexcept;  // Pending | Done | Failed | Cancelled
       void Cancel() noexcept;                // 요청만 한다 — callback은 Cancelled 또는 원래 결과로 정확히 한 번
       void SetPriority(BulkReadPriority) noexcept;  // 아직 제출하지 않았으면 큐 순서를 바꾼다(UE 굶음 승격)
       // Pending인 손잡이의 소멸은 Fatal이다(막는 소멸을 두지 않는다 — 막지 않는 해제는 Cancel 뒤 callback을
       // 받고 놓는다, UE WaitForAsyncLoadCompletion(bCancel)·백그라운드 정리와 같은 모양).
   };
   ```
   - **callback 스레드**: 블록 해시 대조와 사용자 callback은 AssetManager의 worker(로더 Prepare와 같은 WorkerScheduler)에서 돈다(IO 완료 스레드에서 돌리지 않는다 — Native backend는 완료 스레드 하나를 로더와 같이 쓴다, AsyncFile.h 97–98). callback은 짧게 돌고 다음 일은 넘긴다. callback 안의 Wait·Shutdown은 금지, 자기 손잡이 파괴는 허용한다(그때는 이미 Done이다). destination은 **callback이 돌아올 때까지** 살아 있어야 한다. Cancelled면 destination 내용은 정하지 않는다.
   - **제출 큐**: 손잡이 공용 큐가 우선순위 순서로 제출하고 동시 진행 상한(`StreamedBulkMaxInFlight`)을 둔다. 그래서 `Cancel`·`SetPriority`가 아직 제출하지 않은 요청에 실제 효과가 있다. 이미 제출한 요청의 취소는 최선 노력이다(AsyncIO 취소 — 경합하면 원래 결과).
   - **검사**: 범위가 rawBytes를 넘거나 한 요청이 `AsyncReadFile` 상한(4 GiB − 1) 이상이면 InvalidArgument, 패키지 안 bulk면 `Unsupported`, Shutdown 뒤면 `ShuttingDown`, 할당 실패 OutOfMemory다 — 즉시 실패는 callback을 부르지 않는다. 짧은 읽기·블록 해시 불일치는 `CorruptData`, IO 오류는 그 오류다.
   - **파일 수명**: sidecar 경로마다 계수된 `SidecarFile`을 연다(첫 손잡이가 비동기로 열고 머리·크기(`AsyncReadFile::Size`)를 다시 본다 — Stat과 열기 사이 교체 검출). 마지막 손잡이와 마지막 진행 요청이 끝나면 닫는다(잠금 + 계수). `BulkReadHandle`은 `StreamedBulk`보다 오래 살 수 있다(요청이 파일을 계수한다).
   - **lease와의 관계**: 손잡이는 열 때만 lease를 본다. scope Revoke·lease 반납·패키지 내림 뒤에도 손잡이는 계속 읽는다(필요한 값을 이미 복사했다).
   - **종료**: AssetManager Shutdown은 새 Open·Read를 `ShuttingDown`으로 거부하고 진행 요청을 취소한다. AssetManager 파괴 때 손잡이·진행 요청이 남으면 `platform::Fatal`이다(lease 규칙과 같다 — 11.7절 6). 그래서 손잡이를 쥐는 Subsystem(`AudioEngineSubsystem`)은 `EngineConfig::subsystems`에서 `EngineAssetsSubsystem` 뒤에 등록해(역순 정리) 자기 정리에서 손잡이를 놓아야 한다(오디오 세션 알림 — 3.08절 70의 정리 순서와 같다).
4. **오디오 쪽 사용**(AU6b — 오디오 세션 구현): 청크 캐시가 clip마다 `StreamedBulk`를 쥐고 청크 하나를 `Read` 하나로 읽는다. seek는 새 재생이라 그 청크 offset을 읽는다(AudioSystem 3.40절). 굶으면 `SetPriority`로 올린다. stop·회수는 `Cancel` 뒤 callback에서 놓는다. AudioRT는 손잡이를 쥐지 않는다.
5. **검증 명령**: `asset-load-cooked`에 `--verify-sidecars`를 더한다(모든 sidecar 전체 SHA-256·블록 해시·머리 대조 — 13절 문법에 더한다). 따로 `asset-verify` 명령은 두지 않는다.

### 20.3 단계

| 단계 | 내용 | 모듈 |
|---|---|---|
| PR12a | 패키지 포맷 판 올림(BulkIndex `Sidecar` flag·`Sidecar` 섹션·블록 해시), sidecar 파일 형식·writer·reader·머리, `bulkRawBytes` 뜻 변경·Prepare·`DecodePackageBulk`·예산에서 Sidecar 제외, 매니페스트 v3 reader·검증·`CheckCookedPackageContents`, `CookedPackageRead`의 sidecar Stat, `CookedPackageIo.h` 옛 주석 정정(짧은 읽기 CorruptData), 시험 | AssetRuntime |
| PR12b | 쿠킹: `Placement`·쿠킹 bulk 원본 배치, `CookContext` sidecar sink, staging·게시 순서, 매니페스트 sidecar 칸 쓰기·병합, 부분 쿠킹 재사용, 정리·패키징 `.rbsc`, `asset-load-cooked --verify-sidecars`, 시험 | AssetCooker·AssetCommandlets |
| PR12c | 런타임 손잡이: 범위 IO 인터페이스·기본 구현, `OpenStreamedBulk`·`StreamedBulk`·`BulkReadHandle`(제출 큐·우선순위·취소·블록 해시·worker callback·파일 계수), 종료 계약, 시험 | AssetRuntime·EngineAssets |

**진행**: PR12a 구현 완료(2026-11-28 — 대조표 14.1.121). 구현 리뷰에서 블록 수 올림 넘침, 섹션 존재 규칙(BulkIndex ⇔ Bulk 또는 Sidecar), 0 byte Sidecar 배치(패키지 안), 쿠커 bulkRawBytes 합의 Sidecar 제외, `ExpectedSidecarHeader` 입력 계약, Sandbox TestContent 에디터 패키지 20개의 판 올림을 반영했다. PR12b 구현 완료(2026-11-28 — 20.5, 대조표 14.1.123, 구현 리뷰 반영: 20.2 2·20.1 6 표기 정정, sidecar 경로의 할당 실패·쓰기 실패 시험, 검증만이면 타입 모듈 생략). PR12c 구현 완료(2026-11-28 — 20.6, 대조표 14.1.125, 구현 리뷰 반영: IO 취소를 뮤텍스 밖 핀으로, 제출 중 취소, 넓힌 범위 4 GiB 검사, worker 제출 실패 경로, 종료 순서). 지금 엔진 처리기 가운데 Sidecar를 고르는 것은 없다(오디오 AU6b가 처음 쓴다).

단계마다 리뷰어 하나다. PR12a 판 올림 뒤 Sandbox TestContent 재쿠킹·14.1 golden 재생성을 같이 한다. PR12c가 끝나면 오디오 세션에 알린다(AU6b 착수 가능 — 배치·두 번째 bulk ref·Subsystem 순서·3.11.5·3.12.4·06-Phases 수정). 렌더 세션에는 텍스처 스트리밍이 같은 API를 쓸 수 있음을 알린다.

### 20.4 시험(완료 조건 — 과하게)

- 형식: Sidecar 항목만(Bulk 섹션 없음)·섞임·없음, 두 공간의 정렬·증가(4096·64), 머리 손상(magic·판·정렬·crc·entryCount·fileBytes·AssetId), `Sidecar` 섹션 크기·hashBlockBytes·hashCount 규칙, Sidecar 항목이 fileBytes 밖, codec Zstd Sidecar 거부, 에디터 저장 Sidecar 요청 거부·에디터 패키지의 Sidecar 섹션 `CorruptPackage`, 옛 판 `UnsupportedVersion`, golden byte(패키지 + sidecar)·두 번 쓰면 같은 byte, 고정 seed 변이 fuzz의 Sidecar flag·섹션 확장.
- 로드: 로더가 sidecar byte를 하나도 읽지 않음(IO byte 계수), Prepare 할당 최댓값 < sidecar 크기, bulkRawBytes가 sidecar를 빼고 셈, `EstimatePrimaryAsset` sidecarBytes, sidecar 크기 불일치·없음 `CorruptPackage`(gate IO).
- 매니페스트 v3: 판정 순서 표, sidecarBytes 0인데 SHA 0 아님, 패키지 `Sidecar` 섹션과 매니페스트 불일치 `CorruptPackage`, v2 `UnsupportedVersion`.
- 쿠킹: 게시 순서(중간 실패에서 매니페스트가 새 sidecar를 가리키지 않음), 재사용(sidecar만 바뀌거나 지워지면 다시 쿠킹), 배치가 너겟 키·값을 바꾸지 않음, 내용 주소 경로, 전체 쿠킹이 낡은 `.rbsc`만 지움·부분 쿠킹은 보존, `--verify-sidecars`, 서버 프로필 sidecar 없음.
- 런타임: 범위 경계(0·끝·넘침·4 GiB), 짧은 읽기 `CorruptData`, 같은 크기로 byte만 바뀐 sidecar의 블록 해시 검출, IO 실패(AsyncIoFaultPoint), 취소 제출 전·뒤, 우선순위 순서, 완료 재정렬(`HoldCompletions` gate — 시간 대기 금지), callback 정확히 한 번·worker 스레드, callback 안 자기 손잡이 파괴, Pending 손잡이 소멸 Fatal(death test), 마지막 손잡이 뒤 파일 닫힘, scope Revoke·lease 반납 뒤에도 읽기, Shutdown 뒤 Open·Read `ShuttingDown`, 파괴 때 남은 손잡이 Fatal, 할당 실패 주입(전 지점), 여러 스레드 동시 Read.

### 20.5 PR12b 구현 세부(2026-11-28 — 착수 때 정함)

1. **쿠킹 bulk 원본**: `CookChainedBulkSource::Add(bytes, placement = PackageBulkPlacement::Package)`가 배치를 entry와 함께 적고 `Placement(ref)`가 새 bulk는 그 값, 그 밖은 next(없으면 Package)를 돌려준다. 새 enum을 두지 않는다(writer의 `PackageBulkPlacement`를 그대로 쓴다).
2. **sidecar 출력**: `CookContext::sidecar`(`PackageSink*`)다. 기본 `WriteCookedPackage`가 `PackageWriteOptions::sidecar`로 넘긴다. **출력이 null이면 Sidecar 배치를 패키지 안으로 돌린다**(bulk 원본을 배치만 Package로 바꾸는 어댑터로 감싼다) — 서버 프로필은 출력을 주지 않는 것으로 sidecar를 만들지 않는다(20.1 1). 지금 `TargetProfile`에는 서버 표시가 없어 실행기는 늘 출력을 주고, BS7이 서버 프로필을 더할 때 그 프로필에서 null로 둔다.
3. **실행기**(`CookRun`): 패키지처럼 sidecar도 메모리 sink에 받는다(쿠킹 패키지 byte도 메모리에 다 있다 — 20.1 6의 "staging 파일에서 잰다"는 메모리 byte에서 재는 것으로 바꾼다, 게시기가 staging에 쓰고 옮기는 순서는 같다). 크기·SHA-256을 재 로더 대조 항목(`checkEntry_`)과 `CookedPackage::sidecar`·`sidecarHash`에 넣는다. bulkRawBytes는 Sidecar 항목을 뺀다(PR12a에서 고침).
4. **게시**(`CookPublisher::Put`): sidecar가 있으면 먼저 `.staging/<sidecar 파일 이름>.tmp`에 쓰고 `Packages/<a>/<A>-<h>.rbsc`로 덮어쓰지 않고 옮긴다(같은 이름이면 크기·SHA-256 대조 — 패키지와 같은 `PlaceStaged`). 그다음 패키지, 매니페스트는 지금처럼 `Finish`에서 마지막에 교체한다 — 중간에 실패하면 게시본 매니페스트는 옛 sidecar만 가리킨다. 새로 쓴 byte 합(`BytesWritten`)에 sidecar도 넣는다. `Reuse`·병합 복사(`CopyEntry`)는 sidecar 칸을 옮긴다.
5. **재사용 판정**(`PlanCookReuse`): 패키지 파일 대조에 더해 sidecarBytes가 있으면 sidecar 파일 크기·SHA-256을 대조한다(없거나 다르면 다시 쿠킹 — sidecar만 지워져도).
6. **정리**: 전체 쿠킹의 `RemoveUnreferenced`는 새 매니페스트가 가리키는 sidecar 경로도 남긴다(낡은 `.rbsc`만 지운다). 부분 쿠킹은 지우지 않는다(지금과 같다). `Begin`의 staging 고아 정리가 sidecar 임시 파일도 지운다. 패키징 복사(10.3절)는 아직 구현이 없다 — 구현할 때 쿠킹 루트의 `Packages/` 전체(`.rbsc` 포함)를 옮긴다.
7. **`asset-load-cooked --verify-sidecars`**(13.1절 문법에 더함): `asset-load-cooked --profile=<id> [<AssetId|경로 힌트>] [--project=<dir>] [--verify-sidecars]` — `--verify-sidecars`가 있으면 대상은 선택이다. 대상이 있으면 지금처럼 로드한 뒤, 매니페스트의 sidecarBytes가 있는 모든 항목을 AssetId 순으로 본다: 패키지 파일 크기·SHA-256(`CheckCookedPackageFile`) → `ReadPackage`(타입 축 없음) → `Sidecar` 섹션이 매니페스트와 같은지(`CheckCookedPackageContents`) → `VerifySidecarFile`(아래). 성공 줄 `asset-load-cooked: <profile> sidecars verified <수>`(대상이 있으면 로드 줄 뒤), 첫 실패는 `<진단 코드>: <AssetId>: error <오류> (sidecar)`·종료 코드 1이다.
8. **`VerifySidecarFile(reader, contents, scratch, failure)`**(AssetRuntime `PackageReader.h`): sidecar 파일 전체를 scratch 크기 조각으로 흘려 읽어 파일 크기 = fileBytes, 머리(`ReadSidecarHeader`), 블록 SHA-256 전부, 전체 SHA-256 = 섹션 sha256을 본다. 다르면 `CorruptPackage` / `CorruptData`(section = `Sidecar`, detail = 첫 다른 블록 번호 또는 0), 읽기 오류는 그 오류(진단 None), 빈 scratch InvalidArgument. 범위 읽기 손잡이(PR12c)와 검증 명령이 같은 규칙을 쓴다.
9. **시험**: 쿠킹 bulk 원본 배치(새 bulk·next), sidecar 출력 null이면 패키지 안, 실행기의 sidecar 칸(로더 대조 통과), 게시 순서(sidecar 게시 뒤 패키지 단계 실패 → 매니페스트가 새 sidecar를 가리키지 않음 — sink 결과 주입), 같은 이름 sidecar 대조·손상 교체, 재사용(sidecar만 지워짐·바뀜 → 다시 쿠킹, 같으면 재사용), 전체 쿠킹이 낡은 `.rbsc`만 지움·부분 쿠킹은 보존, `VerifySidecarFile`의 각 실패(크기·머리·블록·전체·IO·조각 크기 모두), 명령(성공 줄·대상과 함께·손상 sidecar·없는 sidecar·사용법), 같은 처리기를 두 번 쿠킹하면 패키지·sidecar byte가 같다. 배치는 너겟 키에 들어가지 않는다(키는 처리기 정체·설정·콘텐츠 해시뿐이다 — 20.1 6, 따로 시험하지 않는다).

### 20.6 PR12c 구현 세부(2026-11-28 — 착수 때 정함)

1. **범위 IO 경계** `StreamedBulkIo`(`AssetRuntime/StreamedBulk.h` — 로더의 `CookedPackageIo`와 같은 모양):
   - `Open(path, pathBytes, header, fileBytes)`: 파일을 열고 크기와 머리 64 byte를 읽는다(막을 수 있다 — AssetManager는 worker 작업에서만 부른다, Game 스레드 동기 IO 없음). 결과는 구현의 파일 객체(`StreamedBulkFile*`).
   - `Read(file, read)`: `[offset, offset + bytes)`를 read.destination에 읽기 시작한다. 완료는 아무 스레드에서 `read.complete(read, result)` 정확히 한 번(`Read`가 돌아오기 전이어도 된다), 즉시 실패는 반환값이다.
   - `Cancel(read)`: 최선 노력(경합하면 원래 결과). 이 호출 안에서 complete를 부르지 않고, complete 뒤·Release 전 호출은 무동작이다(AssetManager는 자기 뮤텍스 밖에서 부르고 그동안 Release를 미룬다 — 11). `Close(file)`: 진행 중 읽기가 없을 때만.
   - complete는 구현이 자기 lock을 쥔 채 부르지 않는다. AssetManager 쪽 complete는 검증 작업을 worker에 넣기만 한다(그 제출은 할당할 수 있다).
   - 기본 구현 `AsyncStreamedBulkIo(allocator, AsyncIoContext&)` — `AsyncReadFile`(머리는 제출 뒤 `Wait`로 읽는다 — worker라 막아도 된다). EngineAssets가 자기 `io_`로 만들어 넘긴다.
   - `AssetManagerConfig::streamedIo`(null이면 `OpenStreamedBulk`는 Unsupported)·`streamedMaxInFlight`(기본 `StreamedBulkMaxInFlight` = 8, 0은 InvalidArgument). worker는 로더 worker(`config.loader.worker`)를 같이 쓴다.
2. **Package가 sidecar 정보를 쥔다**: 로드가 `PackageContents`의 Sidecar 섹션 값(fileBytes·sha256·hashBlockBytes·블록 해시 표)과 머리 기대값(bulkAlignment·Sidecar 항목 수·assetId)을 Package로 옮긴다. `Package::Sidecar()`가 `const PackageSidecarState*`(없으면 null)를 준다.
3. **`AssetManager::OpenStreamedBulk(lease, ref)`**(Game 스레드): 검사 순서 — WrongThread, Shutdown 뒤 ShuttingDown, IO 없음 Unsupported, 회수·무효 lease StaleHandle, 빈 ref InvalidArgument, Package의 bulk 조회(없는 bulkId NotFound·다른 값 TypeMismatch), 패키지 안 bulk Unsupported, 할당 실패. Package 조회는 매니저 자기 접근 문맥의 scope 안에서 한다(`With`와 같다 — 호출자가 World Tick처럼 다른 문맥 scope 안이어도 `WrongContext`가 아니다. 2026-12-19 개정 3: Subsystem OnTick의 `LevelLoader`가 sidecar 본문을 열다 실패하던 결함, Prefab 34장 PF9b 시험에서 발견). sidecar 경로는 쿠킹 루트 + `AppendCookedSidecarPath`(매니페스트 항목)다. 같은 경로의 `SidecarFile`이 있으면 계수만 올리고, 없으면 만든다(경로·기대 크기·머리 기대값·블록 해시 사본 — IO 없음).
4. **`StreamedBulk`**(move-only): `Bytes()`(rawBytes), `Read(offset, destination, priority, callback, context)` — 아무 스레드(AudioRT 제외 — 할당한다). 즉시 실패(callback 없음): 빈 StreamedBulk·null callback·`offset + destination.Size()`가 rawBytes를 넘음·블록 경계로 넓힌 읽기 범위(6 — 파일 끝에서 자름)가 4 GiB − 1 초과 InvalidArgument, Shutdown 뒤 ShuttingDown, 할당 실패 OutOfMemory. 0 byte 읽기는 IO 없이 Done(callback은 worker)이다.
5. **제출 큐**: 우선순위(`BulkReadPriority` Low·Normal·High·Critical — UE `EAsyncIOPriorityAndFlags` 축약) 높은 것 먼저, 같으면 제출 순서. 진행 IO 수가 `streamedMaxInFlight` 미만일 때만 꺼낸다. 파일이 아직 열리지 않았으면 첫 요청이 worker 열기 작업을 걸고, 요청들은 그 파일을 기다린다(진행 수에 들지 않는다). 동시에 여는 파일 수에도 `streamedMaxInFlight`를 따로 적용한다. 텍스처 수백 개가 한꺼번에 읽기 시작해도 worker를 열기 작업이 채우지 않는다. 남은 파일은 열기 작업이 끝날 때마다 이어서 연다. 열기 결과: 크기 ≠ fileBytes·머리(`ReadSidecarHeader`) 다름 → CorruptData, IO 오류 → 그 오류다. 실패는 그 `SidecarFile`에 남아(마지막 계수가 놓일 때까지) 기다리던 요청과 뒤 요청 모두 그 오류다. 다만 메모리 부족과 열기 작업을 걸지 못한 것은 파일 탓이 아니므로 기다리던 요청만 실패하고, 다음 요청이 파일을 다시 연다. 그 뒤에 새로 연 `StreamedBulk`는 실패한 `SidecarFile`을 물려받지 않고 새로 만들어 파일을 다시 연다(2026-12-29 — 글꼴 FT3d. 전에는 옛 손잡이가 하나라도 남아 있으면 에셋을 다시 읽어도 옛 실패가 이어졌다).
6. **읽기**: 요청 범위를 덮는 블록 경계 범위(파일 끝에서 자름)를 scratch에 읽는다(제출 때 할당 — 실패는 OutOfMemory 결과). IO 완료는 worker 검증 작업을 건다: 읽은 byte < 요청 → CorruptData(짧은 읽기), 덮은 블록 SHA-256이 표와 다름 → CorruptData, 맞으면 요청 범위를 destination에 복사한다. 그다음 상태를 정하고 callback, scratch 해제, 진행 수를 내리고 큐를 다시 돈다.
7. **`BulkReadHandle`**(move-only): `State()`(Pending·Done·Failed·Cancelled), `Cancel()`(아직 제출 전이면 큐에서 빼고 Cancelled — callback은 worker, 제출 뒤면 IO 취소 요청 — 결과는 Cancelled 또는 원래 결과, 검증 중·끝남은 무동작), `SetPriority(p)`(제출 전이면 큐 순서를 바꾼다). Pending인 손잡이의 소멸은 `platform::Fatal`. 상태는 callback 직전에 정해지므로 callback 안에서 자기 손잡이를 파괴할 수 있다 — 대신 Pending이 아님을 본 것이 callback이 돌아왔다는 뜻은 아니다(callback 끝은 callback 안에서 알린다). 손잡이는 StreamedBulk보다 오래 살 수 있다(요청이 SidecarFile을 계수한다).
8. **callback 스레드**: 늘 worker다. 작업 자리가 잠깐 모자란 것은 제출 실패가 아니다: `WorkerSchedulerLoaderWorker`는 `WorkerSubmitOptions::queueBeyondLimit`로 내므로 `maxInFlight`가 차 있어도 받고, 먼저 받은 작업 다음에 돈다. 이것을 실패로 두면 파일 하나를 잘못 연 것과 구분되지 않아, 다시 읽으면 될 텍스처가 계속 흐리게 남는다. worker 제출이 실패하면(종료·할당 실패) 원인을 로그에 남기고(조용한 대체 금지 — 이것이 유일한 예외 경로) 작업마다 다음과 같이 끝낸다.
   - 열기 작업: 지금 스레드에서 열지 않는다(Game 스레드 동기 IO 금지). 파일이 그 제출 오류로 실패하고(5), 기다리던 요청은 그 오류다.
   - 검증 작업(IO 완료 스레드): 해시를 그 스레드에서 하지 않는다. IO 결과가 성공이면 제출 오류로 바꾸고(이미 실패 — Cancelled·IO 오류 — 면 그 오류를 둔다) 지금 스레드에서 IO 자원을 돌려준 뒤 callback을 부른다.
   - 끝내기 작업(0 byte·제출 전 취소·파일 실패·종료 취소 — 무거운 일 없음): 정한 결과 그대로 지금 스레드에서 callback을 부른다.
   - `AssetLoaderWorker::Run`은 아무 스레드에서 동시에 불릴 수 있다(로더는 Game 스레드, 스트리밍 bulk는 worker·IO 완료 스레드).
9. **파일 수명**: `SidecarFile`은 계수(StreamedBulk 수 + 살아 있는 요청 수)가 0이 되는 스레드에서 `Close`하고 지운다(진행 IO가 없음이 계수로 보장된다).
10. **종료**: `AssetManager::Shutdown`이 새 Open·Read를 ShuttingDown으로 막고, 큐의 요청을 Cancelled로 먼저 끝내고(worker callback), 그다음 진행 IO에 하나씩 취소를 요청한 뒤(11 — 뮤텍스 밖, 할당 없음) 모든 요청의 callback이 돌아올 때까지 기다린다(명시 조건 변수 — 시간 대기 없음). 파괴 때 `SidecarFile`·요청이 남아 있으면(손잡이·StreamedBulk를 놓지 않음) `platform::Fatal`이다.
11. **동시성**: 상태는 AssetManager 안 `StreamedBulkSystem` 하나가 뮤텍스로 지키고 callback·IO 호출은 모두 뮤텍스 밖에서 한다.
   - 제출: `io.Read`가 성공해 돌아온 뒤에만 "IO 진행"으로 표시한다(완료·검증이 Read 반환보다 먼저 끝났으면 표시하지 않는다). 제출 동안 요청 계수를 하나 더 쥔다. 제출 중에 들어온 취소는 Read가 돌아온 뒤 보낸다.
   - IO 취소: 뮤텍스 안에서 요청의 IO 핀(`ioPins`)을 올리고 뮤텍스 밖에서 `io.Cancel`을 부른 뒤 핀을 내린다. 검증 작업은 핀이 0이 될 때까지(조건 변수) `io.Release`를 미룬다.
   - 시스템 수명: 끝나지 않은 요청·열기 작업 수(`outstanding`)를 Shutdown이 기다린다. IO 완료 스레드는 worker 제출 동안 이 수를 하나 더 쥔다(worker가 먼저 전달을 마쳐도 시스템이 산다). 이 수를 0으로 만드는 모든 경로(열기 예약 실패 포함 — 파일을 놓은 뒤 내린다)가 깨운다. `Read`·`Cancel`을 부른 사용자 스레드는 이 수를 쥐지 않는다. 대신 그 스레드는 StreamedBulk나 손잡이를 쥐고 있고, 그것이 남은 채 AssetManager를 파괴하면 Fatal(10)이다. 그래서 그 호출이 돌아오기 전에는 시스템이 파괴되지 않는다.
   - 할당은 `config.loader.allocator`(다른 스레드 해제가 되는 allocator — 로더와 같은 요구)다.
12. **시험**: 20.4 런타임 줄 전부. gate IO(완료를 쌓아 두고 시험이 내보냄)와 손으로 돌리는 worker로 순서를 정하고, 기본 구현은 디스크 sidecar로 범위·전체 읽기, 4 스레드 동시 읽기(시작 gate), IO 완료 실패(`AsyncIoFaultPoint::Completion`), 블록 해시 검출을 본다(실제 `WorkerSchedulerLoaderWorker`). worker 제출 실패(열기·검증·끝내기), scope Revoke 뒤 읽기·회수 lease StaleHandle, WrongThread, 진행 상한 0도 본다. 4 GiB 상한은 그만한 sidecar가 필요해 시험하지 않는다(검사는 6의 넓힌 범위 계산을 같이 쓴다).
13. **블록 범위**(2026-12-29 — 글꼴 FT3d): `StreamedBulk::HashBlock(offset)`는 offset을 담은 해시 블록을 bulk 안으로 자른 범위(`BulkByteRange`)다. bulk는 sidecar 머리와 앞 항목 뒤에서 시작하므로, 범위를 여러 번 읽는 쪽이 이 경계로 끊어 읽으면 같은 블록을 두 번 읽고 검증하지 않는다. IO가 없고 어느 스레드에서도 된다.
14. **기다리는 읽기**(2026-12-29 — 글꼴 FT3d): `AssetManager::ReadStreamedBlocking(bulk, offset, destination, asset, site)`는 매니저의 스레드와 소유를 검사하고 `StreamedBulk::ReadBlocking`(우선순위 Critical로 읽고 callback까지 기다린다)을 부르며, 기다린 시간을 동기 대기 기록에 남긴다. 기록이 필요 없는 도구와 시험은 `ReadBlocking`을 바로 쓴다. **프레임 안에서도 된다** — 11.7절 8의 규칙에서 벗어나는 이름 있는 예외이며, 글자를 그리는 자리에서 글꼴 파일의 일부가 필요한 경우(UE의 동기 LazyLoad와 Stream)만 쓴다. 새로 쓰는 곳은 이 목록에 까닭을 적는다.
   - 기다린 시간은 `site`·`asset`과 함께 로더의 동기 대기 기록(11.6절 11 — 상태 조회와 관찰자)에 남는다. 실패한 읽기도 남긴다.
   - 기다리는 자리는 시스템 뮤텍스와 조건 변수 하나로 지킨다. callback은 그 뮤텍스 안에서 끝을 알리고 그 뒤로 기다리던 쪽의 메모리를 만지지 않는다.
   - 오류(즉시): 시작 전·이 매니저가 연 것이 아닌 bulk InvalidArgument, WrongThread, 로더 callback(PostLoad·관찰자) 안 WrongContext, Shutdown 뒤 ShuttingDown, `StreamedBulk::Read`의 오류. 그 밖은 읽기 결과다.
