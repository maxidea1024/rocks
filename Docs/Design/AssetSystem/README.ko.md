# 에셋 시스템 설계

기준일: 2026-12-02, 개정 16(5.3절 BLAKE3 일괄 B 형식 판 — 현재 판 표, 옛 판 마이그레이션 예외, 다른 장의 옛 판 숫자에 주석). 개정 15(7.1절 21 A2f5 — 임포터 태그 접두 `tagPrefix`: 여러 임포터가 한 태그 이름공간을 쓴다, Unreal 교환 UX2b). 개정 14(7.1절 20 A2f4 — 임포트 문맥 `EditAsset`: 다른 에셋을 고쳐 출력과 함께 저장, 스킨 메시가 스켈레톤에 본을 더할 때). 개정 13(5.7절 4항 객체 단위 EditorOnly를 켜는 시점 — [컴포넌트 도입](../ComponentCatalog/04-Prerequisites.ko.md) CR5). 개정 12([텍스처 스트리밍](../TextureStreaming.ko.md) T1·T5·T8 반영 — 12.1절 플랫폼 데이터 메타, 12.5.1절 덩어리 hash·상주 꼬리 수·비스트리밍·시네마틱 mip·bias 용어. 시네마틱 mip은 UE 5.8 원본 확인 결과 쿠킹이 따로 남기지 않는다). 개정 11([레벨 스크립트](../LevelScript.ko.md) 저장·쿡·로드 진단 — 4.6절). 개정 10(메시·애니메이션 스펙 [MeshAnimationAssets](../MeshAnimationAssets/README.ko.md) MR9·MR10과 [Unreal 교환 형식](../UnrealExchange/README.ko.md) UXR1–UXR3·UXR6 반영 — 3절 모듈, 4.6절 진단, 7절 임포터 태그, 12.2절 손실 원본 예외, 12.4.5절 메시 LOD 그룹, 14.1절 결정적 ID 발급기, 18절). 개정 9(A0-G 구현 — 1절 A0-G 행에 범위·스펙 차이, 2절 그래픽 행). 개정 8(텍스처 기반 클래스 `StreamableRenderAsset` — 12.1절, 사용자 결정). 개정 7(개정 6 최종 검증 반영: 저장 쪽 값 치환·SCC 키 튜플·Commit 간선 보고·Windows 디렉터리 동기화·PreserveBorder 정의). 원본 파일 임포트부터 쿠킹된 런타임 데이터 로드까지 에셋의 전체 수명주기와 첫 수직 단면(PNG → Texture Asset → 설정 수정·재임포트 → 플랫폼별 쿠킹 → 런타임 로드)을 정한다. [엔진 구현 계획](../EngineImplementationPlan.ko.md)의 결정을 따른다: §5.2(Outer·객체 경로), §5.3(instancing), §6.1(참조 종류), §7(직렬화·스키마 변경), §9(에셋 파이프라인·로딩·패키지·재임포트·텍스처 스트리밍), §24.2(PrimaryAsset·bundle). 계획을 바꾸는 곳은 17절에 모으고 계획 문서도 같이 고친다. 에디터 UI 연동은 범위 밖이며(사용자 결정) 서비스 API와 명령행 도구로 같은 기능을 제공한다.

> **콘텐츠 해시 전환(예정, [ContentHash](../ContentHash.ko.md), 2026-11-28).** 이 문서가 콘텐츠 주소·동일성 판정으로 정한 SHA-256 값(소스·쿠킹 패키지 해시, `BulkDataRef` 해시, 쿠킹 매니페스트 항목·artifact 해시, sidecar, 너겟 키·값, cookKey, 원본 해시, AssetIndex 해시)은 `ContentHash`(BLAKE3-256, 32 byte)로 바뀐다. 하위 호환 없이 일괄 B(CH-B3b)에서 한 번에 바뀌고, 그때 본문과 형식 버전을 고친다. 외부 무결성·프로토콜 SHA-256(CH5)은 남는다.

원칙: 기반이 부족하면 우회하지 않고 기반을 보강한다(사용자 지시). 동작하지 않는 기능을 완성처럼 표시하지 않는다. 상태 표기: **구현**(이번 범위에서 동작·시험), **계약**(API·스키마·포맷이 있고 호출하거나 기본값이 아닌 값을 주면 명시 오류 — `Unsupported`·`UnsupportedSetting`·`UnsupportedCapability` — 를 반환), **후속**(이번 범위에 API도 없음).

## 목차

- [1. 단계와 완료 기준](01-Stages.ko.md)
- [2. 사전 조사(2026-11-12)](02-Research.ko.md)
- [3. 개념과 모듈](03-ConceptsModules.ko.md)
- [4. 식별과 경로](04-IdentityPaths.ko.md)
- [5. 패키지 포맷 v1](05-PackageFormat.ko.md)
- [6. 에셋 타입·객체 통합·참조](06-AssetTypes.ko.md)
- [7. AssetIndex(에셋 레지스트리)](07-AssetIndex.ko.md)
- [8. 동시성](08-Concurrency.ko.md)
- [9. 에셋 너겟](09-AssetNuggets.ko.md)
- [10. Cooker](10-Cooker/README.ko.md)
- [11. 런타임 로딩과 수명(계획 §9.2 계약)](11-RuntimeLoading.ko.md)
- [12. 텍스처](12-Textures/README.ko.md)
- [13. 명령행(Programs/Commandlet)](13-CommandLine.ko.md)
- [14. 검증 시나리오](14-Verification/README.ko.md)
  - [14.1 시험 fixture 에셋](14-Verification/14.1-TestFixtures/README.ko.md) — 단계별 대조표·coverage: [14.1.1–](14-Verification/14.1-TestFixtures/14.1.1-A1FormatManifestLoader.ko.md), [14.1.7–](14-Verification/14.1-TestFixtures/14.1.7-A1ManagerEngineSigning.ko.md), [14.1.13–](14-Verification/14.1-TestFixtures/14.1.13-A2EditingBase.ko.md), [14.1.27–](14-Verification/14.1-TestFixtures/14.1.27-A2IndexAliasesMoves.ko.md), [14.1.45–](14-Verification/14.1-TestFixtures/14.1.45-A2Import.ko.md), [14.1.53–](14-Verification/14.1-TestFixtures/14.1.53-A3Nuggets.ko.md), [14.1.61–](14-Verification/14.1-TestFixtures/14.1.61-A4Cooker.ko.md), [14.1.79–](14-Verification/14.1-TestFixtures/14.1.79-A2f3ExchangeImport.ko.md), [14.1.81–](14-Verification/14.1-TestFixtures/14.1.81-A5aClassDefaults.ko.md), [14.1.83–](14-Verification/14.1-TestFixtures/14.1.83-A5bDiffSave.ko.md), [14.1.85–](14-Verification/14.1-TestFixtures/14.1.85-A5b2Revert.ko.md), [14.1.87–](14-Verification/14.1-TestFixtures/14.1.87-A5cFingerprints.ko.md), [14.1.89–](14-Verification/14.1-TestFixtures/14.1.89-A5dTextureTypes.ko.md), [14.1.91–](14-Verification/14.1-TestFixtures/14.1.91-A5eImageCodec.ko.md), [14.1.93–](14-Verification/14.1-TestFixtures/14.1.93-A5fImageCodec2.ko.md), [14.1.95–](14-Verification/14.1-TestFixtures/14.1.95-A5gJpeg.ko.md), [14.1.97–](14-Verification/14.1-TestFixtures/14.1.97-A5hImporter.ko.md), [14.1.99–](14-Verification/14.1-TestFixtures/14.1.99-A5iBuild.ko.md), [14.1.101–](14-Verification/14.1-TestFixtures/14.1.101-A5jCook.ko.md), [14.1.103–](14-Verification/14.1-TestFixtures/14.1.103-A5j2Bundles.ko.md), [14.1.105](14-Verification/14.1-TestFixtures/14.1.105-A5kScenario.ko.md), [14.1.107](14-Verification/14.1-TestFixtures/14.1.107-A4f1TargetProfiles.ko.md), [14.1.109](14-Verification/14.1-TestFixtures/14.1.109-A4f2ManifestV2.ko.md), [14.1.111](14-Verification/14.1-TestFixtures/14.1.111-A4f3ArtifactStage.ko.md), [14.1.113](14-Verification/14.1-TestFixtures/14.1.113-A4f4EngineCook.ko.md), [14.1.115](14-Verification/14.1-TestFixtures/14.1.115-A6Commands.ko.md), [14.1.117](14-Verification/14.1-TestFixtures/14.1.117-A5j2bConvert.ko.md), [14.1.119](14-Verification/14.1-TestFixtures/14.1.119-FirstBuildCoverage.ko.md), [14.1.121](14-Verification/14.1-TestFixtures/14.1.121-PR12aSidecar.ko.md), [14.1.123](14-Verification/14.1-TestFixtures/14.1.123-PR12bSidecarCook.ko.md), [14.1.125](14-Verification/14.1-TestFixtures/14.1.125-PR12cStreamedBulk.ko.md), [14.1.127](14-Verification/14.1-TestFixtures/14.1.127-TP1MipFilters.ko.md), [14.1.129](14-Verification/14.1-TestFixtures/14.1.129-TP2Adjust.ko.md), [14.1.131](14-Verification/14.1-TestFixtures/14.1.131-TP3Downscale.ko.md), [14.1.133](14-Verification/14.1-TestFixtures/14.1.133-TP4Composite.ko.md), [14.1.135](14-Verification/14.1-TestFixtures/14.1.135-TP5aSourceMips.ko.md), [14.1.137](14-Verification/14.1-TestFixtures/14.1.137-TP5bDdsMips.ko.md), [14.1.139](14-Verification/14.1-TestFixtures/14.1.139-TP6Angular.ko.md), [14.1.141](14-Verification/14.1-TestFixtures/14.1.141-TP7YCoCg.ko.md), [14.1.143](14-Verification/14.1-TestFixtures/14.1.143-ProcessingScenario.ko.md), [14.1.145](14-Verification/14.1-TestFixtures/14.1.145-StreamingCook.ko.md), [14.1.147](14-Verification/14.1-TestFixtures/14.1.147-OP12OptionalPayload.ko.md), [14.1.149](14-Verification/14.1-TestFixtures/14.1.149-OP3OptionalMips.ko.md)
- [15. PNG 디코더 범위](15-PngDecoder.ko.md)
- [16. 임포트·빌드 의존](16-ImportBuildDependencies.ko.md)
- [17. 계획 문서 개정 사항](17-PlanRevisions.ko.md)
- [18. 범위 밖과 후속](18-OutOfScope.ko.md)
- [19. 손상 데이터 오류 CorruptData 이전](19-CorruptData.ko.md)
- [20. 스트리밍 bulk(sidecar)와 범위 읽기 — PR12](20-StreamingBulk.ko.md)
- [21. 선택 payload(선택 sidecar)와 텍스처 선택 mip — OP](21-OptionalPayload.ko.md)
