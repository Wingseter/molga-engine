# Molga Engine

C++17로 만든 2D 게임 엔진. 에디터(`molga_engine`)와 독립 실행 런타임(`molga_runtime`)이 `molga_core`를 공유하고, 플랫폼은 SDL3, 렌더링은 SDL_GPU/Metal을 쓴다.

현재 상태와 다음 작업, 기준 설계 문서의 위치는 `docs/now_going.md`에 있다. `docs/design`, `docs/ongoing`, `docs/idea`는 렌더러를 SDL_GPU로 바꾸기 전의 기록이라 지금 코드와 다르다.

## 일하는 방식

목표는 사용자가 정하고 방법은 맡긴다. 설계, 도구, 작업 순서는 스스로 판단하고, 제대로 끝내는 데 필요하면 구조도 고친다. 더 나은 방향이 보이면 요청과 다르더라도 제안한다.

계획 문서에서 지킬 것은 목표, 인터페이스 계약, 완료 기준이다. 세부 단계, 커밋 단위, 지정된 스킬(`REQUIRED SUB-SKILL`)은 더 나은 방법이 있으면 바꿔도 되고, 바꾼 점은 구현 기록에 남긴다.

## 규칙

- 승인된 설계, 공개 동작, 작업 범위를 바꿔야 하면 먼저 묻는다.
- 계획을 요청받으면 `docs/` 아래 문서로 저장하고 멈춘다. 구현은 따로 요청받았을 때 시작한다.
- 바꾼 동작은 테스트로 확인하고, 실행하지 않은 검증은 하지 않았다고 쓴다.
- 다음 세션에 필요한 결정과 남은 일은 계획 문서나 `docs/now_going.md`에 남긴다. 임시 폴더에 둔 메모는 사라진다.

## 빌드와 테스트

```sh
git submodule update --init --recursive && git lfs pull   # 처음 받았을 때
cmake --preset debug                                      # release, asan, ubsan도 있다
cmake --build --preset debug -j 10
ctest --preset debug -R '^test_ui_input$'                 # 관련 테스트만
ctest --preset debug                                      # 전체
```

- 결과물은 `build/<preset>/`에 생긴다. 에디터는 `build/debug/molga_engine`이다.
- Debug 전체 테스트는 16~22분 걸리고, 텍스트·UI 테스트는 하나가 1분을 넘기기도 한다. 시간 제한에 끊긴 것과 실제 실패를 구분한다.
- CI는 수동 실행 전용이고 로컬 검증은 macOS만 다룬다. Linux나 Windows 확인이 필요하면 `gh workflow run ci.yml --ref <branch>`로 돌린다.
