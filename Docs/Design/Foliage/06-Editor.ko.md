# 6. 편집기

[목차](README.ko.md)

화면 배치와 조작은 UE를 따른다. 편집기 코드는 모두 플러그인의 Editor 모듈에 있고, 플러그인을 끄면 모드와 메뉴도 사라진다. 문구는 처음부터 플러그인의 문구 테이블(`<플러그인>/Content/Localization`)에 넣는다.

## 6.1 식생 모드

세부는 [11장](11-Fl3Details.ko.md)이다. 레벨 편집기의 모드 하나다([Rocks Strata 51장](../RocksStrata/51-EditorModes.ko.md)). 지형 모드와 같은 틀을 쓴다. `FoliageEditor`가 시작할 때 `LevelEditorModuleApi::Modes`에 등록한다.

| 자리 | 내용 |
|---|---|
| 도구 줄 | Select, All, Deselect, Invalid, Lasso, Paint, Reapply, Single, Fill, Erase, Remove |
| 붓 설정 | 크기(250), 칠하기 밀도(0.5), 지우기 밀도(0), 하나씩 놓기와 고르는 방식(모두, 차례로) |
| 필터 | Terrain, Static Meshes, Foliage, Translucent(기본은 앞의 둘) |
| 팔레트 | 식생 타입의 그림이나 목록, 켜고 끄기, 놓인 수, 찾기, 메시를 끌어다 놓아 타입 만들기 |
| 아래쪽 | 고른 타입의 설정 |

- 단축키는 UE와 같다: `[` `]` 붓 크기, Ctrl+`[` `]` 칠하기 밀도, Ctrl+Shift+`[` `]` 지우기 밀도, Ctrl+휠 붓 크기, Shift를 누른 채 칠하면 지우기, I를 누른 동안 하나씩 놓기, F 고른 것에 맞추기. 펜 압력을 읽는다. "Ctrl을 눌러야 칠하기" 설정도 넣는다.
- 팔레트에서 타입을 다른 타입으로 바꾸면(Replace) 놓인 인스턴스가 모두 바뀐다. 고른 인스턴스의 타입을 팔레트에서 고르는 명령을 둔다. 액터 식생을 보통 액터로 빼고 다시 넣는 Exclude Actors, Include Actors도 넣는다.
- 한 획이 되돌리기 하나다. 획이 수만 개를 놓아도 바뀐 인스턴스만 기록한다(2.2절의 전용 단계).
- 고른 인스턴스는 이동, 회전, 크기 gizmo로 옮기고, Alt를 누르고 끌어 복사하고, End로 바닥에 붙인다.
- 충돌이 없는 메시에는 칠할 수 없다(2.3절). 그 메시 위에서 까닭을 알림으로 보인다.
- `FoliageVolume`의 세부 정보에 "Resimulate" 단추를 둔다. 모의는 worker에서 돌고 취소할 수 있다.

## 6.2 식물 그래프 편집기

`PlantGraphEditor`가 `ShellExtensions::RegisterAssetEditor`로 `PlantGraph` 에셋의 편집기를 등록한다.

| 창 | 내용 |
|---|---|
| 그래프 | 노드. 화면은 GraphView |
| 미리보기 | 고른 노드의 결과를 3D로 본다. 회전, 확대, 크기를 견줄 사람 모형 |
| 세부 정보 | 고른 노드의 설정. 곡선 설정은 커브 편집 칸 |
| 자료 표 | 뼈대의 표를 숫자로 본다(UE의 Collection Spreadsheet) |
| 미리보기 설정 | 빛, 바닥, 배경, 바람 |

- 미리보기에서 볼 것: 점, 줄기 메시, 잎, 본, 잎 목록, 붙은 자리, 씨앗, 텍스처, 단면, 상자.
- 노드마다 디버그 표시를 켠다: 점의 값을 글자, 방향, 구, 색으로 본다.
- 손으로 고치는 도구 셋: 뼈대 점 고치기(Manual Edit), 장애물 옮기기(Grower의 충돌체), 그림에서 뽑을 자리 정하기(Extract from Image).
- 설정을 끌면 바뀐 노드부터 다시 계산한다. 앞의 계산은 취소한다. 미리보기는 끝난 결과만 바꾸므로 끄는 동안 화면이 비지 않는다.
- 아래 줄에 점, 가지, 본, 잎, 삼각형의 수와 걸린 시간을 보인다.
- 내보내기 단추는 그래프의 모든 Export 노드를 고르는 창을 연다. 막는 문제와 Warning을 내보내기 전에 보인다.

## 6.3 새로 만들기와 예제

Asset Browser의 새로 만들기에 Plant Graph와 Plant Graph Instance를 넣는다. 새 그래프는 빈 화면이 아니라 씨앗에서 내보내기까지 이어진 작은 나무로 시작한다.

`PlantGraph` 플러그인에 프리셋을 넣고, 새로 만들 때 고르는 창과 노드 없이 값만 바꾸는 간단한 화면을 둔다([10장](10-Presets.ko.md)).
