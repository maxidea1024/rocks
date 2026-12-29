# Sparks 도구(LC8)

기준일: 2026-12-28 · 개정 37

이 문서는 Sparks 언어 코어의 LC8(도구)을 정한다: CLI `sparks`(`check`·`dump`·`build`·`ids`·`fmt`·`test`), 공식 formatter, `@test` 실행기, 언어 서버 `sparks-lsp`(진단·의미 강조 → 자동완성·hover·정의 이동·빠른 수정·서식). 언어 의미·진단 형식은 SparksLanguage(SL) §8.1·§13이 정본이고, 이 문서는 그것을 어떤 모듈·프로그램·형식으로 실현하는지 정한다. 선행은 표준 입출력 API(SparksEngineIntegration SE-B7)뿐이며 LC8a가 함께 만든다.

## 목차

| 장 | 절 |
|---|---|
| [개정 이력](01-Revisions.ko.md) | |
| [하위 단계·구조·결정](02-StagesStructure.ko.md) | 1–5 |
| [LC8a·LC8b 명령줄 도구](03-CheckBuildIds.ko.md) | 6–7 |
| [LC8c 서식](04-Formatter.ko.md) | 8 |
| [LC8d 시험 실행기](05-TestRunner.ko.md) | 9 |
| [LC8e 언어 서버](06-LanguageServer.ko.md) | 10 |
| [LC8f 편집 기능](07-EditorFeatures.ko.md) | 11 |
| [LC8g VS Code 확장](08-VSCodeExtension.ko.md) | 12 |
| [미룬 것](09-Deferred.ko.md) | 13 |
