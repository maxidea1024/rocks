## 7. 번역 파일과 도구

번역 데이터는 두 형태다. **저장소 형태**(JSON5, 7.1–7.2절)는 엔진과 개발자가 쓰고 diff·병합하는 정본이다. **번역자 형태**(PO·XLIFF·CSV, 7.5절)는 번역자가 쓰는 작업 단위다. 번역자는 보통 JSON5를 직접 고치지 않는다. 고칠 수는 있지만(작은 팀, 개발자 겸 번역자) 같은 검사(7.9절)를 거치고 7.8절 미리보기로 바로 확인한다.

명령은 모두 `RocksCommandlet text-<동작>`이다. 이 문서의 다른 장에서 "`text-check`"처럼 줄여 쓴다.

절 목차:

- [7.1 위치](07.01-Location.ko.md)
- [7.2 형식](07.02-Format.ko.md)
- [7.3 text-sync](07.03-TextSync.ko.md)
- [7.4 text-check](07.04-TextCheck.ko.md)
- [7.5 번역자 형태: 내보내기·가져오기](07.05-TranslatorFiles.ko.md)
- [7.6 쿠킹과 이진 catalog](07.06-Cooking.ko.md)
- [7.7 진행 현황](07.07-Progress.ko.md)
- [7.8 번역 미리보기](07.08-Preview.ko.md)
- [7.9 사람 오류 방어](07.09-HumanErrors.ko.md)
- [7.10 Strata 번역 패널](07.10-TranslationPanel.ko.md)
