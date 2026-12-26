## 39. struct의 이름 멤버(개정 420)

**문제.** Sparks에는 `Name` 형식이 없다. 그래서 엔진 struct를 VM 버퍼로 옮길 때 `Name` 멤버는 칸이 없었다. 스크립트가 받은 struct를 엔진 함수에 그대로 돌려주면 그 멤버가 기본값이 된다. 로그도 없다. `Name` 멤버가 있는 struct는 Sparks 클래스의 필드로도 쓸 수 없었다("members with no script value mapping").

**결정.** `Name` 멤버에 숨은 칸을 준다. 스크립트에는 여전히 보이지 않고, 값만 지나간다.

- 배치: Scalar 4칸(`domain`, `id`, `displayId`, `number`와 `kind`를 합친 것)이다. `Name`의 멤버를 그대로 싣는다. 실행 중에만 있는 값이고 저장하지 않는다.
- 쓰기: 칸을 `Name`으로 되돌리고 `IsValid`가 거짓이면 거부한다. 다른 pool의 이름은 엔진의 필드 쓰기가 거른다.
- 모든 칸이 0이면 빈 이름이다. 스크립트가 만든 struct의 기본값과 맞다.
- `Optional<Name>`과 컨테이너 안의 `Name`은 그대로 칸이 없다. 그런 멤버가 있는 struct는 지금처럼 필드로 쓰지 못한다.
- 배치가 모든 멤버를 담으므로 `Name` 멤버만 있던 struct는 Sparks 클래스의 필드와 배열 원소로도 쓸 수 있다.

**시험.** 함수 인자와 결과를 지난 이름이 그대로인지, 스크립트가 만든 struct의 이름이 비었는지, Sparks 클래스의 필드가 엔진이 쓴 이름을 지키는지를 본다. 칸이 없는 멤버를 가진 struct의 거부 시험은 `Guid` 멤버로 바꾼다.
