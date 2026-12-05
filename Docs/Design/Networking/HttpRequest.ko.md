# 런타임 HTTP 요청 모듈

Windows x64·macOS·Android(같은 libcurl 백엔드)에서 구현한 범위와 후속 전송 기능의 목표를 함께 기록한다. 실행한 시험은 9절에서 확인할 수 있다.

## 현재 구현 범위 (2026-12-03)

Windows x64·macOS·Android에서 libcurl multi 기반 전송과 `HttpClient`의 전용 스레드, 대기 순서,
요청 수·요청 payload·응답 payload 한도, 전체 시간 제한, 취소, 완료 큐 수거를 제공한다.
완료 알림(`Initialize`의 `onCompletion` — 사용자 병합 검증 2026-12-04)은 완료 하나를 꺼낼 수
있게 된 직후 작업 스레드에서 잠금 밖으로 부른다. 소비자는 폴링 대신 이 알림으로 깨운다(시험은
ManualResetEvent gate로 기다리고 시한은 바깥 실행에만 둔다). 알림 안에서는 Submit·Cancel·
TryTakeCompletion만 부르고 Shutdown·소멸은 부르지 않는다(작업 스레드를 기다리므로 교착).
백엔드가 영구 실패하면(curl perform·poll 실패) 원인을 Error 로그로 한 번 남기고 이후 Submit은
DependencyFailed다. 로그에는 URL을 넣지 않는다.
HTTP 상태 코드는 전송 성공 여부와 분리하며 응답 헤더는 우선 원본 바이트로 보관한다.
완료를 소비하지 않은 요청도 요청 수·요청 payload 한도에 포함한다. 응답 한도는
요청별이고, allocator의 여유 용량이나 libcurl 내부 메모리는 이 숫자에 포함되지 않는다.

현재 자동 리다이렉트, 프록시, 재시도, 스트리밍 응답, HTTP/2와 압축 응답은 지원하지
않는다. 시간 제한을 끄는 옵션과 구조화된 응답 헤더도 아직 없다. HTTPS는 Windows에서 Schannel의
시스템 신뢰 저장소, macOS·Android에서 Mbed TLS와 OS 인증서 묶음(5절)으로 인증서·호스트를 검증하지만 로컬 CA를 이용한 TLS 시험은 남아 있다.
인증서 폐기 검사는 닿을 때만 한다(5절).
취소 또는 시간 초과는 이미 서버에서 시작된 작업을 되돌리지 않는다. DNS resolver의
시스템 호출이 지연되면 종료 시 resolver 스레드 회수가 지연될 수 있으며 이 경계는
아직 테스트하지 않았다. Windows x64·macOS·Android 외 플랫폼의 클라이언트는 Unsupported다. 이후 절의
기능과 테스트는 목표이며 현재 완료된 기능으로 간주하지 않는다.

## 1. 목적과 영역

`HttpRequest`는 기존 엔진 런타임 모듈 규칙을 따르며 `Engine/Source/Runtime/HttpRequest/`에 둔다. HTTP 요청과 응답을 담당하고 실시간 패킷 전송과 복제는 별도 모듈로 설계한다.

- 게임 클라이언트, 전용 서버, 에디터, 도구에서 사용할 수 있는 엔진 런타임 모듈이다. UI·Graphics·에디터·게임 월드에 의존하지 않는다.
- 공개 API는 Rocks 타입으로 작성하며 libcurl 헤더·핸들·콜백을 노출하지 않는다. 백엔드는 교체 가능하다.
- HTTP/HTTPS만 사용한다. 다른 libcurl 프로토콜을 공개하지 않고 리다이렉트에도 같은 프로토콜 제한을 적용한다.
- libcurl은 프로젝트의 ThirdParty 규칙에 따라 소스·원본 아카이브 해시·라이선스·변경 내역·플랫폼 빌드 설정을 추적한다. 외부 시스템에 우연히 설치된 DLL이나 실행 파일을 런타임 의존성으로 사용하지 않는다.
- 최초 백엔드 및 테스트 대상은 Windows였고 macOS·Android는 같은 libcurl 백엔드를 쓴다(5절). 나머지 플랫폼은 빌드와 TLS를 검증하기 전까지 지원 완료로 표시하지 않고, 미지원 플랫폼이 예기치 않게 컴파일·링크에 성공한 것처럼 보이지 않게 한다.
- HttpRequest와 향후 Socket·Transport·Replication은 서로 의존하거나 같은 이벤트 루프를 강제하지 않는다. 대용량 HTTP 전송과 실시간 패킷의 작업·메모리 예산을 분리한다. 공통 주소·DNS·TLS 계층은 실제 공유 요구가 생겼을 때 별도 설계한다. 전용 서버의 HTTP와 실시간 전송은 독립적으로 선택하며 SSE는 HTTP 서비스의 스트림이다.

## 2. 계층과 소유권

호출자는 HTTP 클라이언트/서비스에 요청을 제출한다. 서비스는 요청과 전송 백엔드를 소유하고, 개별 요청 핸들로 진행 상태와 취소를 제어한다. 결과는 호출자가 지정한 완료 실행 컨텍스트 또는 명시적인 완료 큐에서 수신한다. HTTP 계층은 웹 이미지 캐시·이미지 디코드·UI 자원을 알지 않는다.

공개 요청은 메서드, URL, 다중값을 보존하는 헤더, 소유권이 명확한 본문, 시간·크기 제한과 리다이렉트 정책을 가진다. 응답은 전송 결과, HTTP 상태, 헤더, 본문 또는 스트림 결과, 최종 URL을 분리해 전달한다. `404`와 `500`도 응답을 수신한 전송 완료이며 네트워크 연결 오류와 다르다.

요청 생성·제출 시 전달한 문자열, 헤더 및 본문은 서비스 소유로 복사하거나 호출자 수명을 명시적으로 보장하는 별도 타입을 사용한다. 호출자 버퍼를 수명 계약 없이 비동기로 참조하지 않는다. 헤더에는 CR/LF를 허용하지 않는다.

## 3. 스레드, 큐와 상태

libcurl multi 핸들과 모든 easy 핸들은 전용 HTTP 스레드 한 곳에서만 생성·조작·제거한다. 다른 스레드는 명령 큐로 제출·취소·종료를 요청하고, 필요한 경우 `curl_multi_wakeup`으로 대기를 깨운다. `curl_multi_poll`의 wakeup 의미와 DNS 설정을 확인하고 busy polling을 하지 않는다. HTTP 스레드에서 느린 사용자 콜백·UI 코드·이미지 디코딩·디스크 동기 쓰기를 실행하지 않는다.

상태는 Created → Queued → Running → Completed/Cancelled/Failed 중 하나로 종결한다. 전송 결과와 HTTP 응답 코드는 별도 필드다. 제출 성공 후 종결 결과는 정확히 한 번 전달한다. 취소·완료 경합은 서비스가 정한 직렬화 지점에서 승자를 결정하며, 취소를 요청했다는 사실만으로 이미 확정된 완료를 바꾸지 않는다. 취소가 확정되면 후속 완료를 중복 전달하지 않는다.

백엔드는 실패한 큐 할당, 스레드 생성, curl 초기화·옵션 설정·핸들 등록, 결과 큐 포화, shutdown을 누락 없이 처리한다. 결과 큐에 한도를 둘 경우 승인한 요청의 종결 통지를 잃지 않을 백프레셔 또는 사전 예약을 정의한다. 동기화와 사용자 콜백은 분리하고 콜백 안에서 재시도·취소·소유자 파괴가 가능해야 한다.

종료는 신규 제출 거부 → 큐와 진행 중인 요청의 결정적 취소 → 핸들 제거·정리 → 완료 통지 처리 → 스레드 종료 → 전역 curl 수명 정리 순서다. 전역 초기화는 다른 libcurl 소비자 및 동적 모듈 언로드와의 충돌을 고려해 명시적으로 관리한다. 전역 allocator hook을 다른 라이브러리 소비자 모르게 변경하지 않는다.

공개 서비스 제출·취소와 종료는 서로 다른 스레드에서 호출할 수 있어야 한다. 요청을 승인하지 못한 경우 동기 오류를 돌려주고 완료 통지를 만들지 않는다. 승인한 요청은 정확히 한 번 terminal 결과를 보존한다. 정확히 한 번은 완료 큐에 결과를 보존한다는 뜻이며, 호출자가 큐를 펌프하지 않거나 소유자를 파괴하면 사용자 코드가 반드시 실행된다는 뜻은 아니다. 큐의 소유·용량·폐기 및 명시적 결과 포기 방법은 API에 드러낸다. HTTP 스레드가 자기 자신을 join하거나 사용자 콜백에서의 종료가 교착되지 않아야 한다.

스트림의 각 chunk는 명시적 소유권을 갖고 callback을 벗어난 후 유효기간을 API로 정의한다. 개별 요청과 전체 큐 모두 바이트 한도를 지킨다. 수신 큐가 차면 HTTP 소유 스레드에서 전송을 pause하고 소비 가능 시 같은 소유 스레드에서 resume한다. 지연된 소비자가 다른 요청의 진행을 막지 않는다. 취소는 이미 게시한 chunk와 terminal 결과의 순서를 정의하며, consumer가 파괴된 뒤에는 그 consumer에 새 chunk를 보내지 않는다. 일시정지 중 전체 마감은 계속 흐르고 idle 제한의 계산 여부를 명시한다.

## 4. 요청 기능과 제한

- GET, HEAD, POST, PUT, PATCH, DELETE와 명시적인 사용자 메서드, 요청 헤더·바이트 본문을 지원한다. GET/HEAD 본문, 중복 헤더와 대소문자 비교의 의미를 테스트한다.
- 응답을 제한된 메모리 버퍼로 받는 경로와 대용량 스트리밍 경로를 분리한다. 파일 저장·스트리밍은 블로킹 I/O가 HTTP 이벤트 루프를 멈추지 않도록 별도 실행기와 bounded queue/backpressure를 사용한다.
- 연결 시간 제한, 전체 시간 제한, 저속/유휴 제한과 전역·호스트별 동시 연결 상한을 제공한다. 장시간 SSE 수신은 호출자가 전체 시간 제한과 유휴 정책을 별도로 정할 수 있다.
- 리다이렉트의 기본 허용 여부, 횟수, HTTPS→HTTP 다운그레이드, 다른 origin의 인증 헤더와 쿠키 전달 정책을 명시하고 테스트한다. 자동 리다이렉트가 이 계약을 충족하지 않으면 각 hop을 직접 검증한다.
- 301/302/303과 307/308에서 메서드 및 본문의 보존·변경을 명시한다. 재전송 불가능한 본문은 조용히 재전송하지 않는다. 1xx 다음 최종 헤더, 중복 헤더, trailer와 각 hop의 상태·최종 URL을 손실 없이 구분할 수 있어야 한다. URL·헤더 개수와 바이트 상한을 둔다.
- TLS 인증서 체인과 호스트 검증은 기본 활성화한다. 테스트 전용 로컬 CA 주입과 운영 환경의 보안 해제 옵션을 구분한다.
- 응답 바이트 상한은 Content-Length를 신뢰하지 않고 수신 중 검사한다. 압축 전송을 허용하는 경우 압축 해제 전후 각각의 한도를 확인한다. 기존 Rocks Zlib의 Z_PREFIX/Z_SOLO 제약 때문에 압축 지원을 가정하지 않는다.
- 자동 재시도는 기본 비활성화한다. 호출자가 선택하면 멱등성, Retry-After, 시도 횟수, 백오프, 취소 및 전체 마감 시간을 함께 적용한다. POST를 무조건 재전송하지 않는다.
- 전체 마감은 제출 승인 시각부터 큐 대기, DNS, 연결, redirect와 retry를 모두 포함한다. SSE 등의 장시간 스트림은 전체 제한과 유휴 제한을 호출자가 분리해서 설정한다.
- URL, 인증 헤더, 쿠키, 요청/응답 본문을 기본 로그에 쓰지 않는다. 진단에는 요청 ID, 상태 범주, HTTP 코드, 경과 시간, 바이트 수를 사용한다.
- HTTPS·HTTP/2·압축·resolver는 백엔드 빌드 기능으로 명시한다. 지원되지 않는 기능은 명확히 실패하거나 협상된 실제 기능으로 보고하며, HTTP/2를 빌드 여부 확인 없이 보장하지 않는다.

## 5. 백엔드와 플랫폼

Windows 초기 구성은 libcurl multi, Windows TLS/Schannel, 시스템 신뢰 저장소, 비차단 DNS resolver를 목표로 한다. 공식 배포 원본과 보안 버전을 기준으로 빌드하며, 로컬 vcpkg나 다른 엔진의 소스·설정·바이너리는 사용하지 않는다. HTTP/2, gzip 등 선택 기능은 해당 의존성과 함께 별도 검증한다.

2026-12-03에 공식 curl.se에서 받은 8.23.0 release tar.xz의 SHA-256은 `8dadd7d2536a314f982ad05a651b713f426bf7d02cc2c76cffb9796f2218e6c5`다. 릴리스 서명의 공개키 지문은 공식 검증 안내의 `27ED EAF2 2F3A BCEB 50DB 9A12 5CC9 08FD B71E 12C2`와 일치하고 서명 검증에 성공했다. 이 기록은 배포 원본 검증이지 Rocks의 빌드·런타임 검증을 뜻하지 않는다.

- **전역 초기화(2026-12-04 결정)**: `curl_global_init`·`curl_global_cleanup`은 프로세스 참조 수(`CurlGlobal` — 첫 획득이 초기화, 마지막 반납이 정리, 내부 잠금)로 한 번만 한다(UE 5.8 `FCurlHttpManager::InitCurl` → `UE::Curl::ConditionalInitialize`도 프로세스에 한 번). 여러 `HttpClient`(캐시·원격 이미지 서비스마다 하나)가 동시에 있어도 된다. 다른 libcurl 소비자는 엔진 안에 없다.
- **인증서 폐기 검사(2026-12-04 결정)**: `CURLSSLOPT_REVOKE_BEST_EFFORT` — CRL·OCSP에 닿으면 검사하고, 닿지 못하면(오프라인·방화벽) 그 때문에 실패하지 않는다. Schannel 기본(엄격)은 폐기 정보 서버에 닿지 못하면 HTTPS 전체가 실패하고, UE는 OpenSSL 자체 인증서 묶음을 써 폐기 검사를 하지 않는다(`CurlHttp.cpp` `CURLOPT_SSL_CTX_FUNCTION`). 인증서·호스트 이름 검증은 그대로 켠다.

- **macOS·Android 백엔드(2026-12-06 결정 — 같은 날의 NSURLSession 백엔드를 대신한다)**: Windows와 같은 libcurl multi 백엔드(`Private/Curl`)다. UE도 Android·Linux에서 libcurl을 쓰고 플랫폼마다 전송을 따로 두지 않는 편이 계약·시험을 하나로 지킨다. curl은 Secure Transport를 뺐고 Apple SecTrust 검증(`vtls/apple.c`)은 OpenSSL·GnuTLS와만 묶이므로, TLS는 Mbed TLS 4.1.2(`Engine/Source/ThirdParty/MbedTls`, TF-PSA-Crypto 포함, Apache-2.0)로 한다. 구성은 TLS 1.2·1.3 클라이언트만이고(서버·DTLS·PSK·PSA 키 저장·인증서 쓰기 끔 — `rocks/rocks_*_user_config.h`), 엔트로피는 getrandom(Android)·/dev/urandom(macOS), 스레드는 pthread다. curl 구성은 `curl-8.23.0/rocks/Posix/curl_config.h`(CMake `curl_config-cmake.h.in`에서 손으로 옮김, Windows와 같은 기능 집합)이고, 신뢰 루트는 macOS `/etc/ssl/cert.pem`(`CURL_CA_BUNDLE`), Android `/system/etc/security/cacerts`(`CURL_CA_PATH`)다. macOS 키체인에만 더한 루트(기업 프록시 등)는 이 묶음에 없으므로 신뢰하지 않는다. 폐기 검사 옵션(`REVOKE_BEST_EFFORT`)은 Mbed TLS 백엔드가 쓰지 않는다(폐기 검사 없음 — UE OpenSSL 구성과 같다). curl.h는 Windows에서 SDK 헤더 쌍으로 감싸야 하므로 백엔드는 `"CurlApi.h"`를 include하고 HttpRequest.Build.cs가 `Private/Win64` 또는 `Private/Posix`를 private include 디렉터리로 더한다. macOS는 curl `lib/macos.c`가 부르는 SystemConfiguration·CoreFoundation 프레임워크를 링크한다. 확인(2026-12-06, Apple M5 Pro): EngineTests `Http` 37개, `Rocks.ToolTests native`의 `Native.HttpTransport`·`Native.HttpCache`·`Native.RemoteImage` 53개가 macOS에서 통과했다(이 날부터 이 시험들을 macOS에서도 등록한다). 공개 HTTPS는 TLS 1.3으로 받았고(NASA 이미지 서버), badssl.com의 만료·자체 서명·호스트 불일치·신뢰하지 않는 루트 인증서는 모두 CURLE_PEER_FAILED_VERIFICATION(60)으로 거부했다. Android는 arm64 EngineTests 빌드까지 확인했고 기기 실행·인증서 경로 검증은 아직이다.

Linux, Android, Apple과 콘솔은 빌드 규칙·TLS·인증서·네트워크 권한·정지/재개·SDK 정책을 각각 검증한다. 플랫폼 네이티브 백엔드를 추가해도 공개 요청 및 완료 계약은 같아야 한다. 컴파일 시 지원 목록과 런타임 capability 조회 결과가 일치해야 한다.

일반 HTTP 클라이언트에서 localhost·사설망을 일괄 차단하지 않는다. 신뢰할 수 없는 URL을 수신하는 소비자는 도메인·포트·연결 IP 및 각 redirect hop의 접근 정책을 별도로 제공한다. 프록시 사용 시 검증 대상의 의미와 DNS 재바인딩을 따로 다룬다. 미지원 백엔드는 명시적 Unsupported 결과를 반환하며 이를 지원 플랫폼으로 보고하지 않는다.

## 6. 필수 테스트 케이스

### 단위·계약

1. 요청 값과 본문의 복사·이동·파괴, 중복 헤더, 무효 URL·헤더, 빈 본문, 사용자 메서드.
2. 성공, 204, 301/302/307/308, 304, 400, 404, 429, 500과 transport 오류의 분리.
3. 호출 스레드와 완료 실행 컨텍스트, callback 재진입·소유자 파괴, 요청 핸들 수명.
4. 큐 대기·DNS·연결·본문 수신 중 취소, 완료와 동시 취소, 반복 취소, 종료와 제출 경쟁, 정확히 한 번의 종결.
5. 큐 용량·메모리 한도·할당 실패, 다수 요청의 공정성과 호스트/전체 연결 제한.
6. 느린 스트림, 큰 응답, Content-Length 누락/거짓, 초과 시 즉시 중단, 스트리밍 소비자의 backpressure.
7. 재시도와 Retry-After, 멱등성, 전체 마감, 반복 오류 및 cancellation.
8. 지원되지 않는 스킴, CR/LF 헤더, 리다이렉트 도메인·다운그레이드·민감 헤더 전달 제한.
9. 로그에 URL query, 토큰, 쿠키, 본문이 나타나지 않음.
10. 완료 소비자 소멸·미펌프·큐 포화, 콜백의 서비스 파괴/종료와 재진입, 승인 실패 시 callback 미발생.
11. stream pause/resume·소비자 중단·취소·shutdown 경쟁, chunk의 소유권·순서·버퍼 제한과 다른 요청의 공정성.
12. 1xx, 중복 Set-Cookie와 trailer, redirect별 메서드와 body, 두 origin 사이 인증 정보 누출, 압축 전후 한도.
13. 두 사용자의 독립 클라이언트 초기화·종료와 TLS/resolver·HTTP2 capability가 실제 빌드 결과와 일치.

### 실제 백엔드 통합

외부 인터넷에 의존하지 않는 로컬 HTTP 서버로 모든 메서드·헤더·바이트를 왕복한다. 지연 응답, 중간 절단, 청크 분할, 전송 오류, 연결 재사용, 수백 요청 및 장시간 스트림과 일반 요청의 동시 진행을 검증한다. HTTPS는 테스트 CA를 명시적으로 신뢰시키며, 만료·잘못된 호스트·미신뢰 인증서는 거부한다. 전송 중 서버 종료 및 프로세스 shutdown에서도 정리된다.

### 빌드와 성능

서버/게임/에디터 타깃과 실제 사용하는 Debug·Development·Release에서 의존성 경계를 검증한다. 동시 요청 수, 이벤트 루프 CPU, 요청별 메모리, 완료 지연, 취소·종료 지연, 연결 재사용률을 기록한다. 제한 수치는 플랫폼별 측정 후 확정하며 측정 없이 보장하지 않는다.

## 7. 관련 웹 이미지 계약

별도 웹 이미지 런타임 서비스가 이 모듈을 소비한다. 네트워크 응답을 디코딩하는 작업과 UI 텍스처 업로드는 분리한다. URL 변경 시 세대 검사, 다중 구독 중 취소, 계정별 캐시 격리, HTTP 캐시 지시, 디스크 원자적 저장, GPU 완료/실패·퇴역을 별도 명세와 테스트로 보장한다. 게임 Shipping 타깃에서 Developer/ImageCodec에 의존하지 않는다.

## 8. 단계별 완료

1. 계층·이벤트·수명 및 테스트 스펙에 대해 독립 리뷰를 마친다.
2. 서드파티 원본과 TLS/resolver 구성을 검증하고 Rocks 빌드에 연결한다.
3. HTTP 공개 API, 큐, 비동기 백엔드를 구현하고 단위 및 로컬 서버 테스트를 통과한다.
4. 웹 이미지 런타임 디코드·서비스·UI 위젯 및 캐시를 구현하고 별도 테스트와 UiDemo를 검증한다.
5. 플랫폼별 미검증 사항과 측정치를 기록하고 독립 코드 리뷰 및 수정 후 커밋한다.

## 9. 실행한 시험 (2026-12-03)

Windows x64 Debug 단일 실행 파일 구성에서 로컬 HTTP 서버를 사용하는 `Native.HttpTransport` 7개와 네이티브 `HttpRequest_` 15개(Headers 8, Request 3, Curl 4)가 통과했다. 네이티브 테스트는 10회 반복했다.

병합 검증(2026-12-04)에서 더한 것: `Native.HttpTransport` header-limited(응답 헤더 한도 → CapacityExceeded, curl·client 둘 다), running-and-pending-cancel(진행 중 요청 하나만 Cancel → Shutdown 전에 Cancelled), timeout(답하지 않는 서버 → TimedOut), 네이티브 `HttpRequest_ClientRejectsRequestBytesOverLimit`·`ClientRejectsHeadWithBody`·`CurlBackendsShareGlobalState`. 프로브는 sleep 폴링 대신 완료 알림 gate로 기다린다. 테스트 CA를 사용하는 HTTPS, 다른 플랫폼과 Release 구성은 이 결과의 검증 범위에 포함되지 않는다.

Windows x64 Debug 모듈 DLL 구성에서도 공개 API를 사용하는 전송 시험 4개가 통과했다. 같은 서버 하네스에서 캐시 2개와 원격 이미지 26개를 함께 검증했다. 단일 실행 파일 구성에서만 백엔드 내부 시험 3개를 추가로 실행한다.
