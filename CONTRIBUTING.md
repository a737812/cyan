# 贡献指南

1. 先 `make && bash tests/run_tests.sh` 确认本地全绿。
2. 新语言特性请同时补齐：
   - `tests/cases/*.cy`（含 `.out` 期望输出）或 `tests/errors/*.cy`（含 `.err` 诊断关键字）；
   - `docs/language.md` 对应章节；改到字节码/内建函数时同步 `docs/bytecode.md` 与 `CHANGELOG.md`。
3. 代码风格：C99、无外部依赖；`make WARN="-Wall -Wextra -Wno-unused-parameter -Werror"` 必须无警告。
4. 涉及字节码的改动需保持 `cyanc` / `cyanas` / `cyanvm` / `cyanaot` 四方一致（CI 会跑三方输出比对）。
5. PR 请描述动机、行为变化与测试结果。
