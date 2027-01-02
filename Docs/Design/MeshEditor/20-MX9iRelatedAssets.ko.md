# 20. MX9i — 관련 에셋 줄

[MeshEditor](README.ko.md)의 20장이다. 스킨 메시 창과 애니메이션 창(블렌드·컴포지션·그래프)의 툴바 오른쪽 끝에, 같은 스켈레톤을 쓰는 다른 종류의 에셋으로 바로 가는 단추 줄을 둔다. UE Persona의 asset family shortcut bar에 해당한다(`ED/Persona/Private/SAssetFamilyShortcutBar.cpp`, `PersonaAssetFamily.cpp`, `PersonaAssetFamilyManager.cpp`). 우리 이름은 관련 에셋(`RelatedAssets`)이다.

## 20.1 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| MX9i1 | 관련 에셋 찾기(`RelatedAssetFinder`), 연 에셋의 기록(`RelatedAssetHistory`), 두 편집기 모듈이 기록을 함께 얻는 `SkeletonViewModuleApi`, 셸의 `PhysicsAsset` 종류 | 없음 |
| MX9i2 | 창 틀의 오른쪽 툴바 칸(MXR20), 단추 줄(`RelatedAssetBar`), 스킨 메시 창에 붙이기 | MX9i1 |
| MX9i3 | 애니메이션 블렌드·컴포지션·그래프 창에 붙이기(AnimationComposition 세션이 구현했다. 규칙은 AnimationBlend 10.11.7절) | MX9i2 |
| MX9i4 | Toolbox 탭 | 스킨 메시를 고치는 모델링 도구. [메시 모델링 도구](../MeshModeling/README.ko.md) 설계로 옮겼다 |

## 20.2 결정

- **MXD41 모듈.** 두 편집기 모듈이 함께 쓰므로 `SkeletonView`에 둔다. `SkeletonView`는 이미 메시 창과 애니메이션 창의 공용 부품 모듈이다(17.3절). 기록은 모듈 객체가 하나 갖는다. 다른 모듈은 `SkeletonViewModuleApi`를 로더의 `Find`로 얻는다. `EditorViewportModuleApi`와 같은 방식이다.
- **MXD42 자기 값은 창이, 나머지는 색인이.** 창 에셋의 스켈레톤, 미리보기 메시, 물리 에셋은 창이 지금 값으로 넘긴다. 저장하지 않은 변경도 바로 보인다. 다른 에셋이 무엇을 쓰는지는 에셋 색인으로 본다. 패키지를 열지 않는다. 따라서 다른 창에서 고치고 저장하지 않은 참조는 저장한 뒤에 보인다. UE는 메모리에 있는 에셋이면 저장 전의 값도 본다. 열린 패키지를 모두 읽는 비용과 창마다 다시 찾는 비용을 피하려고 다르게 정했다.
- **MXD43 종류를 한 표로.** UE는 확장 class로 종류를 더하지만, 우리는 쓰는 곳이 생길 때까지 고정된 표를 둔다. 순서는 UE와 같다.
- **MXD44 편집기가 없는 종류도 보인다.** 스켈레톤, 애니메이션 클립, 물리 에셋에는 아직 전용 창이 없다. `AssetKindRegistry`에 등록된 종류는 여는 함수가 없어도 일반 에셋 창이 열린다. 등록되지 않은 종류는 열 수 없으므로 `CanOpen`이 거짓인 칸은 보이지 않는다. 전용 창이 생기면 그 창이 열리고 이 줄은 고치지 않는다. 물리 에셋은 지금 등록돼 있지 않아 셸의 종류 표에 줄을 더한다(20.3절 끝).

## 20.3 종류와 짝(MX9i1)

줄의 순서대로다.

| 칸 | 형식 | 이름 | 후보 |
|---|---|---|---|
| Skeleton | `Skeleton` | Skeleton | 기준 스켈레톤과, 서로 호환된다고 적은 스켈레톤 |
| SkeletalMesh | `SkeletalMesh` | Skeletal Mesh | 후보 스켈레톤을 쓰는 스킨 메시 |
| Animation | `AnimationAsset`과 파생 | Animation | 후보 스켈레톤을 쓰는 클립·블렌드·컴포지션 |
| AnimationGraph | `AnimationGraph` | Animation Graph | 후보 스켈레톤을 쓰는 그래프 |
| PhysicsAsset | `PhysicsAsset` | Physics | 기준 메시가 쓰는 물리 에셋. 기준 메시가 없으면 모든 물리 에셋(UE와 같다) |

1. **기준 스켈레톤.** 창이 넘긴 스켈레톤이다. 창의 에셋이 스켈레톤이면 그것이다.
   - 비어 있으면 창 에셋 자신의 칸만 보인다. 창의 에셋이 스킨 메시면 Physics 칸도 보인다(5번).
   - 색인에 없거나 형식이 `Skeleton`이 아니면 Skeleton 칸에 넣지 않는다. 그 id를 쓰는 에셋은 그대로 후보다.
2. **호환 스켈레톤.** 기준 스켈레톤이 `compatibleSkeletons`에 적은 것과, 기준을 적은 스켈레톤이다. 둘 다 색인의 Soft 의존으로 본다. 한 단계만 본다. UE `GetCompatibleSkeletonAssets`와 같다.
3. **후보 스켈레톤을 쓴다**는 것은 Hard 의존으로 참조한다는 뜻이다. 에디터 전용 미리보기 메시처럼 다른 종류의 의존은 보지 않는다.
4. **기준 메시.** 창의 에셋이 스킨 메시면 그것이다. 아니면 SkeletalMesh 칸에 지금 보이는 에셋이다.
5. **물리 에셋.**
   - 창의 에셋이 스킨 메시면 창이 넘긴 물리 에셋 하나다. 비어 있거나 색인에 없으면 칸이 없다.
   - 다른 창이면 기준 메시의 Hard 의존 가운데 형식이 `PhysicsAsset`인 것이다. 색인으로는 메시 몸의 것과 천의 충돌에 쓰는 것을 나눌 수 없어 둘 다 후보다.
   - 기준 스켈레톤은 있는데 기준 메시가 없으면 모든 물리 에셋이다(UE와 같다).
   - UE는 그 메시를 미리보기로 적은 물리 에셋도 준다. 우리 `PhysicsAsset`에는 미리보기 메시 칸이 없다.
6. **후보에서 빼는 것**은 다른 에셋의 미리보기 사본(`AssetIndexEntry::copyOf`)과 같은 id의 파일이 여럿인 항목이다. 창의 에셋은 저장된 참조와 관계없이 늘 자기 칸의 후보다. 마운트는 가리지 않는다. 이 줄은 참조를 만들지 않고 옮겨 가기만 한다.
7. **칸에 보일 하나.** 차례대로 처음 맞는 것이다.
   1. 창의 에셋이 이 칸의 종류면 창의 에셋이다. 색인에 없는(저장 전의) 에셋이어도 보인다.
   2. Skeleton 칸이면 기준 스켈레톤이다.
   3. SkeletalMesh 칸이면 창이 넘긴 미리보기 메시다. 후보일 때만이다.
   4. 기록에서 가장 최근의 후보다.
   5. 논리 경로의 키 순으로 첫 후보다.

   후보가 없으면 칸이 없다.

```cpp
enum class RelatedAssetKind : uint8 { Skeleton, SkeletalMesh, Animation, AnimationGraph, PhysicsAsset };

// 창이 넘기는 지금 값이다. 저장하지 않은 변경도 담는다. 없는 것은 null이다.
struct RelatedAssetSubject {
    AssetId asset;
    TypeId type;
    AssetId skeleton;
    AssetId previewMesh;    // 스킨 메시 창은 비운다.
    AssetId physicsAsset;   // 스킨 메시 창만 채운다.
};

// 한 칸이다. shown이 null이면 칸이 없다.
struct RelatedAssetSlot {
    RelatedAssetKind kind;
    AssetId shown;
    usize count;   // 후보의 수
};

class RelatedAssetFinder {
public:
    RelatedAssetFinder(Allocator& allocator, const RelatedAssetHistory& history);
    // 재료가 바뀌었으면 다시 찾는다. 칸이나 후보가 달라졌으면 참이다.
    Result<bool> Refresh(const AssetIndex& index, TypeRegistry& types, const RelatedAssetSubject& subject);
    Span<const RelatedAssetSlot> Slots() const;
    bool IsRelated(RelatedAssetKind kind, AssetId asset) const;
};
```

**기록.** `RelatedAssetHistory`는 이 줄이 있는 창에서 연 에셋의 목록이다.

- 적는 때는 둘이다. 줄이 있는 창이 열릴 때 창의 에셋을 적고, 줄에서 다른 에셋을 여는 데 성공했을 때 그 에셋을 적는다. 뒤의 것이 있어야 이 줄이 없는 일반 에셋 창(클립, 스켈레톤, 물리 에셋)도 기억된다.
- 맨 앞이 가장 최근이다. 이미 있으면 앞으로 옮긴다. 가장 많아야 256개이고 넘치면 오래된 것을 뺀다. 저장하지 않는다.
- 맨 앞이 바뀔 때마다 번호가 오른다. 열려 있는 다른 창의 줄은 그 번호로 다시 고른다.
- UE와 다른 점: UE는 가족(스켈레톤이나 메시)마다 종류별로 마지막에 연 에셋을 하나씩 기억한다. 우리는 목록 하나를 후보로 거른다. 256개가 넘으면 오래된 가족의 기억이 먼저 사라진다. Content Browser에서 일반 에셋 창으로 바로 연 클립은 적지 않는다.

**다시 찾기.** 색인의 `Revision()`, 기록의 번호, 창이 넘긴 값이 그대로면 아무 일도 하지 않는다. 줄이 프레임마다 묻는다. 찾기가 실패하면 앞 결과를 두고 Warning을 남긴다. 재료가 다시 바뀔 때까지 되풀이하지 않는다.

**`PhysicsAsset` 종류.** `ShellAssetKindTable`에 한 줄을 더한다: 이름 "Physics Asset", 아이콘 `AssetBrowser/PhysicsAsset`, 범주 Physics, 색은 `AccentOrange`(UE 색 255·192·128). 새로 만들기는 없다. 전용 편집기가 생기면 그 모듈로 옮긴다.

## 20.4 단추 줄(MX9i2)

1. **자리.** 창 툴바의 오른쪽 끝이다. 창이 좁으면 툴바의 왼쪽 묶음이 먼저 넘침 메뉴로 들어간다. 줄 자체는 줄어들지 않는다.
2. **칸.** 형식 아이콘 하나와 선택 메뉴 단추다. 아이콘과 색은 `AssetKindRegistry`의 것이다. Animation 칸은 보이는 에셋의 종류와 관계없이 `AnimationClip`의 것을 쓴다(UE도 종류마다 하나다).
   - 창이 고치는 에셋의 칸은 눌린 모양이고 아이콘은 앞색이다. 나머지는 종류의 색이다.
   - `AssetKindRegistry::CanOpen`이 거짓이면 칸이 없다. 창의 에셋 칸은 이와 관계없이 보인다.
   - 패키지가 dirty면 아이콘의 오른쪽 아래에 저장 안 됨 표시를 겹친다. 열려 있지 않은 패키지는 dirty가 아니다. 매 프레임 묻고, 바뀐 때만 다시 그린다.
   - 툴팁은 두 줄이다: 에셋 이름, 논리 경로.
   - 후보가 둘 이상이면 오른쪽에 화살표 단추가 붙는다. 하나면 없다.
3. **누르기.** `AssetKindRegistry::Open`으로 연다. 이미 열린 창이면 그 창이 앞으로 온다. 성공하면 기록에 적는다. 창의 에셋 자신을 누르면 아무 일도 없다. 여는 함수의 실패는 여는 쪽이 알린다. 누르는 사이 종류 등록이 사라진 경우(`NotFound`)는 알리는 쪽이 없으므로 줄이 Warning을 남긴다.
4. **메뉴.** 두 묶음이다.
   - "Asset Actions": "Show In Asset Browser"("Show this asset in the asset browser."). 칸에 보이는 에셋을 `ShellAssetBrowsing::ShowAsset`으로 보인다. 에셋 브라우저가 없으면 꺼진다.
   - "Select Asset": 그 칸의 후보만 보이는 에셋 선택기(목록, 300×600)다. 화면이 낮으면 높이가 줄고 안에서 스크롤한다. 선택기를 만들 수 없는 창(시험)에는 이 묶음이 없다.
     - 다른 에셋을 고르면(`onSelected`) 메뉴를 닫고 그 에셋을 연다. 검색 글을 고치면 선택기가 빈 고르기를 보내기도 한다. 빈 고르기는 무시한다.
     - 지금 보이는 에셋을 다시 한 번 누르면 선택기가 알리지 않는다. 두 번 누르거나 Enter를 누르면(`onConfirmed`) 메뉴를 닫고 연다. 창의 에셋 자신이면 메뉴만 닫는다. UE는 한 번 눌러도 닫는다.

   화살표 단추의 툴팁은 "Find other assets of this type and perform asset operations."이다. UE 글의 Shift-Click(새 창에서 열기)은 우리 창이 늘 따로 열리므로 뺀다. 화살표가 없는 칸은 오른쪽 클릭으로도 메뉴가 없다(UE와 같다).
5. **수명.** 줄은 내용의 release에서 비워진다. 그 뒤 누름과 갱신은 아무 일도 하지 않는다. 열린 메뉴는 창이 닫힐 때 함께 닫힌다.
6. **접근 이름.** 칸은 "Skeleton: SK_Hero"처럼 종류와 에셋 이름이다.
7. **칸 요소는 종류마다 하나를 두고 고쳐 쓴다.** 한 칸의 이름이나 후보가 바뀌어도 다른 칸의 열린 메뉴가 닫히지 않는다.
8. **모양.** UiCore의 스타일 셋(`SegmentedCombo.ButtonOnly`, `.Left`, `.Right`)을 쓴다. UE의 `SegmentedCombobox` 셋에 해당한다. 화살표 단추의 위아래 여백은 0으로 두어 높이를 여는 단추와 맞춘다. 저장 안 됨 표시는 `Common/UnsavedBadge` 아이콘이다.
9. **스킨 메시 창.** 줄은 `MeshEditorWindow`가 만들고 쥔다. 창의 Release가 문서를 놓기 전에 줄을 먼저 비운다. 스켈레톤과 물리 에셋은 창이 연 메시 객체에서 프레임마다 읽는다. 기록(`SkeletonView` 모듈), 종류 등록부, 에셋 세션 가운데 하나라도 없으면 줄 없이 창이 열린다. 모듈이 없으면 시작할 때 Warning을 한 번 남긴다. 정적 메시 창에는 줄이 없다.

## 20.5 요청

- **MXR20 오른쪽 툴바 칸**(Strata — `ShellAssetEditors`): `AssetEditorContent::toolBarEnd`(`SharedPtr<ui::Element>`, 없으면 비움). UE `FAssetEditorToolkit::AddToolbarWidget`에 해당한다. 이 세션이 구현하고 Strata가 확인한다.
  1. 순서는 툴바, `toolBarEnd`, Read Only 표시다(UE `AssetEditorToolkit.cpp` GenerateToolbar). `toolBarEnd` 왼쪽에 4의 여백이 있고 세로로는 가운데다. 이 칸은 줄 높이를 채우고 툴바와 같은 바탕을 그린다(UE "AssetEditorToolbar.Background"). 그래서 툴바가 창의 오른쪽 끝까지 한 띠로 보인다.
  2. `toolBarEnd`가 있거나 읽기 전용일 때만 가로 줄을 만든다. 둘 다 없는 창의 배치는 전과 같다. 툴바를 다시 짓는 일은 툴바 자리 안에서만 일어난다.
  3. 내용의 release를 부른 뒤에 칸에서 뺀다. 바탕은 창이 닫힐 때까지 남는다. 창을 여는 도중에 실패한 길도 같다. 요소는 `element`처럼 내용과 함께 놓는다(그때까지 모듈의 코드 lease를 쥔다).

## 20.6 시험

- 찾기: 종류마다 후보, 호환 스켈레톤(적은 쪽과 적힌 쪽, 두 단계는 빠짐), 저장하지 않은 창의 스켈레톤과 물리 에셋, 스켈레톤이 없는 메시(자기 칸과 Physics), 스켈레톤이 없는 블렌드, 색인에 없는 창 에셋, 미리보기 메시로만 참조하는 에셋은 빠짐, 메시가 없을 때의 물리 에셋, 사본과 겹친 id.
- 고르기: 창의 에셋, 기준 스켈레톤, 미리보기 메시(후보일 때와 아닐 때), 최근 것, 최근 것이 후보에서 빠진 뒤, 지워진 에셋.
- 기록: 앞으로 옮김, 맨 앞을 다시 적으면 번호가 그대로, 256개 넘침, null.
- 다시 찾기: 바뀐 것이 없으면 찾지 않음, 색인만 바뀜, 기록만 바뀜, 창의 값만 바뀜, 찾기 실패 뒤 앞 결과와 다음 성공.
- 종류: 셸의 `PhysicsAsset` 줄(열 수 있고 만들 수 없음), 모듈 api로 두 번 얻은 기록이 같은 객체.
- 줄: 눌린 칸, dirty의 켜짐과 꺼짐, 화살표의 있고 없음, 누르기가 연 에셋, 창의 에셋을 누름, 메뉴의 두 묶음, 고르기, 빈 고르기, 두 번 눌러 확정, 연 뒤의 기록, 열 수 없는 종류의 칸이 없음, release 뒤.
- 창 틀: `toolBarEnd`의 자리와 폭, 칸의 바탕과 높이, 읽기 전용 표시와의 순서, 툴바를 다시 지은 뒤, release 뒤, 여는 도중 실패, 좁은 창에서 툴바가 넘침 메뉴로 들어감.
- 스킨 메시 창: 저장하지 않은 스켈레톤과 물리 에셋을 바로 따름, 스켈레톤을 비움, 기록이나 종류 등록부가 없는 창, 정적 메시 창, 등록이 만든 내용의 `toolBarEnd`, 창을 놓은 뒤.
- self-test 캡처: `SkeletalMeshRelatedAssets.ppm`(스켈레톤을 고쳐 저장 안 됨 표시가 있는 줄), `SkeletalMeshRelatedAssetsMenu.ppm`(펼친 메뉴). 셸 self-test가 스킨 메시의 사본을 옆에 만들어 후보를 둘로 한다.
