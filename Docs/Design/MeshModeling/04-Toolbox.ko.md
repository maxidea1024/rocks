# 4. Toolbox (MM4)

## 4.1 메시 편집기의 확장 자리

메시 편집기는 지금 다른 모듈에 여는 자리가 없다. 에셋 창 공통의 탭 확장도 없으므로(Strata 확인) `EditorMesh`가 연다.

```cpp
// 스킨 메시 창 하나에 붙는 확장이다. 창이 열릴 때 만들고, 창이 문서를 놓을 때(Release) 부순다.
class MeshEditorExtension {
public:
    virtual ~MeshEditorExtension() = default;
    virtual Result<void> RegisterTabs(ui::DockManager& docks) noexcept;
    // 미리보기 viewport의 입력을 먼저 받는 도구다(없으면 null).
    virtual EditorPreviewViewportTool* ViewportTool() noexcept;
    virtual void Tick(double seconds) noexcept;
    virtual bool NeedsTick() const noexcept;
    // 창의 명령이 메시의 원본이나 본을 고치기 전이다. Transaction을 열기 전에 부른다. 오류면 명령을
    // 그만둔다.
    virtual Result<void> BeforeMeshEdit() noexcept;
    // 창의 저장 앞과 뒤다. 앞이 오류면 저장하지 않는다. 뒤는 저장하지 않았어도 부른다.
    virtual Result<void> BeforeSave() noexcept;
    virtual void AfterSave() noexcept;
    // 적용하지 않은 값이 있는지다. 아무것도 바꾸지 않는다.
    virtual bool HasUnapplied() const noexcept;
    // 닫을 때의 답이다. Apply는 바로 적용하고 오류면 닫지 않는다. 버리기는 부르지 않는다: 창이 정말
    // 닫히면 확장이 부서지면서 버려진다.
    virtual Result<void> ApplyBeforeClose() noexcept;
};
```

저장이 끝났다는 알림은 셸에 없다. `AssetEditorContent`에 `Delegate<void(bool saved)> saveEnded`를 더한다(Strata와 정함). `confirmSave`가 참으로 답한 저장 하나마다 정확히 한 번 부르고, 실패하거나 사용자가 그만두면 거짓이다. 끊긴 참조를 묻느라 저장이 미뤄진 동안에는 부르지 않는다. release 뒤에도 부르지 않는다. 창은 이것으로 `AfterSave`를 부른다.

닫기 물음은 셸의 계약(`hasUnapplied`, `confirmClose`)을 따른다. 창은 LOD 설정의 물음을 먼저 하고, 사용자가 닫기를 그만두지 않았으면 확장의 물음을 한다. 사용자가 "버리기"를 골라도 바로 버리지 않는다. 에디터 끝내기는 뒤의 창에서 취소될 수 있다.

`MeshEditorModuleApi`가 공장과 `ModuleLease`를 받고 토큰을 준다. 창은 창 요소가 모두 부서질 때까지 lease를 쥔다. 탭의 요소가 창의 내용보다 늦게 부서질 수 있어서다. 창은 확장에 `MeshEditorHost`(에셋 문서, 미리보기, LOD, 본 선택, 기록부)를 준다. 창의 안쪽 타입은 보이지 않는다. 확장을 뗄 때 열린 창이 있으면 그 창에서 도구를 취소하고, 탭을 닫고, 확장을 부순 다음 lease를 놓는다. 두 번째 편집기가 필요해지면 셸 공통으로 올린다.

툴바 단추는 이미 있는 자리(`AssetEditor.SkeletalMeshEditor.ToolBar`)에 더한다.

## 4.2 화면

UE 5.8을 따른다.

- 툴바의 "Editing Tools" 단추가 켜고 끈다. 켠 상태는 사용자 설정에 남고 기본은 켜짐이다(`SKM/SkeletalMeshModelingToolsModule.cpp` 162–207행). 편집할 수 없는 메시면 꺼진다.
- "Toolbox" 탭: 왼쪽에 묶음의 세로 줄(Skin, Deform, Model, Mesh, Bake, Misc), 그 오른쪽에 고른 묶음의 도구 단추, 아래에 켜진 도구의 설정이다. 처음 묶음은 Skin이다. 도구가 아직 없는 묶음은 보이지 않는다.
- 도구가 켜지면 viewport 아래 가운데에 이름, Accept, Cancel이 뜬다. Accept 단추는 나뉜 단추이고 메뉴에서 "에셋에 적용하고 끝내기"와 "도구만 끝내기"를 고른다. 완료하는 도구는 Complete 하나다.
- 적용하지 않은 변경이 있으면 패널 위에 수와 Apply, Discard 단추가 보인다.
- 도구가 켜진 동안 본 트리의 편집(소켓 추가 등)은 꺼진다. 고르기는 된다.

아이콘은 SVG이고, 여백과 색은 테마의 값이다. 글은 모두 `Loc`이다.

## 4.3 첫 도구 둘

- **Smooth**: 반복해서 이웃의 가운데로 옮긴다. 설정은 방식(반복, 암시적, 확산), 세기, 횟수, 법선 다시 세기다. 열린 경계와 이음매의 처리, 기본값은 UE `USmoothMeshTool`의 소스를 읽고 구현 전에 이 절에 적는다.
- **Offset**: 법선 쪽으로 거리만큼 민다. 방식은 정점을 옮기기와 두께를 준 껍질 만들기다. 마찬가지로 `UOffsetMeshTool`의 설정을 먼저 적는다.

둘 다 정점을 옮길 뿐이라 가중치와 morph는 그대로다. 껍질은 정점을 늘리고, 새 정점은 짝의 가중치를 갖는다.

## 4.4 시험과 확인

- 확장: 등록 전에 연 창, 뗀 뒤의 창, 만들기 실패, 저장을 막음. 닫기 물음 둘이 겹칠 때의 모든 답, 버리기를 고른 뒤 끝내기가 취소됨. 저장 뒤 같은 도구가 다시 켜짐(성공, 실패, 끊긴 참조를 물은 뒤 그만둠). 모두 저장은 도구와 남은 변경을 그대로 둠.
- 패널: 묶음 고르기, 빈 묶음 숨김, 단추의 켜짐, 도구를 바꿀 때 설정이 바뀜, 나뉜 단추의 두 답.
- 도구: 평평한 면과 공에서 정점의 자리, 경계, 여러 이음매. 수락 뒤 쿠킹까지.
- 화면: `RocksStrata` self-test가 도구를 켜고, 고치고, 수락하고, 되돌린 네 장면을 찍는다. push 전에 직접 본다.
