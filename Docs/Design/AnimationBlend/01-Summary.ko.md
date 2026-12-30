# 1. 요약과 범위

## 1.1 쓰는 모습

```cpp
// 서서 걷고 달리는 블렌드를 재생하고, 이동 속도를 입력으로 준다.
(void)mesh.PlayAnimation(locomotionBlend, true);
(void)mesh.SetAnimationBlendInput({speed, direction});

// 그 위에 공격 컴포지션을 상체 슬롯으로 덮는다. 블렌드는 밑에서 계속 진행한다.
auto attack = mesh.PlayAnimationComposition(attackAsset);
```

- 애니메이션 그래프가 없어도 쓴다. 지금의 단일 재생이 클립뿐 아니라 블렌드도 받는다. UE의 단일 노드 재생과 같다.
- 그래프가 생기면 그래프의 노드가 같은 재생기(`AnimationBlendPlayer`)를 쓴다.

## 1.2 범위

| 넣는 것 | 단계 |
|---|---|
| 축 하나와 둘, 표본, 삼각형 보간과 격자 보간 | AB1–AB2 |
| 입력 완화, 가중 완화, 본별 완화 | AB3 |
| 시간 진행, 이벤트, root motion, 평가 | AB4 |
| 동기 마커, 본별 평가 | AB5 |
| 단일 재생과 컴포지션의 바탕, Sparks API | AB6 |
| UE Blend Space 가져오기 | AB7 |
| Strata 편집기 | AB8 |

다루지 않는 것:

- [애니메이션 그래프](../AnimationGraph/README.ko.md)의 노드. 노드가 부를 함수까지만 정한다. 조준 블렌드(UE Aim Offset)를 바탕 pose에 더하는 노드도 그래프의 몫이다. 에셋과 평가는 여기서 만든다.
- 여러 블렌드를 한 그룹으로 맞추는 동기 그룹. 한 블렌드 안의 표본을 맞추는 것은 AB5가 한다.
- 표본의 좌우 반전(UE `bMirror`). 반전표 에셋(UE Mirror Data Table)이 Rocks에 없다. 그 에셋을 만들 때 표본에 칸을 더한다.
- 플러그인이 더하는 분석 함수. 엔진의 분석 함수(UE Analysis)는 편집기와 함께 만든다([10.4절](10-EditorDetail/10.04-ClipAnalysis.ko.md)).
