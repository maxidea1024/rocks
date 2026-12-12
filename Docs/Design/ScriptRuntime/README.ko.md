# ScriptRuntime 설계(EI2)

기준일: 2026-12-12 · 개정 202 · 상태: EI2a–EI2e·EI2f1·EI2f3·EI2f4·EI2f5·EI2f6a·EI2f6b·EI2f7·EI2f8a·EI2f8a2·EI2f8b·EI2f8c·EI2f8c2·EI2f8d1a·EI2f8d1b·EI2f8d2a·EI2f8d2b 구현(f8e3e3·f9a–f9d·f10·EI2g까지 구현 — f11은 EI3e로, f2는 EI5로, f6c는 소비자가 생길 때), EI3 계획(14절)·EI3b2 설계(15절)·EI3c 확인·EI3d1 설계·EI3d1a 구현·EI3d1b 설계·EI3d1b 구현(16절), EI3d2 설계(17절)·d2a·d2b·d2c·d2d 구현(17.1–17.7절), EI3e 설계(18절)·e1a·e1b·e2 구현(18.3–18.6절), EI3f 설계(19절)·f1 구현(19.2절)·f2 설계(19.3절)·f2a 구현(19.4절)·f2b 구현(19.5·19.6절)·f2c 구현(19.7·19.8절)·f3 설계(19.9절)·f3a 구현(19.10절)·f3b 구현(19.11절)·f3c 구현(19.12절)·f3d 구현(19.13절)·f3e 구현(19.14·19.15절)·EI3g 설계·g1 구현(16장 20.1·20.2절)·g2 설계(20.3절)·g2a 구현(20.4절)·g2b 구현(20.5절)·g3 설계(20.6절)·g3a·g3b 구현(20.7절) — EI3g 끝, EI5 계획(17장 21절)·EI5a 설계(18장 22절)·EI5a1 구현(22.4절)·EI5a2 상세(22.5절)·EI5a2a 구현(22.6절)·EI5a2b 구현(22.7절)·EI5a2c1 구현(22.8절)·EI5a2c2 구현(22.9절) — EI5a 끝, EI5b 설계(19장 23절)·EI5b1 구현(23.6절)·EI5b2 구현(23.7절)·EI5b3a 구현(23.8절)·EI5b3b 구현(23.9절)·EI5b3c 구현(23.10절)·EI5b4a 구현(23.11절)·EI5b4b 구현(23.12절)·EI5b4c1 구현(23.13절)·EI5b4c2 구현(23.14절) — EI5b 끝, EI5c 설계(20장 24절)·EI5c1 구현(24.4절)·EI5c2 상세(24.5절)·EI5c2a 구현(24.6절)·EI5c2b 구현(24.7절)·EI5c3 상세(24.8절)·EI5c3a 구현(24.9절)·EI5c3b 구현(24.10절)·EI5c4 상세(24.11절)·EI5c4a 구현(24.12절 — c4b는 EI4 뒤)·EI5d 설계(25절)·EI5d1 구현(25.4절)·EI5d2 구현(25.5절)·EI5d3 상세(25.6절)·EI5d3a 구현(25.7절)·EI5d3b 구현(25.8절)·EI5d4 상세(25.9절)·EI5d4a 구현(25.10절)·EI5d4b 구현(25.11절)·EI5d5 상세(25.12절)·EI5d5 구현(25.13절) — EI5d 끝, EI5e 설계(22장 26절)·EI5e1 구현(26.4절)·EI5e2 구현(26.5절) — EI5e 끝, EI5f는 EI4 뒤(23장 27.1절), EI5g 설계(23장 27절)·EI5g1 구현(27.4절)·EI5g2·g3 상세(27.5절)·구현(27.6절)·EI5g4 상세(27.7절)·EI5g4a 구현(27.8절)·EI5g4b·g4c 상세(27.9절 — g4b·g4c2는 EI4)·EI5g4c1 구현(27.10절)·EI5g4d 상세(27.11절)·구현(27.12절) — EI5g4 끝(g4b·g4c2는 EI4), EI5g5 상세(27.13절)·EI5g5a 구현(27.14절)·EI5g5b 상세(27.15절)·구현(27.16절) — EI5g5 끝, EI5h 설계(24장 28절)·EI5h1a 구현(28.4절)·EI5h1b 구현(28.5절) — EI5h1 끝, EI5h2 상세(28.6절)·구현(28.7절) — EI5h2 끝, EI5h3 상세(28.8절)·구현(28.9절) — EI5h 끝, EI4 계획(25장 29절)·EI4a 상세(29.5절)·EI4a1 구현(29.6절)·EI4a2 상세(29.7절)·EI4a2a 구현(29.8절)·EI4a2b 상세(29.9절)·구현(29.10절) — EI4a2 끝, EI4a3 상세(29.11절)·EI4a3a 구현(29.12절)·EI4a3b 구현(29.13절)·EI4a3c 상세(29.14절)·EI4a3c1 구현(29.15절)

이 문서는 장별 파일로 나뉜다(절 번호는 그대로다 — 코드 주석의 "ScriptRuntime N절"은 아래 장에서 찾는다).

## 장 목차

- [개정 이력](01-Revisions.ko.md)
- [목적·UE 대응·결정](02-ScopeDecisions.ko.md)
- [단계](03-Stages.ko.md)
- [EI2a–EI2d 구현·설계](04-EI2a-EI2d.ko.md)
- [EI2f 값 확장 — 하위 단계](05-EI2f-Plan.ko.md)
- [EI2f1–EI2f7](06-EI2f1-EI2f7.ko.md)
- [EI2f8 스크립트 필드 형식](07-EI2f8.ko.md)
- [EI2f9 component 필드](08-EI2f9.ko.md)
- [EI2f10 interface 대상 필드](09-EI2f10.ko.md)
- [EI2g 런타임 노출 표지](10-EI2g.ko.md)
- [EI3 World bridge — 하위 단계](11-EI3-Plan.ko.md)
- [EI3b2 지연 적용·격리·종료](12-EI3b2.ko.md)
- [EI3c·EI3d Delegate·이벤트 연결](13-EI3c-EI3d.ko.md)
- [EI3e 엔진 변경 → VM Changed](14-EI3e.ko.md)
- [EI3f 그 밖의 스크립트 수명 타입](15-EI3f.ko.md)
- [EI3g 공유 등록·travel·추적](16-EI3g.ko.md)
- [EI5 게임 시스템 — 하위 단계](17-EI5-Plan.ko.md)
- [EI5a 리터럴 묶기 틀과 Tag](18-EI5a.ko.md)
- [EI5b `Loc`·`Text`](19-EI5b.ko.md)
- [EI5c 입력](20-EI5c.ko.md)
- [EI5d CVar](21-EI5d.ko.md)
- [EI5e 시간 문맥](22-EI5e.ko.md)
- [EI5g 나머지 형식 빈자리](23-EI5g.ko.md)
- [EI5h 컴파일 시 사전 대조](24-EI5h.ko.md)
- [EI4 에셋·생성 — 하위 단계](25-EI4-Plan.ko.md)
