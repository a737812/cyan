# Changelog

## v1.0.0

首个独立版本（由 Aether Linux 2.8.0 的 Aether-C / AetherRT 运行时独立而来）。

### 语言

- 类型：`int`（64 位）、`bool`、`string`、`strings`（字符串数组）、`int a[N]`、`string a[N]`、`void`、`const`
- 语句：`if/else`、`while`、`for`、`do..while`、`switch/case/default`（贯穿 + 重复 case 检测）、
  `break`/`continue`、`return`
- 表达式：完整 C 优先级、短路 `&&`/`||`、三元 `?:`、复合赋值（10 种）、前后缀 `++`/`--`、
  字符字面量（含 `\xHH`）、十六进制字面量、字符串 `+` / `+=` / `==` / `!=`
- 预处理器：`#include`、`#define`、`#undef`、`#error`、`#pragma`，支持 `cyanc -E`
- 诊断：带原始文件与行号的 `path:line: error: ...`（包含 `#include` 展开的代码）
- 内建函数：35 个（字符串处理、整数数学、文件、环境变量、命令行参数、时间/随机、输入输出）
- 修复：嵌套 `for` 循环步进表达式互相覆盖的编译器缺陷

### 工具链

- `cyanc`（编译器）、`cyanvm`（解释器 + x86_64/AArch64 JIT）、`cyanaot`（AOT → C → 原生 ELF）、
  `cyanas`（字节码汇编器）
- 字节码格式更名 **CYB v1**（魔数 `CYAN`），加载器做完整边界校验
- `cyanaot` 内嵌运行时源码，单个二进制即可完成 AOT，无需安装运行时文件
- `cyanvm --dis` 反汇编、`--version`、`CYAN_JIT=0` / `CYAN_JIT_DUMP=1`

### 测试与 CI

- 14 个语言用例在解释器 / JIT / AOT 三个后端逐字节比对 + 7 个诊断用例 + 汇编用例 + 加载器健壮性用例
- GitHub Actions：x86_64 构建测试（gcc + clang），aarch64 交叉编译 + QEMU 测试（覆盖 ARM64 JIT），
  tag 触发发布 Linux x86_64 / aarch64 二进制包
