# 20. MX9i — 관련 에셋 줄

[MeshEditor](README.ko.md)의 20장이다. 스킨 메시 창과 애니메이션 창(블렌드·컴포지션·그래프)의 툴바 오른쪽 끝에, 같은 스켈레톤을 쓰는 다른 종류의 에셋으로 바로 가는 단추 줄을 둔다. UE Persona의 asset family shortcut bar에 해당한다(`ED/Persona/Private/SAssetFamilyShortcutBar.cpp`, `PersonaAssetFamily.cpp`, `PersonaAssetFamilyManager.cpp`). 우리 이름은 관련 에셋(`RelatedAssets`)이다.

## 20.1 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| MX9i1 | 관련 에셋 찾기(`RelatedAssetFinder`)와 최근에 연 에셋의 기억(`RelatedAssetHistory`) | 없음 |
| MX9i2 | 창 틀의 오른쪽 툴바 칸(MXR20), 단추 줄(`RelatedAssetBar`), 스킨 메시 창에 붙이기 | MX9i1 |
| MX9i3 | 애니메이션 블렌드·컴포지션·그래프 창에 붙이기(AnimationComposition 세션이 한다) | MX9i2 |
| MX9i4 | Toolbox 탭 | 스킨 메시를 고치는 모델링 도구. 아직 없어 기다린다 |

## 20.2 결정

- **MXD41 모듈.** 두 편집기 모듈이 함께 쓰므로 `SkeletonView`에 둔다. `SkeletonView`는 이미 메시 창과 애니메이션 창의 공용 부품 모듈이다(17.3절).
- **MXD42 색인만 읽는다.** 관련 에셋은 에셋 색인의 형식과 의존으로 찾는다. 패키지를 열지 않는다. 따라서 저장하지 않은 참조 변경은 저장한 뒤에 보인다. UE도 registry의 태그로 찾아 같다.
- **MXD43 종류를 한 표로.** UE는 확장 class로 종류를 더하지만, 우리는 쓰는 곳이 생길 때까지 고정된 표를 둔다. 순서는 UE와 같다.
- **MXD44 편집기가 없는 종류도 보인다.** 스켈레톤, 애니메이션 클립, 물리 에셋에는 아직 전용 창이 없다. 누르면 에셋 종류 등록부의 여는 함수가 일반 에셋 창을 연다. 전용 창이 생기면 그 창이 열린다. 이 줄은 고치지 않는다.

## 20.3 종류와 짝(MX9i1)

줄의 순서대로다.

| 칸 | 형식 | 이름 | 후보 |
|---|---|---|---|
| Skeleton | `Skeleton` | Skeleton | 기준 스켈레톤과, 서로 호환된다고 적은 스켈레톤 |
| SkeletalMesh | `SkeletalMesh` | Skeletal Mesh | 후보 스켈레톤을 쓰는 스킨 메시 |
| Animation | `AnimationAsset`과 파생 | Animation | 후보 스켈레톤을 쓰는 클립·블렌드·컴포지션 |
| AnimationGraph | `AnimationGraph` | Animation Graph | 후보 스켈레톤을 쓰는 그래프 |
| PhysicsAsset | `PhysicsAsset` | Physics | 기준 메시가 쓰는 물리 에셋. 기준 메시가 없으면 모든 물리 에셋(UE와 같다) |

1. **기준 스켈레톤.** 창의 에셋이 스켈레톤이면 그것이다. 아니면 창 에셋의 Hard 의존 가운데 형식이 `Skeleton`인 첫 항목이다. 없으면 창 에셋 자신의 칸만 보인다.
2. **호환 스켈레톤.** 기준 스켈레톤이 `compatibleSkeletons`에 적은 것(기준의 의존)과, 기준을 적은 스켈레톤(역참조)이다. 한 단계만 본다. 자기 자신은 처음에 한 번만 있다. UE `GetCompatibleSkeletonAssets`와 같다.
3. **후보 스켈레톤을 쓴다**는 것은 Hard 의존으로 참조한다는 뜻이다. 에디터 전용 미리보기 메시처럼 다른 종류의 의존은 보지 않는다.
4. **기준 메시.** 창의 에셋이 스킨 메시면 그것이다. 아니면 SkeletalMesh 칸에 지금 보이는 에셋이다. 물리 에셋 창은 이 단계에 없다.
5. **물리 에셋.** 색인으로는 메시 몸의 물리 에셋과 천의 충돌 물리 에셋을 나눌 수 없다. 둘 다 후보다. UE는 메시 몸의 것과, 그 메시를 미리보기로 적은 물리 에셋을 준다. 우리 `PhysicsAsset`에는 미리보기 메시 칸이 없다.
6. **후보의 순서**는 논리 경로의 키 순이다. 같은 에셋은 한 번만 있다. 다른 에셋의 미리보기 사본(`AssetIndexEntry::copyOf`), 같은 id의 파일이 여럿인 항목, 창 에셋의 마운트에서 참조할 수 없는 에셋도 뺀다.
7. **칸에 보일 하나.** 차례대로 처음 맞는 것이다.
   1. 창의 에셋이 이 칸의 종류면 창의 에셋이다. 색인에 없는(저장 전의) 에셋이어도 보인다.
   2. Skeleton 칸이면 기준 스켈레톤이다.
   3. 최근에 연 관련 에셋 가운데 지금 후보에 있는 가장 최근 것이다.
   4. 후보의 첫째다.

   후보가 없으면 칸이 없다.

```cpp
// SkeletonView/RelatedAssets.h
enum class RelatedAssetKind : uint8 { Skeleton, SkeletalMesh, Animation, AnimationGraph, PhysicsAsset };
inline constexpr usize RelatedAssetKindCount = 5;

// 한 칸이다. shown이 null이면 칸이 없다.
struct RelatedAssetSlot {
    RelatedAssetKind kind;
    AssetId shown;
    usize count;   // 후보의 수
};

class RelatedAssetFinder {
public:
    RelatedAssetFinder(Allocator& allocator, EditorAssetSession& assets, const RelatedAssetHistory& history);
    Result<void> SetAsset(AssetId asset, TypeId type);
    // 색인이나 기록이 바뀌었으면 다시 찾는다. 칸이 달라졌으면 참이다.
    Result<bool> Refresh();
    Span<const RelatedAssetSlot> Slots() const;
    bool IsRelated(RelatedAssetKind kind, AssetId asset) const;
};
```

**최근에 연 에셋.** `RelatedAssetHistory`는 모듈 객체가 하나 갖는 목록이다. 이 줄이 있는 창이 열릴 때 창의 에셋을 맨 앞에 적는다. 이미 있으면 앞으로 옮긴다. 가장 많아야 64개이고 넘치면 오래된 것을 뺀다. 저장하지 않는다. UE는 가족마다 따로 기억하지만, 후보로 거르므로 결과가 같다. 적을 때마다 번호가 오르고, 열려 있는 다른 창의 줄은 그 번호로 다시 고른다.

**다시 찾기.** 색인의 `Revision()`과 기록의 번호가 그대로면 아무 일도 하지 않는다. 바뀐 것은 셸의 `ShellAssetEvents`와 줄의 프레임 갱신에서 안다. 찾기가 실패하면 앞 결과를 두고 Warning을 한 번 남긴다. 다음 변경에서 다시 찾는다.

## 20.4 단추 줄(MX9i2)

1. **자리.** 창 툴바의 오른쪽 끝이다. 창이 좁으면 툴바의 왼쪽 묶음이 먼저 넘침 메뉴로 들어간다. 줄 자체는 줄어들지 않는다.
2. **칸.** 형식 아이콘 하나와 선택 메뉴 단추다. 아이콘과 색은 `AssetKindRegistry`의 것이다. Animation 칸은 보이는 에셋의 종류와 관계없이 `AnimationClip`의 것을 쓴다(UE도 종류마다 하나다). 등록된 종류가 없으면 칸도 없다.
   - 창이 고치는 에셋의 칸은 눌린 모양이고 아이콘은 앞색이다. 나머지는 종류의 색이다.
   - 패키지가 dirty면 아이콘의 오른쪽 아래에 저장 안 됨 표시를 겹친다. 열려 있지 않은 패키지는 dirty가 아니다. 매 프레임 묻고, 바뀐 때만 다시 그린다.
   - 툴팁은 두 줄이다: 에셋 이름, 논리 경로.
   - 후보가 둘 이상이면 오른쪽에 화살표 단추가 붙는다. 하나면 없다.
3. **누르기.** `AssetKindRegistry::Open`으로 연다. 이미 열린 창이면 그 창이 앞으로 온다. 창의 에셋 자신을 누르면 아무 일도 없다. 열지 못하면 여는 쪽이 알린다.
4. **메뉴.** 두 묶음이다.
   - "Asset Actions": "Show In Asset Browser"("Show this asset in the asset browser."). 칸에 보이는 에셋을 `ShellAssetBrowsing::ShowAsset`으로 보인다. 에셋 브라우저가 없으면 꺼진다.
   - "Select Asset": 그 칸의 후보만 보이는 에셋 선택기(목록, 300×600)다. 고르거나 지금 고른 것을 다시 누르면 메뉴를 닫고 그 에셋을 연다. 화면이 낮으면 높이가 줄고 안에서 스크롤한다. 선택기를 만들 수 없는 창(시험)에는 이 묶음이 없다.

   화살표 단추의 툴팁은 "Find other assets of this type and perform asset operations."이다. UE 글의 Shift-Click(새 창에서 열기)은 우리 창이 늘 따로 열리므로 뺀다. 화살표가 없는 칸은 오른쪽 클릭으로도 메뉴가 없다(UE와 같다).
5. **수명.** 줄은 내용의 release에서 색인 구독을 풀고 비워진다. 그 뒤 누름과 갱신은 아무 일도 하지 않는다. 열린 메뉴는 창이 닫힐 때 함께 닫힌다.
6. **접근 이름.** 칸은 "Skeleton: SK_Hero"처럼 종류와 에셋 이름이다.

## 20.5 요청

- **MXR20 오른쪽 툴바 칸**(Strata — `ShellAssetEditors`): `AssetEditorContent::toolBarEnd`(`SharedPtr<ui::Element>`, 없으면 비움). UE `FAssetEditorToolkit::AddToolbarWidget`에 해당한다. 이 세션이 구현하고 Strata가 확인한다.
  1. 순서는 툴바, `toolBarEnd`, Read Only 표시다(UE `AssetEditorToolkit.cpp` GenerateToolbar). `toolBarEnd` 왼쪽에 4의 여백이 있고 세로로는 가운데다.
  2. `toolBarEnd`가 있거나 읽기 전용일 때만 가로 줄을 만든다. 둘 다 없는 창의 배치는 전과 같다. 툴바를 다시 짓는 일은 툴바 자리 안에서만 일어난다.
  3. 내용의 release를 부른 뒤에 줄에서 뺀다. 창을 여는 도중에 실패한 길도 같다. 요소는 `element`처럼 내용과 함께 놓는다(그때까지 모듈의 코드 lease를 쥔다).

## 20.6 시험

- 찾기: 종류마다 후보와 순서, 호환 스켈레톤(적은 쪽과 적힌 쪽, 두 단계는 빠짐), 스켈레톤이 없는 메시, 색인에 없는 창 에셋, 미리보기 메시로만 참조하는 에셋은 빠짐, 메시가 없을 때의 물리 에셋, 사본과 겹친 id, 참조할 수 없는 마운트.
- 고르기: 창의 에셋, 기준 스켈레톤, 최근 것, 최근 것이 후보에서 빠진 뒤, 지워진 에셋, 기록 64개 넘침.
- 다시 찾기: 바뀐 것이 없으면 찾지 않음, 색인만 바뀜, 기록만 바뀜, 찾기 실패 뒤 앞 결과와 다음 성공.
- 줄: 눌린 칸, dirty의 켜짐과 꺼짐, 화살표의 있고 없음, 누르기가 연 에셋, 창의 에셋을 누름, 메뉴의 두 묶음, 고르기와 같은 것을 다시 고르기, release 뒤.
- 창 틀: `toolBarEnd`의 자리와 폭, 읽기 전용 표시와의 순서, 툴바를 다시 지은 뒤, release 뒤, 여는 도중 실패, 좁은 창에서 툴바가 넘침 메뉴로 들어감.
- self-test 캡처: `SkeletalMeshRelatedAssets.ppm`.
