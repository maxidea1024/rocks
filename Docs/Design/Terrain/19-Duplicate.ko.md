# 지형 — 19. 지형의 복제

[목차](README.ko.md)

## 19. 지형의 복제(AD3)

지형을 고르고 Duplicate하면 땅, 칠, edit layer, spline, region이 모두 같은 새 지형이 생긴다. 두 지형은 서로 독립이다. 바탕은 Actor 복제([RocksStrata 59장](../RocksStrata/59-ActorDuplicate.ko.md))다. 이 장은 지형이 거기에 더하는 것만 정한다.

상태: 구현(AD3a–AD3c, 개정 310). 교차 검증에서 바뀐 것은 19.9절이다. 측정이 남았다.

### 19.1 확인한 UE 5.8 사실

`L`은 `Engine/Source/Runtime/Landscape`, `LP`는 `Engine/Plugins/Editor/LandscapePatch/Source/LandscapePatch`다.

| 사실 | 근거 |
|---|---|
| `ALandscape`는 복사할 수 있다. `ALandscapeStreamingProxy`는 `ShouldExport()`가 거짓이라 알림 없이 빠진다 | `L/Classes/LandscapeStreamingProxy.h:50`, `EditorExporters.cpp:487` |
| proxy가 빠지므로, component가 모두 proxy에 있는 World Partition 지형을 복제하면 땅이 없는 지형이 생긴다 | 위와 같음 |
| 붙인 지형과 같은 `LandscapeGuid`가 World에 있으면 `LandscapeGuid`와 `OriginalLandscapeGuid`가 새 값이다 | `L/Private/LandscapeEdit.cpp:5279–5289` |
| 함께 고른 Blueprint brush는 참조가 사본끼리 이어진다. 고르지 않은 brush는 주인만 새 지형으로 바뀌고, 옛 지형의 layer에도 남는다 | `EditorFactories.cpp:1167–1179`, `L/Private/LandscapeEdit.cpp:5291–5297` |
| 복사된 Nanite component를 없앤다. spline의 메시도 복사하지 않는다 | `LandscapeEdit.cpp:5300–5306`, `LandscapeSplines.cpp:2290`, `3319` |
| edit layer 전체를 다시 병합한다 | `LandscapeEdit.cpp:5309`, `5314–5322` |
| edit layer의 GUID는 그대로다. 그런데 패치는 자기 지형에 layer가 없으면 모든 지형에서 이 GUID만으로 찾는다 | `L/Classes/LandscapeEditLayer.h:344`, `LP/Private/LandscapePatchComponent.cpp:588–616` |
| 복사한 패치는 다시 붙고 우선순위도 다시 정한다. 고르지 않은 패치는 원래 지형에 남는다 | `LP/Private/LandscapePatchComponent.cpp:199–262` |

### 19.2 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| TND69 | `Terrain`을 복제하면 그것을 주인으로 가리키는 region도 모두 함께 복제한다. region만 고른 복제는 거부한다 | region은 지형의 땅을 나눠 든 것이다. UE처럼 주인만 복사하면 땅이 없는 지형이 생긴다. 에디터는 레벨을 통째로 열어([9.8절](09-Regions.ko.md)) 빠진 region이 없다 |
| TND70 | `terrainGuid`와 edit layer의 GUID를 모두 새로 짓는다 | Rocks에서 layer의 GUID는 World에서 하나뿐이다. 패치의 layer 찾기, 우선순위, 크기 바꾸기의 다시 묶기가 GUID만 견준다. 같은 값이 둘이면 원래 지형의 크기를 바꿀 때 사본의 패치까지 끌려간다. 크기 바꾸기도 새로 짓는다([8.9.8절](08-ImportExport.ko.md)). UE는 그대로 두고 같은 문제를 가진다 |
| TND71 | 패치와 brush는 저절로 더하지 않는다. 함께 고르면 사본이 새 지형에 붙고, 고르지 않으면 원래 지형에 남는다 | 따로 놓인 Actor다. UE의 패치와 같다. UE처럼 brush의 주인을 빼앗지는 않는다 |
| TND72 | 지형과 함께 복제한 패치는 우선순위를 다시 정하지 않는다 | 다시 정하면 `KeepOriginal`인 것과 `AcquireHighest`인 것의 앞뒤가 바뀌어 땅의 모양이 달라진다. 새 지형에는 견줄 다른 패치가 없다 |
| TND73 | spline의 메시를 든 Actor(`TerrainSplineMeshesActor`)와 Polyte 묶음은 복사하지 않고 새로 만든다 | 파생 데이터다. 앞의 것은 이름을 지형의 GUID에서 짓고, 뒤의 것은 메시의 번호가 지형의 GUID를 담아 옛 묶음으로는 찾지 못한다 |

### 19.3 Actor 복제에 더하는 것

EditorBackend는 지형을 모른다. World 모듈에 에디터 전용 가상 함수를 더한다.

```cpp
// Actor: 함께 복제해야 하는, 이 Actor의 일부인 Actor를 out에 더한다. 기본은 없다.
virtual Result<void> AppendDuplicateParts(Array<ObjectHandle>& out) const noexcept;

// Actor와 ActorComponent: 사본을 등록하기 전에 한 번 부른다.
virtual Result<void> OnDuplicated(ActorDuplicateContext& context) noexcept;

class ActorDuplicateContext {
    // actor가 이번에 만든 사본이면 그 소스, 아니면 null이다.
    ObjectHandle SourceOf(ObjectHandle actor) const noexcept;
    // 사본 owner와 그 일부가 함께 쓰는 새 GUID다. 같은 old에는 같은 값을 준다. null은 null이다.
    Result<Guid> FreshGuid(ObjectHandle owner, const Guid& old) noexcept;
};
```

- **일부.** `DuplicateActorsRecorded`가 받은 목록 뒤에 일부를 더한다. 일부의 일부도 더한다. 둘이 같은 Actor를 일부라고 하면 `InvalidArgument`다.
  - 일부로는 `ClassRefuses`인 Actor도 받는다. prefab 인스턴스와 저장하지 않는 Actor는 그대로 거부한다.
  - 다른 목록 항목의 일부인 Actor가 목록에도 있으면 거부하지 않는다. 한 번만 복제하고 `copies`의 그 자리에 사본을 준다. 지형과 region을 함께 고른 경우다.
  - `copies`는 받은 목록의 사본만 돌려준다. 일부의 사본은 기록과 되돌리기에 함께 든다.
  - `offset`은 일부에도 같은 양이다. 사본에 붙은 것은 부모를 따라간다.
- **GUID의 범위.** `FreshGuid`는 뿌리(부른 쪽이 고른 Actor)마다 따로다. 레벨 인스턴스 둘에 든 같은 지형을 함께 복제해도 두 사본의 값이 다르다. `owner`가 이번 사본이 아니면 `InvalidArgument`다.
- **때.** 부착, 자리, 이름을 모두 쓴 뒤이고 이벤트를 잇기 전이다. 필드, `SoftEntityId`, 편집 데이터가 다 차 있고 아무것도 등록하지 않았다. 사본마다 Actor가 먼저고 그 component가 다음이다. 여기서 World의 구조를 바꾸지 않는다.
- `OnDuplicated`가 실패하면 복제 전체가 실패하고 사본을 모두 지운다. redo는 부르지 않는다. 기록이 바뀐 뒤의 값을 담는다.
- **편집 데이터의 메모리.** 지금은 모든 노드의 데이터를 배열 하나에 모은다. 큰 지형은 수백 MB다. 사본을 만든 뒤 노드마다 쓰고 읽는 것으로 바꾼다(`WriteNodeNativeEditData`, `ReadNodeNativeEditData`). 가장 큰 노드 하나만큼만 든다.

### 19.4 구조 기록의 한도

이미 있던 결함이다. 삭제와 undo의 스냅샷(`SubtreeRecord::Snapshot`)과 되살리기(`World::RestoreActor`, `RestoreComponent`)가 그래프의 기본 한도를 쓴다. 기본값은 객체 4096개, 64 MiB다. 63칸 component로 만든 4033² 지형은 region이 없으면 한 Actor가 객체 8천 개를 넘어서, 지우거나 만들기를 되돌리면 `CapacityExceeded`로 실패한다.

레벨 본문과 같은 한도(`MakeLevelGraphLimits`, 외부 참조는 복제와 같은 수)를 쓴다. World 모듈은 레벨의 한도를 모르므로 되살리는 쪽이 `WorldRestoreLoaded::limits`로 준다. null이면 지금의 기본값이다.

한도를 올리면 큰 지형의 삭제가 기록부의 스냅샷 예산에 걸린다. 예산을 넘은 삭제는 바로 되돌릴 수 있지만 다음 편집을 시작할 때 버려진다. 예산을 64 MiB에서 256 MiB로 올린다(UE `UndoBufferSize`와 같다). 그래도 혼자서 예산을 넘은 것을 버리면 이름과 크기를 Warning으로 남긴다([RocksStrata 17.8절](../RocksStrata/17-StructuralChanges.ko.md)).

### 19.5 지형이 하는 일

- `Terrain::CanBeDuplicated()`는 참이다. `TerrainRegion`은 거짓이다.
- `Terrain::AppendDuplicateParts`는 World의 region 가운데 `terrain`이 이 Actor를 가리키는 것을 모두 더한다. 색인(`TerrainInfo`)은 쓰지 않는다. 색인은 GUID로만 묶어 같은 GUID를 가진 다른 지형의 region까지 들고, component 크기가 어긋나 등록하지 못한 region은 빠져 있다. 빠진 채 복제하면 알리지 않고 땅이 없는 사본이 된다.
- `TerrainProxy::OnDuplicated`(주인과 region)
  1. `terrainGuid`와, 주인이면 `editLayers`의 `guid`를 `FreshGuid`로 바꾼다.
  2. component마다 편집 데이터의 layer GUID(`layers`, `merged`의 brush 단 줄)를 같은 값으로 바꾸고 줄의 차례를 다시 맞춘다. 패치의 줄은 그대로 둔다. 옛 layer를 가리키는 줄은 지운 것으로 보고 다시 병합한다. 줄까지 바꾸면 로드하지 않은 레벨의 패치가 "빠진 것"으로 남아 쿠킹을 막는다.
  3. 이웃 지형의 경계 높이(`neighborEdges`)를 비우고, 비운 component에 높이 병합을 예약한다. 옮긴 사본의 이웃은 원래 지형의 이웃이 아니다. 로드하지 않은 이웃의 줄은 저절로 지워지지 않는다.
  4. `polyteGroups`를 비운다. 저장할 때 다시 만들고, 그때까지는 높이맵으로 그린다(새 지형과 같다).
- **region의 자리.** `TerrainRegion::OnDuplicated`가 새 주인의 자리에서 다시 계산한다(`TerrainRegionPlace`, 등록의 맞추기와 같은 식). 주인과 region을 따로 옮기면 마지막 자리의 반올림이 다를 수 있다. 등록은 값을 정확히 견주므로 region을 고치고 레벨을 바뀐 것으로 표시하는데, 그 변경은 undo 기록에 없다.
- **region의 이름.** 이름 뒤의 `_Region_X0_Y1`은 칸이다. 겹치지 않게 숫자를 올리면 없는 칸의 이름이 된다. 소스의 이름이 도구가 지은 모양 그대로면 새 주인의 이름으로 다시 짓는다. 사용자가 바꾼 이름이면 Actor 복제가 지은 이름을 둔다. 이름을 짓는 함수를 `TerrainTools`에서 `Terrain`의 에디터 코드로 옮겨 함께 쓴다.
- `TerrainPatchComponent::OnDuplicated`와 `TerrainBrush::OnDuplicated`: `terrain`이 이번 사본을 가리키면 `editLayer`를 `FreshGuid(그 지형, 옛 값)`으로 바꾼다. 아니면 그대로다.
- `TerrainPatchPlacement`는 패치의 지형이 같은 만들기 묶음에 있으면 우선순위를 두고 자리만 붙인다.
- `region`의 `terrain`, 패치와 brush의 `terrain`은 Actor 복제가 사본으로 고친다.

등록한 뒤에는 이미 있는 처리기가 맡는다.

| 일 | 처리기 |
|---|---|
| 주인과 region의 자리 맞추기 | 지형 색인. region이 먼저 등록되어도 같다 |
| 렌더 데이터, 충돌, grass | 등록이 예약한다 |
| 함께 복제하지 않은 패치와 brush의 남은 결과를 지우고 다시 병합 | 패치 살피기([15장](15-Patches.ko.md)), brush 살피기([18장](18-ScriptBrushes.ko.md)) |
| 함께 복제한 패치 | 줄이 어긋나 한 번 다시 병합한다. 결과는 원본과 같다 |
| 함께 복제한 brush | 지형과 brush의 자리가 상태에 들어간다. 옮겨 복제하면 스크립트를 다시 돌린다. World의 자리를 읽는 스크립트면 결과가 다를 수 있다. 렌더러가 없으면 옛 결과를 두고 쿠킹을 막는다(다른 낡은 단과 같다) |
| spline의 메시 | `TerrainEditorSplineMeshUpdate`가 새 지형을 보고 만든다. 저장 전에 끝낸다. undo하면 주인이 없어 사라지고, redo하면 다시 만든다 |

### 19.6 에디터

- Duplicate 명령(Ctrl+D, 메뉴, offset, 사본 고르기, 거부 알림)은 Strata가 만든다. 이 브랜치에는 아직 없다. 명령이 들어오면 지형도 그대로 된다.
- grid가 있는 지형의 땅을 누르면 region이 골라지므로 Ctrl+D가 거부된다. 거부 알림은 `OutlinerParent()`가 주는 주인의 이름을 적어, 지형을 고르라고 알려야 한다. Strata에 전한다.
- 지형 편집 모드에서 사본이 골라지면 대상도 사본으로 바뀐다. 다른 지형을 고를 때와 같다. New 도구가 켜져 있으면 만든 지형과 같이 다룬다.
- offset이 0이면 두 지형이 겹친다. `lodGroupKey`가 0이 아니면 같은 그룹에서 겹친 지형이 되어 이미 있는 겹침 Warning이 난다. 키는 바꾸지 않는다(UE와 같다).

### 19.7 오류

| 경우 | 오류 |
|---|---|
| region만 고름 | `Unsupported`(`ClassRefuses`) |
| region이 prefab 인스턴스이거나 저장하지 않는 것 | `Unsupported`와 Warning. 아무것도 만들지 않는다 |
| 편집 데이터의 layer가 주인의 목록에 없음 | 그 GUID도 새로 짓는다. 병합은 전처럼 그 데이터를 쓰지 않는다 |
| 할당 실패, component를 빌리지 못함 | 그 오류. 사본을 모두 지운다 |

### 19.8 시험과 단계

| 시험 | 보는 것 |
|---|---|
| `StructuralEdit_*` | 객체가 4096개를 넘는 Actor의 삭제, undo, redo |
| `ActorDuplicate_Parts*` | 일부를 더함, 일부의 일부, 목록에도 있는 일부와 그 `copies` 자리, 거부된 클래스가 일부로 들어감, 일부의 거부, 둘이 나눠 가진 일부, offset |
| `ActorDuplicate_Hook*` | hook의 때(등록 전, 이름과 자리 뒤), Actor와 component의 차례, `FreshGuid`(같은 옛 값, 뿌리 둘, null, 사본이 아닌 owner), `SourceOf`, hook의 실패, redo에서 부르지 않음 |
| `TerrainDuplicate_*` | region이 없는 지형과 있는 지형: 새 GUID, 색인 둘, region의 주인, 높이와 weight와 구멍과 edit layer와 spline이 같음, 한쪽을 고쳐도 다른 쪽이 그대로, 한쪽의 크기를 바꿔도 다른 쪽의 패치와 brush가 그대로, Polyte 묶음이 빔, 이웃 경계가 빔, region의 이름 |
| 패치와 brush | 함께 고른 것과 고르지 않은 것. 우선순위 방식이 섞인 패치 여럿의 병합 높이가 원본과 같음 |
| 패치 컴포넌트만 | 원 패치와 텍스처 패치의 컴포넌트만 복제: 지형과 layer가 그대로고 패치 키가 다름, 사본 혼자 같은 땅을 만듦, 텍스처 패치의 높이와 weight 데이터가 함께 옴, undo와 redo |
| 남은 병합 | 병합이 남아 있을 때 복제, 사본의 사본, 지형 둘을 함께 복제 |
| 옮기기 | 돌리고 키운 지형에서 region의 자리가 주인과 맞음(맞추기 로그와 재저장 목록이 없음) |
| 할당 실패 | 편집 기반의 할당이 어느 자리에서 실패해도 사본, 지형 색인, undo 기록이 남지 않고 원래 지형이 그대로임 |
| 모드의 대상 | 사본을 고름, New 도구가 켜져 있음 |
| 되돌리기 | undo, redo, undo. spline 메시 Actor가 사라지고 다시 생김 |
| 저장 | 저장하고 다시 연 뒤 같음 |
| 측정 | 4033²의 복제, undo의 시간과 메모리 |

| 단계 | 내용 |
|---|---|
| AD3a | 구조 기록의 한도(19.4절) |
| AD3b | `Actor`와 `ActorComponent`의 함수, `ActorDuplicateContext`, 노드마다의 편집 데이터 |
| AD3c | 지형, 패치, brush |

### 19.9 교차 검증에서 바뀐 것

| 초안 | 바뀐 것 |
|---|---|
| layer의 GUID를 그대로 둔다. layer는 늘 지형과 함께 찾는다 | 사실이 아니었다. 새로 짓는다(TND70) |
| Actor의 hook만 | 패치는 아무 Actor에나 붙는 component라 component에도 둔다 |
| GUID의 대응을 Level 인스턴스로 나눈다 | 고른 Actor마다 나눈다. region이 주인과 다른 레벨에 있을 수 있다 |
| 일부를 GUID로 찾는다 | `terrain`이 이 Actor를 가리키는 것만 |
| 목록에 있는 일부는 더하지 않는다 | 그 경우의 거부와 `copies`의 자리를 정했다 |
| brush와 패치는 키가 새 값이라 다시 병합하고 결과가 같다 | brush의 줄에는 키가 없다. 자리가 바뀌면 다시 돌고 결과가 다를 수 있다. 패치는 우선순위를 지켜야 같다(TND72) |
| 이웃 경계는 다루지 않았다 | 비우고 높이 병합을 예약한다 |
| region의 자리는 Actor 복제가 옮긴 값 그대로 | 새 주인의 자리에서 다시 계산한다(구현 리뷰) |
| 일부를 색인에서 찾는다 | World에서 찾는다. 등록하지 못한 region도 함께 복제한다(구현 리뷰) |
| region의 이름은 다루지 않았다 | 새 주인의 이름으로 다시 짓는다 |
| 편집 모드의 대상은 바뀌지 않는다. Ctrl+D는 저절로 켜진다 | 사본을 고르면 바뀐다. 명령은 Strata의 일이다 |
| 큰 지형은 다루지 않았다 | 구조 기록의 한도(19.4절)와 노드마다의 편집 데이터 |
| UE의 줄 번호와 뜻 다섯 곳 | 고쳤다(19.1절) |
