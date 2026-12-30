## 9. 부팅 고정 변수

- `cvar::Boot(name, default)` → `BootCVar<T>`. `Get()`만 있다.
- `ConfigContext::CompleteStartup`(Config 5.4 부트 5단계)이 봉인이다. 봉인 전에는 엔진·엔진 플랫폼·프로젝트·프로젝트 플랫폼·기기 프로필·사용자(`UserSetting()`일 때)·세션 층이 값을 정한다.
- 봉인 뒤 이번 실행 값은 바뀌지 않는다. 들어온 변경은 경로에 따라 셋으로 나뉜다. 설정 struct 필드의 `RestartRequired`·`StartupOnly`와 같은 "부팅 값" 규칙이다(Config 5.1·8절 — CF3 구현, Config 개정 7·8).

| 들어온 길 | 처리 | 진단 |
|---|---|---|
| 이번 실행에 바로 쓰는 쓰기(콘솔·코드·범위 임시 변경 층 — 콘솔 입력·이름으로 하는 대입·`Set`·`ScopedOverride`, 설정 struct 필드의 콘솔 이름·필드 경로 포함 — 개정 12) | 쓰기 때 거부한다. 부른 쪽이 바로 효력을 기대하므로 결과로 알린다. 이 층의 문서 입력(`AddLayerText`)에 부팅 값이 하나라도 있으면 문서 전체를 거부한다. 봉인 뒤 아직 등록되지 않은 이름이라 받은 쓰기는 그 이름을 등록할 때 받지 않는다 | Error `BootSealed` |
| 파일 층(엔진·엔진 플랫폼·프로젝트·프로젝트 플랫폼 파일의 hot reload, `UserSetting()` 변수의 사용자 층) | 층에는 받아 두고 Sync가 지금 값과 출처를 유지한다. (이름, 대기 값, 지금 값)을 재시작 대기 목록(`ConfigContext::GetPendingRestarts`)에 남긴다. 다음 실행에 같은 파일이 다시 읽히기 때문이다. 되돌리면 대기가 없어진다 | Note `RestartRequired` |
| 그 밖의 층(기기 프로필·품질·기능 묶음 같은 파생 층, 핫픽스·세션·서버(`Server`) 같은 휘발 층) | 지금 값을 유지하고 대기를 만들지 않는다 | Warning `BootValueIgnored`(같은 이름·층·출처에 한 번) |

- 파생 층을 대기로 두지 않는 까닭: 시작 뒤 GPU 특성으로 다시 고른 기기 프로필이 부팅 변수를 정하면, 다음 실행의 부팅 때는 GPU 특성이 없어 같은 값이 다시 대기가 된다("영원한 대기"). 부팅 때 GPU 특성을 아는 방법은 Config 11절의 결정 필요 항목이다.
- **다음 실행용 값.** `UserSetting()` 부팅 변수는 봉인 뒤에도 사용자 층 쓰기(옵션 메뉴에서 그래픽 backend 고르기 등)를 받는다. 그 값은 사용자 파일에 저장되고 이번 실행의 `Get()`은 바뀌지 않는다. 위 표의 파일 층 행 그대로 대기 목록에 오르고, Explain은 `pending restart: <값>`을 보인다. 옵션 메뉴는 대기 목록으로 "재시작 필요" 표시를 한다. 이것이 프롬프트의 `RequiresRestart`를 대신한다(17절 VD15).
- 대기 목록은 Config CF3 구현(`ConfigPendingRestart`·`GetPendingRestarts`)을 그대로 쓴다. CVR4는 그 위에 `BootCVar`를 올리고, 쓰기 때 거부(`BootSealed`)를 더했다. 직접 쓰기 거부는 `BootCVar`(부팅 동적 변수 포함 — CVR7에서 CF2 독립 설정의 `StartupOnly`·`RestartRequired`가 이것이 됐다)와 설정 struct 필드의 `RestartRequired`·`StartupOnly` 지정자에 건다(필드는 CVR6 결정 — Config 8절 개정 13). 필드 지정자는 설정 struct에만 남는 성질이고(필드는 CVar 칸이 아니라 설정 struct 저장소에 있다 — 7.2절), 규칙은 `BootCVar`와 같다: 바로 쓰는 층 `BootSealed`, 파일 층 재시작 대기, 파생·휘발 층 `BootValueIgnored`.
- 봉인 때 부팅 값을 불변 블록으로 굳힌다. 봉인 뒤 모든 snapshot의 부팅 값은 같다(조각을 공유하고, 봉인 뒤 등록한 부팅 변수는 그 조각을 복사해 칸을 더한다). `Get()`은 묶인 snapshot의 부팅 블록 칸을 읽는다(범위·세대 없음).
- 봉인 전 snapshot을 읽는 `Get()`은 Debug·Development 빌드에서 assert다(초기화 순서 버그를 잡는다). 봉인 전 호출뿐 아니라 봉인을 넘겨 살아 있는 명시 `SnapshotBinding`, 다른 스레드가 쥔 봉인 전 snapshot도 같다. 렌더 lane과 worker는 봉인 뒤에 시작하므로(Config 5.4 순서) 실제로는 게임 lane의 부트 코드만 해당한다.
- 큐에 남은 쓰기가 있으면 `CompleteStartup`은 `Busy`다(그대로 봉인하면 그 쓰기가 부팅 값에서 빠진다). 호스트는 Sync한 뒤 봉인한다.
- 콘솔에서 바꾸려 하면 `render.backend is a boot variable; set it in a config file or with --set and restart`를 출력한다. Explain·dump는 `[boot]`를 붙인다.
- 실행 중 바꿀 수 있는 값은 `CVar`, 이번 실행 동안 고정인 값은 `BootCVar`다. "실행 중 바꿀 수 있지만 효력은 다음 실행"이라는 세 번째 종류는 두지 않는다. `Get()`이 새 값을 바로 돌려주면서 효력은 다음 실행이라는 것은 모순이기 때문이다.
