## 18. 프롬프트 대비 바꾼 점

| 프롬프트 | 이 문서 | 이유 |
|---|---|---|
| 변환 순간 정적 초기화에서 등록, 함수 지역 static 레지스트리 | 상수 초기화 핸들 + 모듈 등록 함수, 값은 `ConfigContext` | 전역 생성자 금지·시험마다 독립 문맥(VD1) |
| Help 누락은 등록 시점 assert·진단 | 컴파일 오류 | 더 일찍 잡는다(VD10) |
| `std::string`·`std::array`·`std::pair` | `String`·`StringView`·`Span`·`cvar::EnumEntry` | 엔진 타입 사용 |
| `Validate(bool(const T&, std::string& err))` | `StringView(*)(const T&)` | 할당 없음, 상수 평가 가능 |
| SFINAE 탐지 | C++23 requires 식 | 같은 효과, 진단이 짧다 |
| 층 10개(Default…Test) | Config 11층 + Hotfix·Code·Server·Scoped | 기존 층과 하나의 순서(Config D2) |
| `Flush`·`SealBoot`·`Acquire` | `Sync`·`CompleteStartup`·`Acquire` | `Sync`·`CompleteStartup`은 기존 이름. `Acquire`는 신규(기존 `Snapshot()`은 소유 스레드 전용) |
| `LoadIni`, `-cvar=` | JSON `Settings`, `--set=` | Config D1 |
| 컨텍스트 id `CreateContext` | `CVarScope`, 객체가 소유 | `ConfigContext`와 이름 충돌 회피, 객체 수명 연동 |
| `Clamp`·`Cheat`·`Replicated` 플래그 | 같다. `UserSetting`·`ConsoleReadOnly` 추가 | Config 플래그 이관 |
| `RequiresRestart` 플래그 | `BootCVar` + `UserSetting()` | 실행 중 바뀌는 `Get()`과 "다음 실행 적용"이 모순(VD15) |
| 층 Test가 가장 강함 | Scoped는 Code와 콘솔 사이, Server가 가장 강함 | 클라이언트 임시 변경이 복제 값을 이기지 않게(UE Temp < Console) |
| 컨텍스트마다 층별 값 | 범위마다 값 하나 | 단순화(VD16) |
| `Get(snapshot, ctx)` 등 overload 넷 | `Get()`·`Get(scope)` 둘 + `SnapshotBinding` | 단순화 |
| 시험 헬퍼 매크로 금지 | CVar 보조(`ScopedOverride`·fixture)는 매크로 없음. 시험 본문은 기존 `TEST`·`CHECK` 틀 | 기존 시험 틀을 바꾸지 않는다. "새 매크로 0개"는 CVar 코드에 적용 |
