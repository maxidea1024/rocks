## 11. 프리셋 묶음

```cpp
CVarGroup ShadowGroup = cvar::Group("quality.shadow", 2)
    .Help("Shadow scalability")
    .Level(0, {{ShadowQualityLevel, ShadowQuality::Off},    {ShadowDistance, 1000}})
    .Level(1, {{ShadowQualityLevel, ShadowQuality::Low},    {ShadowDistance, 3000}})
    .Level(2, {{ShadowQualityLevel, ShadowQuality::Medium}, {ShadowDistance, 6000}})
    .Level(3, {{ShadowQualityLevel, ShadowQuality::Epic},   {ShadowDistance, 15000}});
```

- 묶음 자체가 int32 변수다(`ShadowGroup.Get()`은 등급). 허용 값은 정의된 등급뿐이다. 정의되지 않은 등급은 사이에 있어도 거부한다(`UndefinedLevel`).
- 항목 `cvar::PresetEntry`는 `template <class T> constexpr PresetEntry(const CVar<T>&, TypeIdentityT<SetArg<T>>)` 생성자다(String·Name 변수의 값은 `StringView` — 상수로 만들 수 있는 타입이어야 하므로 `Set`의 인자 타입을 쓴다). `1000` → float 같은 암시 변환은 되고(목록 초기화라 좁히는 변환은 컴파일 오류), 타입이 다르면 컴파일 오류다(`Preset entry value type must match the CVar type`). `BootCVar`는 `static_assert` overload로 거부한다(4.3절 문구). 묶음이 다른 묶음을 항목으로 가지려면(전체 품질 `quality.overall`) `{ShadowGroup, 2}` 형태의 묶음 항목 overload를 쓴다.
- 묶음의 묶음은 DAG만 허용한다. 자기 자신을 항목으로 넣거나 순환(A의 항목이 B, B의 항목이 A)이 생기면 `Register`가 거부한다(`InvalidArgument`, Error `GroupConflict` — 메시지에 순환 경로 `a -> b -> a`). 항목이 다른 .cpp의 묶음을 주소로 가리키므로 컴파일 때는 막을 수 없다.
- 한 변수(묶음 변수 포함)는 한 묶음의 항목만 될 수 있다. 같은 변수를 항목으로 가진 두 묶음은 묶음의 묶음 관계가 아니어도 `Register`가 거부한다(`InvalidArgument`, `GroupConflict` — 두 묶음 이름). 두 묶음이 같은 칸을 쓰면 등록 순서가 결과를 정하기 때문이다. 묶음의 묶음은 부모가 자식 묶음의 등급만 정하므로 겹침이 필요 없다.
- 항목은 핸들 **주소**만 담고, 번호는 Sync에서 읽는다. 다른 .cpp에 정의된 변수를 가리켜도 정적 초기화 순서와 무관하다(주소는 상수다). 가리키는 변수가 아직 등록되지 않았으면 그 항목은 등록될 때까지 보류된다.
- 항목 값의 범위·`Validate`·enum 표·출시 규칙(개발 전용 변수), 묶음 항목의 등급은 항목 변수가 다른 .cpp에 있을 수 있어 컴파일 때 볼 수 없다. 묶음과 항목 변수가 둘 다 등록되는 때(묶음 등록 때 이미 등록된 항목, 항목이 나중에 등록될 때)에 검사해 맞지 않으면 (묶음, 등급, 항목)마다 Error 한 번을 남기고 그 항목을 펼치지 않는다. 펼칠 때도 같은 검사를 하고 같은 키로 다시 내지 않는다.
- 등급을 바꾸면 Quality 층의 그 묶음 태그를 `Unset`하고 새 등급 항목을 쓴다. 출처는 `quality.shadow@2`다.
- 구성원 표시는 자동이다: 어떤 묶음의 항목인 변수만 Quality 층 쓰기를 받는다(Config의 `QualityMember` 플래그를 없앤다). 구현은 Quality 층을 묶음 펼침 전용으로 둔다: 그 층에 직접 쓰는 입력(`AddLayerText`·`AddAssignment`·`Set`·`Unset`·`ClearLayer`)은 모두 거부하고(`LayerNotAllowed`), 펼침은 항목에만 쓰므로 항목이 아닌 변수는 Quality 층 값을 받을 길이 없다.
- 같은 등급에 같은 변수 두 번, 같은 등급 두 번 정의, 기본 등급 미정의는 컴파일 오류다. 크기 한도는 이름 있는 상수 `MaxGroupLevels`(8)·`MaxEntriesPerLevel`(32)이다. consteval 안에서는 할당할 수 없으므로 `CVarGroup`은 이 고정 용량을 품는다(항목은 정의 주소 + `ScalarValue` 48 byte라 묶음 하나에 약 12 KiB의 정적 데이터). 묶음은 수십 개 이하라 받아들인다.
- 프로젝트는 `Quality.json5`(Config 6.1)에서 코드가 정의한 항목의 **값만** 바꿀 수 있다. 항목 추가는 코드에서 한다.
- Config 6.1의 나머지 규칙은 그대로다: 사용자가 고른 등급은 사용자 층에 저장한다(묶음 변수는 늘 `UserSetting()`). 등급 조합이 장치 능력(`DeviceCaps`)으로 불가능하면 정해진 순서로 낮추고 사유를 진단에 남긴다.
- 낮춘 등급은 묶음 변수에 쓰지 않는다. 묶음 변수(`ShadowGroup.Get()`)는 사용자가 고른 등급 그대로이고, 낮춤은 펼칠 때 쓰는 등급에만 적용된다. 그래서 Quality 층 항목 값이 낮춘 등급의 것이 된다. 사용자 층보다 약한 Quality 층에 등급을 써서는 효력이 없고, 고른 값을 덮어쓰면 장치가 바뀐 뒤 원래 선택을 잃기 때문이다. 펼친 등급은 Explain·진단에 `quality.shadow@1 (requested 3, lowered: <사유>)`로 보인다.
- `GroupBuilder`도 복사·이동 삭제와 `&&` 체인을 따른다.
