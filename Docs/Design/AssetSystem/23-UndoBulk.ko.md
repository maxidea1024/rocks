## 23. 저장 뒤 실행 취소가 되찾는 bulk(UB)

상태: 설계(2026-12-22, 개정 39). 요청은 MeshEditor MXR14(9.8절 5)다. 물리 세션이 구현한다.

### 23.1 문제

에디터 패키지의 bulk는 `FilePackageBulkStore`가 쥔다(7.1절 15). 저장은 그때 참조하는 bulk만 새 파일에 쓰고, 나머지 id는 저장소 테이블에서 뺀다. 그래서 아래 순서에서 원본 데이터를 잃는다.

1. LOD를 지운다(`MeshSourceData`의 bulk 참조가 끊긴다).
2. 저장한다. 그 bulk는 새 파일에 없고, 저장소 테이블에서도 빠진다.
3. 실행 취소한다. `BulkDataRef` 값은 돌아오지만 읽으면 NotFound다. 다음 저장도 실패한다.

텍스처 다시 임포트처럼 bulk 참조를 바꾸는 다른 편집도 같다. UE는 `FEditorBulkData`가 payload를 값과 함께 쥐므로 저장 뒤에도 실행 취소가 데이터를 되찾는다.

### 23.2 방법

저장이 빼려는 bulk를, 그것을 되살릴 수 있는 실행 취소 기록이 있는 동안 저장소 테이블에 **id 그대로** 남긴다. 객체의 `BulkDataRef`와 기록 상자는 고치지 않는다.

1. **대상.** 테이블에 있지만 저장의 재매핑에 없는 모든 id다. 파일 entry, 저장하지 않은 bulk(`UnsavedBulkIdBit`), 앞 저장이 이미 남긴 것을 가리지 않는다.
2. **언제 남기나.** 저장하는 패키지를 건드린 Transaction이 기록부에 하나라도 있을 때다. 되돌린 것(다시 하기 목록)도 센다. 없으면 지금처럼 뺀다. 도구·커맨드릿 저장은 기록부가 없으므로 동작이 그대로다.
3. **꼬리표.** 처음 남길 때 그 패키지를 건드린 **가장 새 Transaction의 id**를 함께 적는다. 그 저장 전에 참조가 끊겼으므로, 이 bulk를 되살릴 수 있는 기록은 모두 그 id 이하다. 참조가 끊긴 채로 있는 동안은 뒤의 저장도 꼬리표를 바꾸지 않는다. 새 기록은 끊긴 참조를 담지 못하기 때문이다.
4. **놓기는 저장할 때만 한다.** 다음 저장에서 여전히 재매핑에 없고, 그 패키지를 건드린 가장 오래된 Transaction의 id가 꼬리표보다 크면(또는 기록이 없으면) 뺀다.
   - **예외: 앞 저장 뒤에 실행 취소·다시 하기·Cancel을 적용했으면** 빼지 않고 꼬리표를 가장 새 id로 새로 적는다. 그 사이에 참조가 되살아났다가 더 새 기록이 다시 지웠을 수 있다. 예: 지우기(기록 5) → 저장 → 실행 취소 → 다시 지우기(기록 6, 이때 기록 5는 사라진다) → 저장. 꼬리표 5만 보면 빼게 되고, 기록 6을 되돌릴 때 데이터를 잃는다. 적용했는지는 기록부 전체의 적용 횟수로 본다. 다른 패키지의 실행 취소도 세므로 필요보다 오래 쥘 수는 있지만 잃지는 않는다.
   - 기록이 밀려나거나 비는 순간에는 놓지 않는다. 실행 취소로 참조가 살아난 뒤 그 기록이 없어질 수 있는데, 이때 놓으면 살아 있는 데이터를 잃는다. 저장할 때는 재매핑이 살아 있는 참조를 정확히 알려 준다.
   - 그래서 기록부가 저장소에 알릴 일이 없다. 대신 기록이 없어진 bulk는 다음 저장이나 패키지 닫기까지 메모리에 남는다.
5. **되살아난 bulk.** 실행 취소 뒤 저장하면 그 id가 재매핑에 든다. 새 파일 entry로 다시 잇고 메모리에 쥔 저장 byte를 놓는다.

### 23.3 저장소(`FilePackageBulkStore`)

1. `PrepareRebind`·`Rebind`에 `const BulkRetention* retention = nullptr`을 더한다.

   | 멤버 | 뜻 |
   |---|---|
   | `uint64 newest` | 패키지를 건드린 가장 새 Transaction id. 0이면 기록이 없다. |
   | `uint64 oldest` | 패키지를 건드린 가장 오래된 Transaction id. 0이면 기록이 없다. |
   | `uint64 applied` | 기록부가 실행 취소·다시 하기·Cancel을 적용한 횟수. 저장소는 확정한 저장의 값을 기억해 두고 견준다(23.2절 4). |

   null이면 지금과 같다.
2. **읽는 때.** `PrepareRebind`가 읽는다. 저장이 임시 파일을 쓴 뒤, 대상 파일을 바꾸기 전이라 옛 파일이 아직 있다. 준비한 plan에만 넣고 저장소는 바꾸지 않는다. 저장이 실패하면 plan과 함께 사라진다.
   - 이미 푼 bulk(저장하지 않은 것 포함)는 raw가 저장소 수명까지 남으므로 읽지 않고 테이블에만 남긴다.
   - 아직 읽지 않은 파일 entry는 **저장 byte**(압축된 그대로)와 codec·crc32를 읽어 둔다. 나중에 읽을 때 crc32·SHA-256을 확인하며 푼다.
   - 앞 저장이 남긴 저장 byte는 그대로 둔다.
3. **읽지 못하면** 저장을 멈추지 않는다. 그 id를 테이블에서 빼고 Warning을 남긴다(패키지 id, 잃은 수, 첫 오류). 읽기 오류·손상·할당 실패가 여기에 든다. 파일이 밖에서 바뀐 경우는 여기까지 오지 않는다. 읽지 않은 bulk가 남아 있으면 집합의 저장이 그 전에 `LostBulk`로 거절한다.
4. `CommitRebind`는 남긴 slot의 파일 연결을 끊고(`fileId` 0) 저장 byte와 꼬리표를 옮긴다. 할당하지 않는다.
5. `ReadStoredBulk`는 쥔 저장 byte가 있으면 그것을 준다(되살아난 bulk를 다시 압축하지 않는다). `UnloadedCount`·`Detach`는 파일 연결이 없는 slot을 이미 세지 않는다.
6. `usize RetainedBytes(uint64 oldest) const`는 꼬리표가 `oldest` 이상인 slot의 저장 byte 합이다. raw는 남기지 않았어도 메모리에 있으므로 세지 않는다.
7. id 충돌은 없다. 새 id는 `AddUnsaved`만 만들고 번호는 늘기만 한다.

### 23.4 위 계층

1. **연결점** `EditorPackageUndoRetention`(AssetDatabase): `virtual BulkRetention RetentionOf(AssetId package) const noexcept`. `EditorPackageSet::SetUndoRetention(…)`으로 단다(null이면 뗀다). `EditorPackageCloseGuard`와 같은 꼴이다. 집합의 저장이 직접 물으므로, 편집 기반을 거치지 않는 저장(경로 고치기·폴더 저장)도 같은 규칙을 따른다.
2. `AssetEditing`이 구현한다. `TransactionHistory::PackageRange(AssetId, oldest, newest)`가 Transaction마다 적힌 패키지 목록(`Transaction::Packages()`)으로 답한다. 할당 실패로 패키지를 다 적지 못한 Transaction은 모든 패키지를 건드린 것으로 본다. 적용 횟수는 `AppliedCount()`다.
   - 기록부의 id는 새 기록부마다 1에서 시작한다. 그래서 집합 하나에는 수명 동안 `AssetEditing` 하나만 단다.
3. **예산.** `TransactionLimits`에 `maxRetainedBulkBytes`(기본 1 GiB)를 더한다. 스냅샷 예산(64 MiB)과 나누는 까닭은, 큰 메시 하나가 스냅샷 예산을 넘겨 방금 한 편집의 기록까지 밀어내기 때문이다.
   - `Begin`이 오래된 기록을 버릴 때 `RetainedBytes(남은 가장 오래된 id)`가 상한 이하가 될 때까지 함께 버린다. 버린 기록의 bulk는 셈에서 바로 빠지고, 메모리는 다음 저장 때 놓인다.
   - 기록부는 크기를 연결점(`Delegate<usize(uint64 oldest)>`)으로 묻는다. 달지 않으면 0이다.
   - 가장 새 기록 하나만으로 상한을 넘으면 그 기록도 버린다(다른 예산과 같은 규칙).
4. 레벨 문서의 기록부는 따로 있고 이 연결점을 달지 않는다. 레벨 본문 bulk는 저장할 때마다 새로 만들며 실행 취소 대상이 아니다.
5. 패키지를 닫으면 저장소와 함께 사라진다. 닫을 때 기록부도 비운다(RocksStrata 19.5절).

### 23.5 UE와 다른 점

- UE는 기록이 있는 동안 payload를 값이 쥐므로 예산이 없다. Rocks는 상한을 두고, 넘으면 오래된 실행 취소부터 버린다.
- UE는 기록이 없어지면 바로 놓는다. Rocks는 다음 저장까지 쥔다.

### 23.6 단계와 시험

| 단계 | 내용 | 모듈 |
|---|---|---|
| UB1 | `BulkRetention`, 저장소의 남기기·놓기·`RetainedBytes` | AssetRuntime |
| UB2 | `EditorPackageUndoRetention`, `TransactionHistory::PackageRange`·예산, `AssetEditing` 연결 | AssetDatabase·EditorBackend |

- **저장소**: retention 없음 → 지금과 같음. 읽지 않은 파일 entry → 저장 → 옛 id로 읽기(내용·SHA-256). 이미 푼 것과 저장하지 않은 것. 두 번 저장한 뒤 읽기. 되살아난 id → 재매핑 → 새 파일에서 읽기와 `RetainedBytes` 0. 꼬리표 경계(가장 오래된 id가 같음 → 남음, 하나 큼 → 빠짐), 다시 저장해도 꼬리표 그대로, 적용 횟수가 다르면 새로 적음. 옛 파일이 바뀜 → 저장 성공·Warning·NotFound. plan을 버리면 저장소가 그대로임. 할당 실패마다 저장소가 그대로거나 그 id만 빠짐. `ReadStoredBulk`가 같은 byte·crc32를 줌.
- **집합·기록부**: 지우기 → 저장 → 실행 취소 → 읽기 → 저장 → 다시 열기. 저장 뒤 다시 하기. 지우기 → 저장 → 실행 취소 → 다시 지우기 → 저장 → 실행 취소(다른 bulk로 바꾸는 편집도). 임포트 → 실행 취소 → 저장 → 다시 하기. 다른 패키지만 건드린 기록은 남기지 않음. 기록이 밀려난 뒤 저장 → 빠짐. 실행 취소로 되살린 뒤 기록이 비워짐 → 저장 → 데이터가 남음. 예산을 넘으면 그 bulk를 되찾을 기록까지만 오래된 것부터 버림. 기록부 없는 저장은 지금과 같음.
- **메시**: `sourceLods` 길이 실행 취소가 bulk 참조까지 되돌린다(MeshEditor 9.11절).
