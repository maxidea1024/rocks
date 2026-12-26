## 24. 파생 에셋

개정 9(2026-12-26, 원본을 의존으로 내지 않는 생성기의 진단 — 24.5절). 개정 7(2026-12-26, 프로필 거르기와 참조만 하는 열기 구현 — 24.11절). 다른 에셋 하나와 짧은 값에서 정해지는 에셋이다. 파일이 없고 쿠커와 에디터 소스가 필요할 때 메모리에 만든다. 사용자는 지형 조합 머티리얼([지형 14장](../Terrain/14-MaterialCombination.ko.md) TND-M1)과 Polyte 지형의 메시([지형 16장](../Terrain/16-PolyteTerrain.ko.md) TND43)다. 지형 단계 TN5d1–TN5d3이 구현한다.

### 24.1 레시피와 id

- `DerivedAssetRecipe{ generator, source, value }`(모듈 AssetRuntime, `DerivedAsset.h`). `generator`는 생성기 이름(ASCII 영문·숫자, 1–64 byte), `source`는 원본 에셋, `value`는 생성기가 정한 정규형 글(유효한 UTF-8, 빈 글 허용)이다. 같은 뜻의 값은 같은 byte여야 하고, 그것은 생성기 쪽 encoder의 책임이다.
- `DerivedAssetId(recipe)`는 도메인 글 `Rocks.DerivedAsset.v1`과 생성기 이름, 원본 id, 값으로 `DeriveGuid`가 만든 값이다. 생성기 판은 넣지 않는다. 판이 올라도 id는 같고 쿠킹 키만 바뀐다.
- 디스크 에셋과 id가 같으면 오류다(24.4절).

### 24.2 선언 — 저장 태그

- 태그 하나가 레시피 하나다. 키는 `DerivedAsset.<생성기>`, 값은 `<원본 id 36자>|<value>`다. 파생 id는 적지 않는다. 읽는 쪽이 계산한다.
- 쓰기는 `AssetTagSink::AddDerivedAsset(recipe)`만 한다. 원본 id를 `AddAsset`과 같은 규칙으로 사본 id로 바꾸므로, 묶음으로 복제한 레벨은 복제한 머티리얼의 조합을 가리킨다. 태그 값 상한(4 KiB)을 넘으면 저장 오류다.
- 읽기는 `ReadDerivedAssetTag(key, value, out)`이다. 접두사가 다르면 거짓, 접두사는 같은데 형식이 틀리면 CorruptData다.
- 레벨은 노드 태그 hook으로 낸다. `LevelNodeTagSink::AddDerivedAsset(recipe)`는 `LevelNodeTag{ key, value, asset = 원본 }`을 둔다. 원본은 `AddAsset`과 같이 레벨의 Hard 의존이 된다. 글과 에셋이 함께 있는 태그는 이 키 접두사에서만 쓴다. 상한과 형식은 색인에 적힐 글 전체로 검사한다. `AddAsset`과 `Add`는 이 접두사를 받지 않는다(InvalidArgument).

### 24.3 생성기

`DerivedAssetGenerator`(모듈 AssetDatabase)는 상태가 없는 const 객체다.

| 함수 | 하는 일 |
| --- | --- |
| `Name()`, `Version()` | 이름과 판. 만드는 내용이 바뀌면 판을 올린다 |
| `Describe(recipe, out)` | 색인 항목의 내용: 대표 타입, export 타입, 의존(Hard·Build), 태그. **레시피만** 본다. 값이 정규형이 아니면 InvalidArgument |
| `Build(context)` | 만들어진 빈 대표 에셋을 채운다. 문맥은 열린 패키지 집합, 원본의 대표 에셋, 새 대표 에셋, 레시피다 |

- `Describe`의 의존은 만든 패키지가 실제로 갖는 의존의 상위 집합이다. 부모가 이미 가진 텍스처처럼 원본을 열어야 아는 것은 있다고 적는다. 반대로 빠뜨리면 쿠킹이 대상 밖 의존으로 실패한다.
- **원본을 의존으로 내지 않는 생성기**(개정 6). 레시피의 값이 내용을 끝까지 정하면(원본의 해시가 값에 있고 `Build`가 확인한다) `Describe`는 원본을 의존으로 내지 않는다. 원본이 바뀌어도 키가 그대로라 다시 쿠킹하지 않는다. 원본이 선언한 쪽 자신일 때(레벨)의 순환도 없다. 해시를 확인하지 않는 생성기가 원본을 빠뜨리면 낡은 결과가 남으므로, 확인이 이 방식의 조건이다.
- `Describe`가 내는 태그와 의존은 그 타입의 저장 hook이 냈을 것과 같다(지형 생성기의 시험이 hook 결과와 비교한다).
- 등록은 `CookProcessorTable::AddDerivedGenerator(generator, isCooked)`다. `isCooked(const TargetProfile&)`(null이면 늘 참)가 거짓인 프로필에서는 그 생성기의 선언을 없는 것으로 본다(24.5절). 쿠킹 처리기와 같은 자리(`RegisterProductCookProcessors`)에서 등록하므로 쿠킹 명령과 에디터 소스가 따로 할 일이 없다. 같은 이름은 AlreadyExists다. 생성기는 테이블보다 오래 산다.

### 24.4 색인의 가상 항목

- `ResolveDerivedAssets(index, generators, extra)`가 색인의 모든 디스크 항목의 태그와 `extra`(저장하지 않은 레시피 — 24.7절)를 읽어 가상 항목과 선언 간선을 만들고 `AssetIndex::SetDerivedAssets`로 넣는다. 쿠킹과 에디터 소스가 색인을 쓰기 전에 부른다. 결과는 색인이 소유하므로 색인의 allocator로 만든다.
- 색인 전체를 푸는 까닭: 부분 쿠킹이 기존 항목을 판정하기 전에 어느 레벨이 무엇을 선언하는지 알아야 한다. 색인은 이미 모든 패키지의 태그를 갖고 있으므로 레벨을 골라 푸는 것보다 단순하고 결과가 부분·전체 쿠킹에서 같다.
- **가상 항목**은 `AssetIndexEntry`와 같은 구조체다. `path`는 `/Derived/<생성기>/<id 36자>`, 파일 칸은 비고, `contentHash`는 생성기 이름·판·원본·값의 해시, `derived`는 생성기와 레시피다.
- **간선** `{ 선언한 항목, 파생 id, 문제 }`는 항목의 `dependencies`에 넣지 않고 따로 둔다. 디스크에서 읽은 의존과 섞이면 색인 캐시와 Verify가 그것을 디스크 사실로 본다.

| 함수 | 가상 항목 |
| --- | --- |
| `FindById` | 돌려준다. 디스크 항목이 먼저다 |
| `ContentDigest` | 저장된 해시를 준다. 파일을 보지 않는다 |
| `DerivedAssetsOf(id)` | 그 항목이 선언한 간선 목록(새 함수) |
| `CopyTo` | 함께 복사한다 |
| `AdoptContentHashes` | 건너뛴다. 해시가 레시피에서 정해져 옮길 것이 없다 |
| `DerivedCount()` | 가상 항목의 수(새 함수). 쿠킹 키의 그래프가 노드 자리를 `Count()`와 이 수의 합으로 잡는다 |
| `FindByPath`, `ListUnder`, `ListByType`, `FindByTag`, `Count`·`At`, `Referencers`, `Verify`, 색인 캐시 | 나오지 않는다 |

- `Referencers`에 넣지 않는 까닭: 쿠커는 Build 역방향과 머티리얼 사용 대상에만 쓴다. 앞은 원본을 고치면 파생 에셋의 키가 Hard로 바뀌므로 필요 없고, 뒤는 static 변형을 어차피 건너뛴다. 에디터의 지우기·참조 보기에 파일 없는 항목이 나오면 안 된다.
- 색인을 다시 읽어도 가상 항목은 남는다. 다음 `ResolveDerivedAssets`가 새로 맞춘다. 내용이 같으면 아무것도 바꾸지 않는다. 바뀌면 `DerivedRevision()`이 오르고 `Revision()`은 그대로다(게시 준비가 그 값을 비교한다). 이때 `FindById`가 준 가상 항목의 포인터는 `Revision()`이 그대로여도 무효가 된다. 포인터를 쥐는 쪽은 두 revision을 함께 본다.
- **마운트.** 가상 항목은 원본과 같은 마운트에 속한다(원본이 색인에 없으면 `/Game`). 그래서 참조 방향(4.8절 5)과 쿠킹 대상에서 꺼진 플러그인(4.8절 8)의 규칙이 원본과 같다: 게임 기능 플러그인의 레벨은 그 플러그인의 머티리얼로 조합을 선언할 수 있고, 볼 수 없는 마운트의 원본으로 선언하면 선언한 항목의 오류 CrossMountReference다.
- **문제.** 선언한 항목이 쿠킹 대상일 때만 그 항목의 오류 진단이 된다. 쓰지 않는 레벨의 낡은 태그가 다른 쿠킹을 막지 않는다.

| 문제 | 진단 |
| --- | --- |
| 태그 형식이 틀림, 생성기가 값을 거부함 | CorruptPackage |
| 등록되지 않은 생성기 | UnsupportedVersion |
| 디스크 에셋과 같은 id | DuplicateAssetId(related = 파생 id) |

### 24.5 쿠킹

- 대상 계산(`CookTargets`), 순서(`CookRun::Order`), 키의 Hard 그래프(`CookKeys`), 에디터 소스의 준비 폐포는 항목의 의존을 돈 뒤 `DerivedAssetsOf`를 Hard 간선으로 돈다. 순서와 키는 공용 함수 `ForEachHardCookEdge`를 쓴다. 대상 계산은 풀리지 않은 선언의 진단이, 준비 폐포는 처리기의 의존 판정이 있어 직접 돈다. 그래서 조합이 바뀌거나 원본이 바뀌면 선언한 레벨의 cookKey도 바뀐다.
- **프로필**(개정 6). 풀린 선언 간선은 `CookDerivedEdges`가 등록 때 받은 `isCooked`로 거른다. 대상 계산, `ForEachHardCookEdge`, `CookContext::derivedAssets`, 준비 폐포, 레벨 쿠킹(구운 레벨의 선언과 본문에서 다시 모은 것)이 모두 이것을 쓴다. 한 곳이라도 빠지면 매니페스트에 쓰지 않는 에셋이 남거나 "선언하지 않은 파생 에셋" 경고가 난다. 문제가 있는 간선의 진단은 거르지 않는다.
- **키.** 파생 에셋의 cookKey는 위 `contentHash`, export 타입의 기본값, 원본의 cookKey(Hard 의존)로 정해진다. 원본이나 생성기 판이 바뀌면 다시 쿠킹한다.
- **부모.** 원본이 없거나 NeverCook이면 파생 항목의 Hard 간선이 기존 규칙대로 오류 진단을 낸다. 레벨은 원본도 Hard로 참조하므로 레벨에도 같은 진단이 난다. Error 로그 한 줄이 파생 id, 생성기, 원본, 선언한 패키지 경로를 적는다. 원본을 의존으로 내지 않는 생성기의 항목에는 그 간선이 없으므로, 원본이 색인에 없거나 id가 겹치면 대상 계산이 파생 항목에 같은 진단을 한 번 낸다. NeverCook 원본은 괜찮다: 쿠킹하지 않는 원본도 열어서 만든다(개정 9).
- **패키지.** 선언한 패키지의 쿠킹 결과는 파생 에셋을 객체로 참조한다. 쿠커가 `CookContext::derivedAssets`에 선언한 id를 주고, 그 타입의 쿠킹 처리기가 `context.dependencies->OpenForReference`로 열어(24.6절) 참조 필드에 넣는다. 레벨은 `LevelAsset::assetReferences`다. 셀로 나눈 레벨은 셀에만 실리는 것을 그 셀의 `StreamingCellRecord::assets`(Soft)에 두어, 셀이 내려가면 메모리에서도 내려간다(월드 스트리밍 3.6절 규칙 1). 객체로 참조하면 import와 Hard 의존, 메모리에 남는 근거가 보통 참조와 같고 패키지 형식은 그대로다.
- 쿠커는 쓴 패키지를 다시 읽을 때 선언한 간선이 모두 Hard나 Soft 의존으로 있는지 본다. 하나라도 없으면 처리기가 선언을 빠뜨린 것이므로 그 에셋의 쿠킹이 MissingDependency로 실패한다.
- **기존 항목.** 가상 항목은 부분 쿠킹의 뿌리가 되지 않는다. 선언 간선으로만 닿는다. 걷기가 끝난 뒤 닿지 않은 기존 파생 항목은 사라진 항목이다. 뿌리로 넣으면 쿠킹하지 않는 레벨의 낡은 선언이 매니페스트에 조합을 남기고, 부분 쿠킹과 전체 쿠킹의 결과가 달라진다.
- 에디터 소스는 뿌리를 경로가 아니라 id로 넘긴다(`CookTargetRequest::assets`). 가상 항목은 경로로 찾을 수 없다. EditorSource 모드는 `paths`와 `assets` 가운데 하나는 있어야 한다.
- prefab의 Hard 폐포(`WorldBodyCookKey`)는 선언 간선을 따르지 않는다. prefab은 파생 에셋을 선언하지 않는다. 배치한 레벨이 자기 태그로 선언한다.

### 24.6 패키지 만들기

`EditorPackageSet::Open(id)`이 가상 항목을 만나면 파일을 읽는 대신 만든다. 파일 이름으로 경로를 만드는 준비 단계보다 먼저 갈라진다.

1. 열려 있던 패키지의 목록을 적어 둔다.
2. 항목의 Hard·Build 의존과 원본을 연다. 원본은 의존으로 내지 않았어도 연다(개정 6). 하나라도 실패하면 그 진단으로 실패한다.
3. 패키지와 빈 대표 에셋을 만들어 공개하고 집합에 넣는다. `Create`는 쓰지 않는다. 저장하지 않은 새 패키지로 표시되어 쿠킹이 Busy로 거부한다.
4. 생성기의 `Build`를 부른다. `Build`가 다른 패키지를 열 수 있으므로 그 뒤에는 id로 다시 찾는다.
5. 어디서 실패하든 1의 목록에 없는 패키지를 모두 닫는다. 디스크 패키지 열기와 같은 약속이다.

- **참조만 하는 열기**(개정 6). `OpenForReference(id)`는 가상 항목이면 3까지만 하고 빈 대표 에셋을 돌려준다. 쿠킹 패키지에 객체 참조를 적는 데에는 id와 타입이면 된다. 의존과 원본은 열지 않는다. 뒤에 같은 id를 `Open`하면 2와 4를 그 패키지에 한다. 실패하면 앞의 참조가 남아 있을 수 있으므로 패키지를 닫지 않고 채우지 않은 것(`EditorPackageInfo::unfilled`)으로 둔다. 그때 생성기는 다음에 같은 에셋을 다시 받으므로, `Build`는 필드에 더하지 않고 통째로 바꾼다. 디스크 에셋이면 `Open`과 같다. 레벨 쿠킹이 선언한 파생 에셋을 여는 데 쓴다: 만들지 못하는 것은 파생 에셋 자신의 쿠킹이 알린다. 쿠커는 채우지 않은 패키지가 대상의 차례에 열려 있으면 `Open`으로 채운 뒤 쿠킹하므로 빈 패키지를 쓰지 않는다.
- **만들 수 있는 집합.** `EditorPackageSet::SetDerivedGenerators`로 생성기 테이블을 준 집합만 만든다. RAII `DerivedGeneratorScope`가 처리기 테이블의 생성기를 걸고 끝나면 되돌린다. `CookPackages`뿐 아니라 `CookProject`의 산출물 단계와 에디터 소스의 `OnPrepared`까지 건다. 머티리얼 셰이더 묶음을 다시 만드는 hook이 그때 파생 머티리얼을 연다. 그래서 색인을 푼 테이블과 패키지를 만드는 테이블이 늘 같다. 에디터 화면이 쓰는 집합에는 걸지 않으며, 그 집합의 `Open`은 PermissionDenied다. 거기서 만들면 파생 패키지가 원본을 참조해, 화면에 보이지 않는 패키지 때문에 원본을 닫거나 지울 수 없게 된다. 원본을 고쳐도 옛 내용으로 남는 문제도 생긴다.
- `AssetService`의 지우기와 임포트 상태는 id를 직접 받으므로 가상 항목이면 PermissionDenied다. 파일 이름이 비어 있어 그대로 두면 `Content` 디렉터리를 가리킨다.
- `EditorPackageInfo::derived`가 참이다. dirty가 아니므로 쿠킹의 "저장하지 않은 패키지" 검사에 걸리지 않는다. 저장, 복제, 이동은 PermissionDenied다. 외부 변경 검사는 늘 같음이다. 원본 재구성 hook은 부르지 않는다.
- 만든 패키지는 다른 패키지와 같은 규칙으로 닫힌다. 다시 열면 다시 만든다.
- 디스크 패키지는 파생 id를 의존으로 갖지 않는다. 그래서 열기의 닫힘 계산은 바뀌지 않는다. 가상 항목을 의존으로 갖게 될 저장은 InvalidArgument로 실패하고 Error 로그가 두 에셋을 적는다.

### 24.7 에디터의 저장하지 않은 레시피

- Runtime interface `DerivedAssetRecipes`(AssetRuntime): `Acquire(recipe) → Result<DerivedAssetUse>`. `DerivedAssetUse`는 이동만 되는 RAII이고 파생 id를 준다. `AssetManager::DerivedRecipes()`가 돌려주며 게임에서는 null이다.
- 에디터 소스가 구현한다. 레시피마다 사용자 수를 세므로 World 둘이 같은 레시피를 써도 하나가 놓을 때 사라지지 않는다. `Acquire`는 돌아오기 전에 색인에 그 항목을 넣는다. 바로 다음의 에셋 요청이 색인에서 그 id를 찾기 때문이다. 색인이 최신이면 그 레시피 하나만 넣고(`AddDerivedAsset`) 나머지는 다시 풀지 않는다. 지형 컴포넌트 여럿이 차례로 `Acquire`해도 생성기는 레시피마다 한 번 불린다. 저장하지 않은 레시피에는 선언한 항목이 없으므로 값 거부(InvalidArgument), 모르는 생성기(NotFound), id 겹침(AlreadyExists)은 `Acquire`가 바로 돌려준다.
- 사용자 수가 0이 되어도 그 id의 준비 handle이 남아 있으면 레시피를 둔다. 준비 중인 일은 handle이 있는 동안만 결과를 쓰므로 따로 보지 않는다. 다른 레시피의 원본인 레시피도 그 레시피가 있는 동안 둔다. 레시피는 색인을 다음에 맞출 때 빠진다(놓기는 색인을 바꾸지 않아 어느 때나 할 수 있다). 그때도 색인이 최신이면 그 항목만 뺀다. 그 사이 저장된 패키지가 선언한 항목은 남는다. 에셋 요청의 해제는 늦게 처리되므로, 사용자의 해제 순서만으로는 게시 handle이 먼저 사라진다고 할 수 없다.
- 소스는 `Begin`, 로드 없는 조회(`AssetType`·`PrimaryInfo`), 일 넘기기, `Initialize`의 기록 거르기 앞에서 색인 revision이 바뀌었으면 `ResolveDerivedAssets`를 부른다. 다른 쪽이 같은 색인을 다시 풀었으면(`DerivedRevision`이 다름) 저장하지 않은 레시피가 빠졌을 수 있으므로 역시 부른다. 디스크 태그에서 읽은 레시피는 `DerivedAssetDeclarations`가 색인 revision마다 한 번만 모은다. 조회도 넣은 까닭은 지연 명령이 `Begin`보다 먼저 `AssetType`을 묻기 때문이다. 준비 통지 안의 조회는 색인을 바꾸지 않고 있는 그대로 답한다.
- 준비 스레드의 스냅숏은 두 revision을 비교한다. 가상 항목만 바뀌었으면 그 부분만 복사한다(`CopyDerivedTo`).
- 쓰는 쪽은 `DerivedAssetUse`와 에셋 요청을 어떤 순서로 놓아도 된다. 소스를 파괴할 때 남은 `DerivedAssetUse`가 있으면 Fatal이다(client·listener와 같다).
- 저장된 레벨의 조합은 에디터를 다시 켜도 색인 태그에서 풀리므로 쿠킹 기록을 재사용한다. 저장하지 않은 레시피의 기록은 다시 켤 때 지워진다.

### 24.8 게임

쿠킹 패키지와 매니페스트에는 보통 에셋과 같은 항목으로 들어 있다. 레벨의 참조 필드에 있으므로 로더가 함께 싣고, 레벨이 있는 동안 메모리에 남는다. 스트리밍 셀에만 실리는 것은 셀을 편입하기 전에 싣고 셀과 함께 놓는다. 게임에는 레시피와 생성기 코드가 없다. 매니페스트에 없는 id의 요청은 NotFound이고, 쓰는 쪽이 Error를 남기고 자기 기본값을 쓴다.

### 24.9 단계와 시험

| 단계 | 내용 | 시험 |
| --- | --- | --- |
| TN5d1 | 레시피·id·태그, 생성기와 등록, 가상 항목, 패키지 만들기, 키·대상·순서, 레벨 쿠킹의 참조, 지형 조합 생성기 | id 고정 값, 태그 왕복·손상·상한. 색인: 표의 함수마다 나옴·안 나옴, Refresh 뒤 유지, 같은 내용이면 revision 그대로, 문제 넷. 열기: 두 번 만들어 같은 쿠킹 byte, `Build` 실패 뒤 집합이 그대로(원본과 `Build`가 연 것까지), 저장 거부, 생성기 없는 집합의 거부, 파생 id를 참조하는 디스크 패키지 저장 거부. 쿠킹: 쓰는 조합만, 원본·생성기 판·값이 바뀌면 다시, 그대로면 재사용, 선언을 빠뜨린 처리기는 실패 |
| TN5d2 | 부분 쿠킹, 사라진 조합, 묶음 복제, 게임 로드 | 기존 조합이 있는 부분 쿠킹, 선언이 사라지면 매니페스트에서 빠짐, 부모 없음·NeverCook, 쓰지 않는 레벨의 낡은 태그는 막지 않고 조합을 매니페스트에 남기지 않음(전체 쿠킹과 같은 결과), 복제한 레벨은 복제한 원본의 조합, 레벨을 로드하면 조합도 준비되고 레벨이 있는 동안 남음 |
| TN5d3 | 에디터 소스와 `DerivedAssetRecipes` | 저장하지 않은 레시피 쿠킹, 다시 켰을 때 재쿠킹 0, World 둘이 쓰다 하나만 닫기, `Acquire` 바로 뒤의 요청, 요청보다 먼저 놓기, `Acquire`의 오류 셋, `Thread`·`Inline` 둘 다 |

### 24.10 UE와 다른 점

UE는 조합 instance를 레벨 패키지의 하위 객체로 저장한다. Rocks의 쿠킹·셰이더 묶음·렌더 캐시·로드는 모두 에셋 단위라 하위 객체 길을 새로 두지 않는다. 레벨과 스트리밍 셀이 같은 조합을 한 번만 싣는 이점도 있다(지형 14.3절 TND-M1).

### 24.11 개정 기록

- 개정 9(2026-12-26): 원본을 의존으로 내지 않는 생성기의 원본 진단(24.5절 "부모"). 지형 TN15f2 리뷰 반영이다.
- 개정 8(2026-12-26): 플러그인 마운트(4.8절)를 병합하며 가상 항목의 마운트를 원본에 맞춤.
- 개정 7(2026-12-26): 개정 6 가운데 프로필 거르기와 참조만 하는 열기를 구현했다(지형 TN15f2b). 거르기는 `CookDerivedEdges`(AssetCooker) 하나이고, `CookKeyRequest::profile`과 `CookContext::processors`를 더했다. 구현하며 바뀐 것: 빈 패키지는 거부하지 않고 쿠커가 채운다. 시험: `EditorPackageDerived_ReferenceOpensShell`·`_ReferenceErrors`·`_OpensUndeclaredSource`·`_AllocationFailures`의 채우기 부분, `CookDerived_ProfileFiltersGenerators`·`_SourceDeclaresItself`, `LevelDerivedCook_FiltersByProfile`, `_SplitsByBody`의 참조 부분. 문법 검사만 했고 빌드와 실행은 다음 묶음이다.
- 개정 6(2026-12-26): 레벨에서 만드는 파생 에셋(지형 16장 TN15f)에 맞춤. 원본을 의존으로 내지 않는 생성기, 프로필마다 거르는 선언, 참조만 하는 열기. 구현은 TN15f2다.
- 개정 5(2026-12-23): TN5d3 리뷰 반영. 레시피 하나만 넣고 빼는 길(`AddDerivedAsset`, `AssetIndex::InsertDerivedAsset`·`RemoveUnsavedDerivedAsset`)을 두어 `Acquire`마다 모두 다시 풀던 것을 없앴다. 쓰임이 없어진 `CheckDerivedAsset`은 지웠다. 준비 중인 레시피의 원본도 남긴다. `AssetType`·`PrimaryInfo`도 색인을 맞춘다. 별칭으로 고른 파생 에셋의 임포트 상태도 거부한다. 시험: `AssetIndexDerived_AddsAndRemovesOne`, `EditorAssetSourceDerived_AcquiresWithoutResolvingAll`·`_SavedDeclarationOutlivesUse`·`_KeepsSourceOfPendingRecipe`·`_ChangesWhileJobRuns`·`_IndexAllocationFailure`. 문법 검사만 했고 빌드와 실행은 다음 묶음이다.
- 개정 4(2026-12-23): TN5d2·TN5d3 구현. TN5d2는 시험만으로 확인했다(부분 쿠킹, 사라진 조합, 부모 없음·NeverCook, 레벨 로드). TN5d3은 `DerivedAssetRecipes`·`DerivedAssetUse`(AssetRuntime), 에디터 소스의 `EditorDerivedRecipes`, 선언을 모아 두는 `DerivedAssetDeclarations`다. 구현하며 찾은 것: 생성기를 `CookPackages` 동안만 걸면 셰이더 묶음을 다시 만드는 단계가 파생 머티리얼을 열지 못하므로 `DerivedGeneratorScope`로 산출물 단계와 `OnPrepared`까지 건다. 소스의 뿌리가 id로 바뀌어 빠지는 같은 경로 파일 진단(DuplicatePath)을 id 뿌리에도 둔다. 준비 중인 일은 따로 보지 않고 준비 handle만 본다. TN5d1 리뷰 반영: 만들다 실패한 의존을 쿠킹 진단과 로그가 가리킴, id로 지우기·임포트 상태의 거부, 지형 조합 시험을 장면마다 나눔(노드 목록은 프로세스에 하나라 두 번 등록할 수 없다), 36글자이지만 id가 아닌 태그 시험. 시험: `CookDerived_PartialCook*`·`_LostSourceKeepsPublished`·`_ArtifactStageOpensDerived`·`_IdRootRejectsDuplicatePath`, `LevelLoader_DeclaredDerivedAssetsStayResident`, `EditorAssetSourceDerived_*`(9), `AssetIndexDerived_DeclarationsFollowRevision`, `DerivedAsset_UseReleasesOnce`, `AssetDelete_RefusesDerivedAsset`, 죽음 시험 `source-derived-use`. 문법 검사만 했고 빌드와 실행은 다음 묶음이다.
- 개정 3(2026-12-23): TN5d1 구현(AssetDatabase·AssetCooker·LevelAssetsEditor, 지형 생성기는 지형 14.5.1절). 색인을 푸는 함수는 allocator 인자를 받지 않는다. 생성기 테이블은 패키지 집합의 설정이 아니라 `SetDerivedGenerators`로 준다. 명령이 집합을 처리기 테이블보다 먼저 만들기 때문이다. 시험: `AssetIndexDerived_*`(9), `EditorPackageDerived_*`(6), `CookDerived_*`(6), `LevelCook_CooksLevelPackage`의 선언 부분. 문법 검사만 했고 빌드와 실행은 다음 묶음이다.
- 개정 2(2026-12-23): 설계 리뷰 반영. 쿠킹 패키지에 import 없는 Hard 의존을 더하려던 안을 버림(로더가 디코딩한 참조와 의존 목록을 대조해 CorruptPackage로 거부하고, 참조가 없으면 로드 뒤 곧 닫힌다). 가상 항목은 부분 쿠킹의 뿌리가 아님. 가상 항목을 건너뛰어야 하는 색인 함수, 열기 실패의 되돌림, 에디터 화면 집합의 거부, 저장하지 않은 레시피의 수명과 오류를 더함.
- 개정 1(2026-12-23): 설계.
